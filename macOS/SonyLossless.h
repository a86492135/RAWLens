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
    // A 14-bit prefix keeps this pair table at 64 KiB per worker.
    // Bits 31..18 contain the first signed residual, 17..6 the second
    // magnitude mask and 5..0 the total consumed length. Zero selects
    // two independent scalar lookups, including very large magnitudes.
    static constexpr unsigned jumpBits=14;
    std::uint32_t jump[1u<<jumpBits];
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
            const unsigned mag=width-lens[j];
            if(mag>12 || n-lens[h]>13)continue;
            const Word value=(i>>(jumpBits-n))-(lookup[h]>>6);
            jump[i]=(n+width)|(((1u<<mag)-1u)<<6)|(value<<18);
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
#if defined(__aarch64__) && defined(__clang__)
        // Copy two vectors when there are no escapes. If the second
        // contains 0xff, skip the clean vector and validate the escape
        // with the same bounded scalar code used at a row boundary.
        if(end-p>=32 && limit-d>=32){
            typedef Byte Vec __attribute__((vector_size(16)));
            Vec a,b;
            std::memcpy(&a,p,16);
            std::memcpy(&b,p+16,16);
            if(__builtin_reduce_max(__builtin_elementwise_max(a,b))!=255){
                std::memcpy(d,p,32);d+=32;p+=32;continue;
            }
            if(__builtin_reduce_max(a)!=255){
                std::memcpy(d,p,16);d+=16;p+=16;
            }
        }
#endif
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
    Word prefix(const Table &t) const noexcept {
        return t.jump[head>>(64-Table::jumpBits)];
    }
    void pair(const Table &t, Word both, Word &a, Word &b) noexcept {
        // One lookup resolves both lengths and the first signed residual.
        // A partially covered second code falls back without advancing.
        if (__builtin_expect(!both,0)) {
            a+=residual(t.lookup);
            b+=residual(t.lookup);
            return;
        }
        a+=std::int32_t(both)>>18;
        const unsigned len=both&63;
        const unsigned mask=(both>>6)&4095;
        const unsigned v=unsigned(head>>(64-len))&mask;
        // JPEG extends a low-half magnitude by subtracting its mask.
        // A zero-width magnitude has a zero mask and produces zero.
        b+=v-(v<=(mask>>1) ? mask:0u);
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

// Each parallel lane has its own source, output, reservoir, and predictors.
// The sliding windows together fit easily within a worker's cache. Reserve
// space past each window for a final pair of rows plus a 64-bit lookahead.
struct Input {
    static constexpr unsigned capacity=8192, rowLimit=1024*maxCode/8+16;
    Byte bytes[capacity+rowLimit];
    Stream s{bytes};
    Byte *valid=bytes;
    const Byte *p, *end, *dht;
    Word first[4]{8192,8192,8192,8192};
    Word check=0;
    unsigned short *dst;

    // Sony 14-bit SOF3, 256x256 groups of four Bayer samples, predictor 1.
    bool begin(const Byte *data, std::size_t size, unsigned short *out, std::size_t pitch) noexcept {
        dst=out;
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
        p=data+start;
        end=data+size-2;
        dht=data+sizeof frame;
        return true;
    }
    bool ready() noexcept {
        if (s.next>valid) return false;
        if (valid-s.next<rowLimit && p<end) {
            std::size_t carry=valid-s.next;
            std::memmove(bytes,s.next,carry);
            valid=bytes+carry;
            s.next=bytes;
            if (!unstuff(p,end,valid,bytes+capacity)) return false;
            if (p==end) std::memset(valid,0,rowLimit);
        }
        return true;
    }
    bool done() const noexcept {
        if ((check&0xc000c000u) || p!=end || s.next<valid || valid==bytes) return false;
        // A speculative read can only extend into unread reservoir bits.
        const unsigned pad=s.have-unsigned(s.next-valid)*8;
        return pad<8 && (valid[-1]&((1u<<pad)-1))==((1u<<pad)-1);
    }
};

// Keep hot variables separate from the byte windows so the inner loop
// can retain them in registers when alternating between two tiles.
struct Row {
    Stream s;
    // Pack adjacent 14-bit predictors in the low and high halves of
    // each row word. For a valid low sample, adding its signed delta
    // modulo 2^32 leaves the upper predictor unchanged. Overflow or
    // underflow sets one of the spare bits in that half, even for the
    // invalid prefix sentinel (-32768). The sticky check rejects the tile.
    Word a,c,check;
    unsigned short *top,*bottom;
    void start(Input& in,std::size_t pitch,unsigned y) noexcept {
        s=in.s; check=in.check;
        a=in.first[0] | in.first[1]<<16; c=in.first[2] | in.first[3]<<16;
        top=in.dst+y*pitch;bottom=top+pitch;
    }
    __attribute__((always_inline)) void quad(const Table& table,unsigned x) noexcept {
        // Keep one complete prefix across quads, including row and
        // sliding-window boundaries. The next Huffman lookup can issue
        // in parallel with the refill instead of waiting for its load,
        // byte reversal, shift and merge. No additional input is copied.
        const Word first=s.prefix(table);
        s.fill();
        // A refill always covers the first pair (at most 48 bits).
        // A speculative second pair reads no source bytes. If the bit
        // count wraps, refill and replay only that second pair.
        Word da=0,db=0,dc=0,dd=0;
        s.pair(table,first,da,db);
        a+=da+(db<<16);
        const auto saved=s;
        s.pair(table,s.prefix(table),dc,dd);
        // A wrapped count or fewer than jumpBits left is a single
        // cold branch. Replay from a full reservoir in either case.
        if (__builtin_expect(s.have-Table::jumpBits>63,0)) {
            s=saved;
            s.fill();
            c+=s.residual(table.lookup);
            c+=s.residual(table.lookup)<<16;
            if (s.have<Table::jumpBits) s.fill();
        } else {
            c+=dc+(dd<<16);
        }
        check |= a|c;
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
        std::memcpy(top+x,&a,sizeof a);
        std::memcpy(bottom+x,&c,sizeof c);
#else
        top[x]=a;top[x+1]=a>>16;
        bottom[x]=c;bottom[x+1]=c>>16;
#endif
    }
    void end(Input& in) noexcept {
        in.first[0]=top[0];in.first[1]=top[1];in.first[2]=bottom[0];in.first[3]=bottom[1];
        in.s=s;in.check=check;
    }
};
inline Table& workerTable() noexcept {
    static thread_local Table table{};
    return table;
}

// Independent reservoirs hide the data-dependent latency of successive
// Huffman lookups. Only tiles using the same Huffman table can be paired.
template<unsigned N>
inline bool decodeLanes(const Byte *const *data, const std::size_t *size,
                        unsigned short *const *out, std::size_t pitch) noexcept {
    static_assert(N==1 || N==2);
    Input in[N];
    Row rows[N];
    for(unsigned k=0;k<N;k++){
        if(!in[k].begin(data[k],size[k],out[k],pitch))return false;
        if(k && std::memcmp(in[k].dht,in[0].dht,31))return false;
    }
    Table& table=workerTable();
    if(!table.prepare(in[0].dht))return false;
    for(unsigned y=0;y<512;y+=2){
        for(unsigned k=0;k<N;k++){
            if(!in[k].ready())return false;
            rows[k].start(in[k],pitch,y);
            if (!y) rows[k].s.fill(); // prime the first prefix once per tile
        }
        for(unsigned x=0;x<512;x+=2){
            #pragma unroll
            for(unsigned k=0;k<N;k++)rows[k].quad(table,x);
        }
        for(unsigned k=0;k<N;k++)rows[k].end(in[k]);
    }
    for(unsigned k=0;k<N;k++)if(!in[k].done())return false;
    return true;
}
} // namespace detail

// Pitch counts unsigned shorts. The caller owns one 512 x 512 writable
// rectangle per tile. Discard all output if any scan fails validation.
inline bool decodeTile(const unsigned char *data, std::size_t size,
                       unsigned short *dst, std::size_t pitch) noexcept {
    return detail::decodeLanes<1>(&data,&size,&dst,pitch);
}
} // namespace rlsony
