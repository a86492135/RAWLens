// RawLens macOS. GPL-3.0-only.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace rlsony {
namespace detail {

using Byte = unsigned char;
using Word = std::uint32_t;
using Bits = std::uint64_t;
constexpr unsigned lookupBits = 11;
constexpr unsigned symbols = 512*512;
constexpr unsigned maxCode = (lookupBits-1)+14;
constexpr std::size_t maxBytes = symbols*maxCode/8;

// One DC table shared by four components. A prefix covers the Huffman
// code and at least the sign bit of the magnitude. If the complete N-bit
// sequence has value V, the signed residual is V - bias. This folds JPEG
// sign extension into the lookup, even when N exceeds the lookup width.
struct Table {
    // The 64 KiB pair table records the total length (low six bits)
    // and second magnitude width. The latter identifies the low bits
    // of the pair without a dependent second lookup. Zero means the
    // second prefix is not known yet. Cache one table per worker.
    static constexpr unsigned jumpBits=15;
    std::uint16_t jump[1u<<jumpBits];
    Word lookup[1u << lookupBits];
    Byte header[31];
    bool valid;

    bool prepare(const Byte *dht) noexcept {
        if (valid && std::memcmp(header,dht,sizeof header)==0) return true;
        valid = false;
        // An invalid prefix yields an out-of-range sample, never a zero
        // length or oversized shift, including on a truncated input.
        for (auto &entry : lookup) entry = (32768u<<6) | 1u;
        // Store the length in six low bits: this is also the native
        // variable shift count for the 64-bit reservoir on ARM64.
        Byte lens[1u<<lookupBits]{};
        unsigned code=0, index=0, seen=0;
        for (unsigned len=1; len<=16; ++len) {
            const unsigned count = dht[len-1];
            code *= 2;
            if (!count) continue;
            if (len >= lookupBits || index+count>15 || code+count >= (1u<<len)) return false;
            for (unsigned i=0; i<count; ++i, ++code) {
                const unsigned mag=dht[16+index++];
                if (mag>14 || (seen & (1u<<mag))) return false;
                seen |= 1u<<mag;
                const unsigned span=1u<<(lookupBits-len);
                for (unsigned k=0; k<span; ++k) {
                    const unsigned bias=(code<<mag) + (k<span/2 ? (1u<<mag)-1 : 0);
                    lens[code*span+k]=len;
                    lookup[code*span+k] = (bias<<6) | (len+mag);
                }
            }
        }
        if (index!=15) return false;
        for (unsigned i=0;i<(1u<<jumpBits);++i) {
            jump[i]=0;
            const unsigned h=i>>(jumpBits-lookupBits);
            const unsigned n=lookup[h]&63;
            if (!lens[h] || n>=jumpBits) continue;
            const unsigned j=((i<<n)>>(jumpBits-lookupBits))&((1u<<lookupBits)-1);
            if (!lens[j] || n+lens[j]>jumpBits) continue;
            const unsigned width=lookup[j]&63;
            jump[i]=(n+width)|((width-lens[j])<<6);
        }
        std::memcpy(header,dht,sizeof header);
        valid = true;
        return true;
    }
};

// Copy through the first 0xff per chunk. A data 0xff must always be
// followed by 0x00. Other markers are unsupported inside this single scan.
inline bool unstuff(const Byte *&p, const Byte *end, Byte *&d, Byte *limit) noexcept {
    while (end-p>=8 && limit-d>=8) {
        Bits block;
        std::memcpy(&block,p,8);
        std::memcpy(d,&block,8);
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
        block=__builtin_bswap64(block);
#endif
        const Bits hits=(~block-0x0101010101010101ull) & block & 0x8080808080808080ull;
        if (!hits) { d+=8; p+=8; continue; }
        const unsigned n=1+__builtin_ctzll(hits)/8;
        p+=n;
        d+=n;
        if (p==end || *p++!=0) return false;
    }
    while (p<end && d<limit) {
        *d++=*p;
        if (*p++==255 && (p==end || *p++!=0)) return false;
    }
    return true;
}

inline Bits top64(const Byte *p) noexcept {
    Bits word;
    std::memcpy(&word,p,8);
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    word=__builtin_bswap64(word);
#endif
    return word;
}

struct Stream {
    const Byte *next;
    Bits head=0;
    unsigned have=0;
    void fill() noexcept {
        // Bring the reservoir to 56..63 bits. Its low partial byte is speculative and
        // will be ORed with the identical bits on the following fill.
        head |= top64(next) >> have;
        next += (63-have)/8;
        have |= 56;
    }
    void pair(const Table &t, Word &a, Word &b) noexcept {
        // Both lookups use the original head and can issue in parallel.
        // Slow path: decode the second symbol after advancing by the first.
        const Word both=t.jump[head>>(64-Table::jumpBits)];
        const unsigned first=t.lookup[head>>(64-lookupBits)];
        const unsigned n=first&63;
        a+=Word(head>>(64-n))-(first>>6);
        if (__builtin_expect(!both,0)) {
            head<<=n;
            have-=n;
            b+=residual(t.lookup);
            return;
        }
        const unsigned len=both&63;
        const unsigned mask=(1u<<(both>>6))-1;
        const unsigned v=unsigned(head>>(64-len))&mask;
        // JPEG extends a low-half magnitude by subtracting its mask.
        // A zero-width magnitude has a zero mask and produces zero.
        b+=v-(v<=mask/2 ? mask : 0);
        head<<=len;
        have-=len;
    }
    Word residual(const Word *lut) noexcept {
        const Word entry=lut[head>>(64-lookupBits)];
        const unsigned n=entry & 63;
        Word v=Word(head>>(64-n));
        head <<= n;
        have -= n;
        return v-(entry>>6);
    }
};
} // namespace detail

// Sony 14-bit SOF3, 256x256 groups of four Bayer samples, predictor 1.
// pitch counts unsigned shorts. The caller owns a 512 x 512 writable
// rectangle. On false discard the output and retry the compatibility path.
inline bool decodeTile(const unsigned char *data, std::size_t size,
                       unsigned short *dst, std::size_t pitch) noexcept {
    using namespace detail;
    constexpr Byte frame[]{
        255,216, 255,195,0,20,14,1,0,1,0,4,
        1,17,0, 2,17,0, 3,17,0, 4,17,0, 255,196,0,34,0
    };
    constexpr Byte scan[]{255,218,0,14,4, 1,0,2,0,3,0,4,0, 1,0,0};
    constexpr std::size_t start=sizeof frame+31+sizeof scan;
    if (!data || !dst || pitch<512 ||
        pitch > std::numeric_limits<std::ptrdiff_t>::max()/(sizeof(*dst)*512) ||
        size<start+symbols/8+2 || size>start+2*maxBytes+2+15 ||
        std::memcmp(data,frame,sizeof frame) ||
        std::memcmp(data+start-sizeof scan,scan,sizeof scan)) return false;
    const std::size_t original=size;
    while (size>original-15 && data[size-1]==255) --size;
    if (data[size-2]!=255 || data[size-1]!=217) return false;
    static thread_local Table table{};
    if (!table.prepare(data+sizeof frame)) return false;
    // Keep a small sliding input buffer instead of allocating a full tile.
    // Each pair of output rows consumes at most 1024 * maxCode bits.
    // Reserve another 16 bytes for the reservoir and its 8-byte lookahead.
    constexpr unsigned capacity=16384, rowLimit=1024*maxCode/8+16;
    Byte bytes[capacity+rowLimit];
    Stream s{bytes};
    Byte *valid=bytes;
    const Byte *p=data+start, *end=data+size-2;
    Word first[4]{8192,8192,8192,8192};
    Word check=0;
    for (unsigned y=0; y<512; y+=2) {
        if (s.next>valid) return false;
        if (valid-s.next<rowLimit && p<end) {
            std::size_t carry=valid-s.next;
            std::memmove(bytes,s.next,carry);
            valid=bytes+carry;
            s.next=bytes;
            if (!unstuff(p,end,valid,bytes+capacity)) return false;
            if (p==end) std::memset(valid,0,rowLimit);
        }
        unsigned short *top=dst+y*pitch, *bottom=top+pitch;
        Word a=first[0], b=first[1], c=first[2], d=first[3];
        // Modulo 2^32 addition handles signed residuals. Reject *any*
        // intermediate sample outside 14 bits, including underflow.
        for (unsigned x=0; x<512; x+=2) {
            s.fill();
            // Try all four samples with one refill. A quad may consume
            // up to 96 bits. If the unsigned bit count wraps, discard
            // both pairs and replay with a refill after the first two.
            // The speculative lookups never load from the source.
            const auto saved=s;
            Word da=0,db=0,dc=0,dd=0;
            s.pair(table,da,db);
            s.pair(table,dc,dd);
            if (__builtin_expect(s.have>63,0)) {
                s=saved;
                a+=s.residual(table.lookup);
                b+=s.residual(table.lookup);
                s.fill();
                c+=s.residual(table.lookup);
                d+=s.residual(table.lookup);
            } else {
                a+=da; b+=db; c+=dc; d+=dd;
            }
            check |= a|b|c|d;
            top[x]=a; top[x+1]=b;
            bottom[x]=c; bottom[x+1]=d;
        }
        first[0]=top[0]; first[1]=top[1]; first[2]=bottom[0]; first[3]=bottom[1];
    }
    if (check>=16384 || p!=end || s.next<valid) return false;
    // Any overread past the JPEG scan must be entirely in the unread
    // part of the reservoir. Only 0..7 one-bits can remain before EOI.
    const unsigned pad=s.have-unsigned(s.next-valid)*8;
    return pad<8 && (valid[-1]&((1u<<pad)-1))==((1u<<pad)-1);
}
} // namespace rlsony
