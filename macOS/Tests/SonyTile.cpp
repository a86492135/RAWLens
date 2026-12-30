// RawLens macOS. GPL-3.0-only.
// clang++ -std=c++17 -O2 Tests/SonyTile.cpp -o /tmp/SonyTile && /tmp/SonyTile
#include "../SonyLossless.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <vector>

namespace {
using Bytes=std::vector<unsigned char>;
using Pixels=std::vector<unsigned short>;
constexpr unsigned stride=523; // detect writes outside the tile

// Independent encoder. Give every magnitude category a 4-bit code,
// leaving 1111 unused, and switch mappings to exercise DHT invalidation.
Bytes encode(const Pixels &src, bool reverse, bool variable=false) {
    Bytes b{
        255,216, 255,195,0,20,14,1,0,1,0,4,
        1,17,0, 2,17,0, 3,17,0, 4,17,0, 255,196,0,34,0,
        0,0,0,15, 0,0,0,0, 0,0,0,0, 0,0,0,0
    };
    for (int i=0;i<15;i++) b.push_back(reverse ? 14-i : i);
    unsigned code[15]{},length[15]{};
    if (variable) {
        // Sony's common table includes 24-bit differences. Alternate
        // those with short codes to exercise both pair lengths and
        // the refill/replay path on the same row.
        constexpr unsigned char dht[]{
            0,1,4,2,3,1,1,1,1,1,0,0,0,0,0,0,
            7,8,6,5,9,4,10,3,11,2,0,1,12,13,14
        };
        std::copy_n(dht,31,b.begin()+29);
        unsigned next=0,j=16;
        for (unsigned n=1;n<=10;++n) {
            next*=2;
            for (unsigned i=0;i<dht[n-1];++i) {
                unsigned category=dht[j++];
                code[category]=next++;
                length[category]=n;
            }
        }
    }
    b.insert(b.end(),{255,218,0,14,4, 1,0,2,0,3,0,4,0, 1,0,0});
    unsigned byte=0, bits=0;
    auto put=[&](unsigned value,unsigned n) {
        while (n) {
            byte=2*byte+((value>>--n)&1);
            if (++bits==8) {
                b.push_back(byte);
                if (byte==255) b.push_back(0);
                bits=byte=0;
            }
        }
    };
    for (unsigned y=0;y<512;y+=2) for (unsigned x=0;x<512;x+=2) {
        for (unsigned i : {0u,1u,stride,stride+1}) {
            const unsigned p=y*stride+x+i;
            const int prediction=x ? src[p-2] : y ? src[p-stride*2] : 8192;
            const int diff=src[p]-prediction;
            unsigned n=0;
            for (unsigned m=diff<0 ? -diff : diff;m;m>>=1) ++n;
            if (variable) put(code[n],length[n]);
            else put(reverse ? 14-n : n,4);
            put(diff<0 ? (1<<n)-1+diff : diff,n);
        }
    }
    while (bits) put(1,1);
    b.insert(b.end(),{255,217});
    return b;
}

// A stuffed byte may straddle either SIMD vector or the scalar tail.
// Check the exact readable and writable extents, including short windows.
void checkStuffing() {
    for(unsigned n=1;n<=72;n++){
        for(unsigned marker=0;marker<=n;marker++){
            Bytes source(n,42);
            if(marker<n)source[marker]=255;
            Bytes stuffed=source;
            if(marker<n)stuffed.insert(stuffed.begin()+marker+1,0);
            for(unsigned capacity : {n,n-1,n/2}){
                Bytes buffer(n+1,123);
                const auto *input=stuffed.data();
                auto *output=buffer.data();
                assert(rlsony::detail::unstuff(input,stuffed.data()+stuffed.size(),
                                               output,buffer.data()+capacity));
                assert(output==buffer.data()+capacity);
                assert(input==stuffed.data()+capacity+(marker<capacity));
                assert(std::equal(buffer.begin(),buffer.begin()+capacity,source.begin()));
                assert(buffer[capacity]==123);
            }
            if(marker<n){
                stuffed[marker+1]=217;
                const auto *input=stuffed.data();
                Bytes buffer(n);
                auto *output=buffer.data();
                assert(!rlsony::detail::unstuff(input,stuffed.data()+stuffed.size(),
                                                output,buffer.data()+n));
            }
        }
    }
}

// Exhaust every pair-table prefix, including invalid and incomplete ones.
// Several continuation patterns exercise both signs beyond the lookup.
// Compare against sequential single-symbol reads and their final cursors.
void checkPairs(const Bytes &tile) {
    using namespace rlsony::detail;
    Table t{};
    assert(t.prepare(tile.data()+29));
    constexpr unsigned suffix=64-Table::jumpBits;
    constexpr Bits mask=(Bits(1)<<suffix)-1;
    for (unsigned i=0;i<(1u<<Table::jumpBits);++i) {
        for (Bits tail : {Bits(0),mask,mask/3,mask-mask/3}) {
            Stream scalar{nullptr,(Bits(i)<<suffix)|tail,63}, pair=scalar;
            const Word first=scalar.residual(t.lookup);
            const Word second=scalar.residual(t.lookup);
            Word a=0,b=0;
            pair.pair(t,pair.prefix(t),a,b);
            assert(a==first && b==second);
            assert(pair.head==scalar.head && pair.have==scalar.have);
        }
    }
}

// A prefetched prefix must be complete even after a long second pair,
// an unaligned row transition or a sliding-window refill. Reconstruct a
// reference cursor by filling before every single symbol.
void checkLookahead(const Bytes &tile) {
    using namespace rlsony::detail;
    Pixels out(512*stride,65535);
    Input in;
    assert(in.begin(tile.data(),tile.size(),out.data(),stride));
    Table t{};
    assert(t.prepare(in.dht));
    Row row;
    for(unsigned y=0;y<512;y+=2) {
        assert(in.ready());
        row.start(in,stride,y);
        if(!y) row.s.fill();
        Stream scalar=row.s;
        for(unsigned x=0;x<512;x+=2) {
            row.quad(t,x);
            for(unsigned i=0;i<4;i++) {
                scalar.fill();
                scalar.residual(t.lookup);
            }
            scalar.fill();
            assert(row.s.have>=Table::jumpBits && row.s.have<=63);
            assert((scalar.next-row.s.next)*8==int(scalar.have)-int(row.s.have));
            assert((row.s.head>>(64-Table::jumpBits))==(scalar.head>>(64-Table::jumpBits)));
        }
        row.end(in);
    }
    assert(in.done());
}
}

int main() {
    checkStuffing();
    Pixels src(512*stride,65535), dst(src);
    auto decode=[&](const Bytes &b) {
        return rlsony::decodeTile(b.data(),b.size(),dst.data(),stride);
    };
    unsigned seed=14387;
    for (int y=0;y<512;++y) for (int x=0;x<512;++x) {
        seed=1664525u*seed+1013904223u;
        src[y*stride+x]=y<32 ? 8192 : y<64 ? ((x&2) ? 16383 : 0) : seed>>18;
    }
    // The largest valid prediction changes in the low and high halves
    // must not carry into the adjoining pixel, even at row transitions.
    Pixels extremes(512*stride,65535);
    for(unsigned y=0;y<512;y++)for(unsigned x=0;x<512;x++)
        extremes[y*stride+x]=((x^(x>>1)^(y>>1))&1)?16383:0;
    auto extremeTile=encode(extremes,false,true);
    assert(decode(extremeTile) && dst==extremes);

    auto data=encode(src,false);
    assert(decode(data) && src==dst);
    std::fill(dst.begin(),dst.end(),65535);
    auto reversed=encode(src,true);
    reversed.insert(reversed.end(),15,255);
    assert(decode(reversed) && src==dst);
    auto variable=encode(src,false,true);
    checkPairs(data); checkPairs(reversed); checkPairs(variable);
    checkLookahead(variable); checkLookahead(extremeTile);
    std::fill(dst.begin(),dst.end(),65535);
    assert(decode(variable) && src==dst);
    // Paired workers must keep the two reservoirs, row predictors and
    // padded output pitches independent, even for different scan lengths.
    Pixels other(src),firstOut(512*stride,65535),secondOut(firstOut);
    for(unsigned y=0;y<512;y++)for(unsigned x=0;x<512;x++)
        other[y*stride+x]=(x+3*y)&16383;
    auto second=encode(other,false,true);
    auto paired=[&](const Bytes &a,const Bytes &b){
        const unsigned char* inputs[]={a.data(),b.data()};
        const std::size_t sizes[]={a.size(),b.size()};
        unsigned short* outputs[]={firstOut.data(),secondOut.data()};
        return rlsony::detail::decodeLanes<2>(inputs,sizes,outputs,stride);
    };
    assert(paired(variable,second) && firstOut==src && secondOut==other);
    assert(paired(second,variable) && firstOut==other && secondOut==src);
    assert(!paired(variable,reversed)); // different DHTs cannot share a table
    auto truncated=variable;
    truncated.erase(truncated.end()-3);
    assert(!decode(truncated));
    assert(!paired(second,truncated) && !paired(truncated,second));
    // Force the first 14-bit jump to end in an unused prefix.
    auto invalid=variable;
    invalid[76]=255; invalid[77]=0; invalid[78]=0xc0;
    assert(!decode(invalid));
    assert(!paired(invalid,second) && !paired(second,invalid));
    assert(paired(second,variable) && firstOut==other && secondOut==src);
    assert(!rlsony::decodeTile(nullptr,data.size(),dst.data(),stride));
    assert(!rlsony::decodeTile(data.data(),data.size(),nullptr,stride));
    assert(!rlsony::decodeTile(data.data(),data.size(),dst.data(),511));
    for (std::size_t n : {0u,30u,76u,100000u,unsigned(data.size()-1)})
        assert(!rlsony::decodeTile(data.data(),n,dst.data(),stride));
    for (int at : {0,6,7,11,28,32,45,60,72,73}) {
        auto bad=data;
        bad[at]^=1;
        assert(!decode(bad));
    }
    auto bad=data;
    bad[76]=255; bad[77]=0; // unassigned prefix, properly byte-stuffed
    assert(!decode(bad));
    bad[77]=217; // early EOI
    assert(!decode(bad));
    bad=data;
    bad[76]=0xee; // category 14 and a positive delta cause overflow
    assert(!decode(bad));
    bad=data;
    bad.erase(bad.begin()+1000,bad.begin()+20000);
    assert(!decode(bad));
    data.insert(data.end()-2,0);
    assert(!decode(data));
    assert(decode(reversed) && dst==src);
    puts("PASS Sony lossless tile reconstruction, pitch, DHT changes and invalid scans");
}
