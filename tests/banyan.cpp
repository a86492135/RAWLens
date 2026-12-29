// RawLens for Windows · GPL-3.0-only
// Self-contained sensor fixtures. Optional arguments are local RAW files to
// decode twice, read-only. No test file is modified or copied.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../engine/BanyanReader.h"
#include "../engine/BanyanFile.h"
#include "../engine/BanyanNikon.h"
#include "../engine/HEPlane.h"
#include "../engine/SonyLossless.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

namespace highEfficiency {
using namespace banyan_he_detail;
// One full predictor run with an optional short tail. Nonzero samples
// select alternating signs and use every width of the transposer.
static void checkLengths(unsigned groups,unsigned planes){
    unsigned bits=0;
    std::vector<Byte> packet(((groups+7)/8+7)/8,0);
    auto unary=packet.size();
    for(unsigned i=0;i<groups;++i){
        for(unsigned j=0;j<=planes;++j,++bits){
            if(bits%8==0)packet.push_back(0);
            if(j<planes)packet.back()|=Byte(128u>>(bits%8));
        }
    }
    auto body=packet.size();
    packet.insert(packet.end(),(groups*planes+1)/2,255);
    auto sign=packet.size();
    packet.insert(packet.end(),(groups+1)/2,0x55);
    auto stop=packet.size();
    packet.insert(packet.end(),{255,17});
    auto p=packet.data();
    Packet data{};
    data.run=p;data.unary=p+unary;data.body=p+body;
    data.sign=p+sign;data.stop=data.limit=p+stop;
    std::vector<Byte> widths(groups);
    std::vector<Sample> out(groups*4);
    assert(data.expand(out.data(),widths.data(),groups,0));
    assert(data.done());
    for(auto width:widths)assert(width==planes);
    const int magnitude=(((1u<<planes)-1)*(65536u+65536u/((2u<<planes)-1)))>>16;
    for(unsigned i=0;i<groups*4;++i)assert(out[i]==(i%2?-16:16)*magnitude);
}

static void checkModes(){
    Byte note[24]={};
    assert(recordingMode(nullptr,0)==Mode::unspecified);
    for(const char *version:{"0101","0102"}){
        std::memcpy(note,version,4);
        note[10]=14;
        for(int n=0;n<24;n++)assert(recordingMode(note,n)==Mode::unspecified);
        assert(recordingMode(note,24)==Mode::heStar);
        note[10]=13;
        assert(recordingMode(note,24)==Mode::he);
        note[10]=3;
        assert(recordingMode(note,24)==Mode::lossless);
        note[10]=14;note[11]=1;
        assert(recordingMode(note,24)==Mode::other);
        note[11]=0;
    }
    note[3]='9';
    assert(recordingMode(note,24)==Mode::unspecified);
    for(auto mode:{Mode::he,Mode::heStar}){
        assert(consistent(mode,true));
        assert(!consistent(mode,false));
    }
    assert(!consistent(Mode::lossless,true) && consistent(Mode::lossless,false));
    assert(!consistent(Mode::other,true) && !consistent(Mode::other,false));
}

static void run(){
    checkModes();
    for(unsigned n=8;n<=16;++n)
        for(unsigned planes=1;planes<=15;++planes)checkLengths(n,planes);

    for(int i=-32768;i<=32767;++i){
        int64_t delta=i+32768-16255;
        int64_t dx=delta>0?(delta*84429+32768)>>16:delta;
        int64_t sq=(dx*dx+32768)>>16;
        int expected=std::clamp(int((4032+(delta>0?sq:-sq)+2)>>2),0,16383);
        assert(Rebuild::quantize(i)==expected);
    }
    std::mt19937 rng(1000);
    for(int n=2;n<=6144;++n){
        std::vector<int> low((n+1)/2),high(n/2),out(n),expected(n);
        for(auto &v:low)v=int(rng()%2048)-1024;
        for(auto &v:high)v=int(rng()%2048)-1024;
        for(int i=0;i<n;i+=2)expected[i]=low[i/2]-((high[std::max(0,i/2-1)]+high[std::min(i/2,n/2-1)]+2)>>2);
        for(int i=1;i<n;i+=2)expected[i]=high[i/2]+((expected[i-1]+expected[i+1<n?i+1:i-1])>>1);
        merge(out.data(),low.data(),high.data(),n);
        assert(out==expected);
    }
    // One 256x4 precinct, eight independent packets, no coefficients.
    std::vector<Byte> b={255,16,255,80,0,34};
    for(auto c:std::string("CONTACT_INTOPIX_"))b.push_back(Byte(c));
    b.push_back(239);b.push_back(192);b.resize(38,0);
    b.insert(b.end(),{255,18,0,39,0,0,0,233,0,0,0,0,1,0,0,4,
        0,0,0,16,4,4,8,18,68,16,81,20,80,136,112,131,240,21,35,209,73,205,63,127,7,
        255,19,0,14,14,17,81,14,17,81,14,17,0,14,17,81,255,20,0,52});
    for(int i=0;i<25;++i)b.insert(b.end(),{0,Byte(i)});
    b.insert(b.end(),{255,32,0,4,0,0, 0,0,64,0,0,255,255,255,255,255,255,192});
    for(int i=0;i<8;++i)b.insert(b.end(),{0,0,0,0,0,0,0,255});
    b.insert(b.end(),{255,17});
    assert(b.size()==233);
    uint16_t pixels[1024]{};
    assert(banyanHE(b.data(),b.size(),pixels,256,4,nullptr));
    int middle=Rebuild::quantize(0);
    for(auto v:pixels)assert(v==middle);
    for(unsigned n=0;n<b.size();++n)assert(!banyanHE(b.data(),n,pixels,256,4,nullptr));
    std::atomic<int> cancel{1};
    assert(!banyanHE(b.data(),b.size(),pixels,256,4,&cancel));
    for(int j:{6,67,157,167,174,232}){
        b[j]^=255;
        assert(!banyanHE(b.data(),b.size(),pixels,256,4,nullptr));
        b[j]^=255;
    }
    puts("PASS HE/HE* recording modes and transfer, wavelet widths 2-6144, synthetic Bayer strip, malformed packets and cancellation");
}
} // namespace highEfficiency

namespace lossless {
using namespace banyan::nikon;

// Independent encoder for Nikon F0 14-bit lossless. Includes repeated
// values, both residual signs and every magnitude from zero through 14.
struct Fixture {
    static constexpr unsigned start=64;
    std::vector<uint8_t> file=std::vector<uint8_t>(start);
    std::vector<uint16_t> reference,output;
    unsigned width,height;
    size_t encodedBytes=0;
    int64_t predictors=2;
    unsigned used=0;

    void put(unsigned value,unsigned count){
        for(unsigned i=count;i;i--){
            if(!used)file.push_back(0);
            file.back()|=((value>>(i-1))&1)<<(7-used);
            used=(used+1)&7;
        }
    }
    void emit(int delta){
        static constexpr unsigned prefixes[]={62,126,61,28,12,4,2,0,3,5,13,29,60,254,255};
        static constexpr unsigned lengths[]={6,7,6,5,4,3,3,2,3,3,4,5,6,8,8};
        unsigned width=0;
        for(int m=std::abs(delta);m;m>>=1)++width;
        put(prefixes[width],lengths[width]);
        put(delta<0 ? unsigned(delta)+(1u<<width)-1 : unsigned(delta),width);
    }
    Fixture(unsigned w,unsigned h):reference(w*h),output(w*h),width(w),height(h){
        file[2]=0x46;file[3]=0x30;
        uint16_t seeds[]={2048,1111,4242,5678};
        for(unsigned i=0;i<4;i++){
            file[4+2*i]=uint8_t(seeds[i]);file[5+2*i]=uint8_t(seeds[i]>>8);
        }
        uint32_t randState=1;
        for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++){
            const unsigned i=y*w+x;
            const int pred=x>1 ? reference[i-2] : y>1 ? reference[i-2*w] : seeds[2*y+x];
            randState=randState*1664525u+1013904223u;
            int v=int(randState>>18);
            if(i%31==0)v=pred;
            if(i==0)v=0;
            if(i==2)v=16383;
            reference[i]=uint16_t(v);
            emit(v-pred);
        }
        encodedBytes=file.size()-start;
    }

    Result run(int cancelAt=-1,bool shortRead=false){
        auto read=[&](uint64_t pos,void* dst,size_t n){
            if(pos>file.size() || n>file.size()-pos || (shortRead && pos>=start))return false;
            std::memcpy(dst,file.data()+pos,n);
            return true;
        };
        size_t prev=0;
        auto cancel=[&](size_t i,size_t n){
            assert(prev<=i && i<n);
            prev=i;
            return cancelAt>=0 && i>=unsigned(cancelAt);
        };
        return banyan::nikon::decode(read,cancel,file.size(),start,encodedBytes,predictors,output.data(),width,height);
    }
};

static void run(){
    // Cover odd numbers of chunks, partial 4-lane groups, scalar tails,
    // repeated slabs and a row that crosses the slab boundary.
    for(auto w:{2u,10u,126u,862u,2046u}){
        Fixture f(w,607);
        assert(f.run()==Result::complete && f.reference==f.output);
        assert(f.run(0)==Result::cancelled);
        assert(f.run(607)==Result::cancelled);
        assert(f.run(-1,true)==Result::truncated);
        f.predictors=Fixture::start-1;
        assert(f.run()==Result::unsupported);
        f.predictors=2;
        --f.width;
        assert(f.run()==Result::unsupported);
        ++f.width;
        f.file[2]=0x44;
        assert(f.run()==Result::unsupported);
        f.file[2]=0x46;
        assert(f.run()==Result::complete && f.reference==f.output);
        f.file.pop_back();
        assert(f.run()==Result::truncated);
        --f.encodedBytes;
        assert(f.run()==Result::truncated);
    }
    // A constant run may never synchronize. Refuse to guess a boundary.
    std::vector<uint8_t> zeros(lookahead+4,0);
    assert(boundary(zeros.data())==0);
    Fixture f(16,3);
    f.file[4]=0;f.file[5]=0; // The first sample would be negative.
    assert(f.run()==Result::unsupported);
    std::puts("PASS Nikon 14-bit lossless F0, parallel seams, fallback, truncation, cancellation");
}
} // namespace lossless

namespace sony {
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

static void run() {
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
} // namespace sony

// The fixture lives in a new private temporary directory. Read disjoint
// chunks from a single handle concurrently, including the final partial row.
static void fileAccess(){
    namespace fs=std::filesystem;
    const auto temp=fs::temp_directory_path()/("banyan-"+std::to_string(std::random_device{}()));
    assert(fs::create_directory(temp));
    const auto file=temp/fs::u8path(u8"原片测试 📷.bin");
    std::vector<uint8_t> pattern(1024*513+7);
    for(size_t i=0;i<pattern.size();++i)pattern[i]=uint8_t(i*11+(i>>10));
    {
        std::ofstream f(file,std::ios::binary);
        f.write(reinterpret_cast<const char*>(pattern.data()),std::streamsize(pattern.size()));
        f.close();
        assert(f);
    }
    {
        banyan::port::File raw(file.u8string().c_str());
        assert(raw.length()==pattern.size());
        uint8_t byte=0;
        assert(!raw.read(raw.length(),&byte,1));
        assert(!raw.read(UINT64_MAX,&byte,1));
        assert(!raw.read(0,nullptr,1));
        banyan::port::parallel(514,[&](size_t chunk){
            uint8_t row[1024]{};
            const size_t offset=chunk*sizeof(row);
            const size_t n=std::min(sizeof(row),pattern.size()-offset);
            assert(raw.read(offset,row,n) && !std::memcmp(row,pattern.data()+offset,n));
        });
    }
    assert(fs::remove(file));
    assert(fs::remove(temp));
    std::puts("PASS Unicode filename, concurrent positional reads and bounds");
}

static void localFile(const char* path){
    NativePlane a,b;
    std::atomic<int> stop{1};
    assert(!banyan::read(path,a,&stop) && !a.pixels);
    stop.store(0);
    assert(banyan::read(path,a,&stop));
    assert(a.width && a.height && a.pixels && a.left+a.width <= a.rawWidth && a.top+a.height <= a.rawHeight);
    assert(banyan::read(path,b));
    assert(b.pixels && a.rawWidth==b.rawWidth && a.rawHeight==b.rawHeight);
    assert(!std::memcmp(a.pixels.get(),b.pixels.get(),size_t(a.rawWidth)*a.rawHeight*sizeof(uint16_t)));
    std::printf("PASS %s %ux%u, identical on repeated decode (%.1f ms, %.1f ms)\n",
        banyan::name(banyan::identify(a)),a.width,a.height,a.unpackMs,b.unpackMs);
}

#ifdef _MSC_VER
int wmain(int argc,wchar_t** argv){
#else
int main(int argc,char** argv){
#endif
    fileAccess();
    highEfficiency::run();
    lossless::run();
    sony::run();
    assert(banyan::suffix(u8"航展/试片.Cr3","cr3"));
    assert(!banyan::suffix(u8"航展/试片.CR3.xmp","cr3"));
    NativePlane empty;
    assert(!banyan::read(nullptr,empty) && !empty.pixels);
    for(int i=1;i<argc;++i) localFile(std::filesystem::path(argv[i]).u8string().c_str());
    return 0;
}
