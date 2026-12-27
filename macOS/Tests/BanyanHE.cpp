// RawLens macOS • GPL-3.0-only
#include "../HEPlane.h"
#include <random>
#include <string>
#include <cstdio>
#include <cassert>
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

int main(){
    checkModes();
    for(unsigned n=8;n<=16;++n)
        for(unsigned planes=1;planes<=15;++planes)checkLengths(n,planes);

    for(int i=-32768;i<=32767;++i){
        int64_t delta=i+32768-16255;
        int64_t dx=delta>0?(delta*84429+32768)>>16:delta;
        int64_t sq=(dx*dx+32768)>>16;
        int expected=std::clamp(int((4032+(delta>0?sq:-sq)+2)>>2),0,16383);
        assert(vget_lane_u16(Rebuild::quantize(vdupq_n_s32(i)),0)==expected);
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
    int middle=vget_lane_u16(Rebuild::quantize(vdupq_n_s32(0)),0);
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
