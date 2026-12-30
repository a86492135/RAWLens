// RawLens • GPL-3.0-only
#include "Alder.h"
#include "NativePlane.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>

namespace {
void check(bool ok,const char* what) {
    if(!ok)throw std::runtime_error(what);
}
void verify(const alder::Result& r,int width,int height){
    check(r.w==width && r.h==height,"orientation");
    check(r.bgra.size()==size_t(width)*height*4,"size");
    check(r.gain>0 && std::isfinite(r.gain),"gain");
    uint32_t hist[4][256]={};
    for(size_t i=0;i<r.bgra.size();i+=4){
        auto p=r.bgra.data()+i;
        check(p[3]==255,"alpha");
        ++hist[0][p[2]]; ++hist[1][p[1]]; ++hist[2][p[0]];
        ++hist[3][(77*p[2]+150*p[1]+29*p[0])>>8];
    }
    check(std::memcmp(hist,r.hist,sizeof(hist))==0,"histogram mismatch");
}
uint64_t luminance(const alder::Result& r){
    uint64_t sum=0;
    for(int i=1;i<256;i++)sum+=uint64_t(i)*r.hist[3][i];
    return sum;
}
void parity(const alder::Result& cpu,const alder::Result& gpu){
    verify(gpu,cpu.w,cpu.h);
    check(gpu.cuda,"CUDA kernel failed");
    size_t changed=0;
    uint64_t total=0;
    int peak=0;
    for(size_t j=0;j<gpu.bgra.size();j++){
        int delta=std::abs(int(gpu.bgra[j])-int(cpu.bgra[j]));
        peak=std::max(peak,delta);
        total+=delta;
        changed+=(delta>1);
    }
    double avg=double(total)/(cpu.w*cpu.h*3);
    std::printf("CUDA vs CPU: %dx%d, MAE %.6f, max %d, channels over 1: %zu\n",
                cpu.w,cpu.h,avg,peak,changed);
    check(peak<=12 && avg<.35,"CUDA colour mismatch");
}
NativePlane mosaic(){
    NativePlane p;
    p.width=269;p.height=141;p.rawWidth=282;p.rawHeight=159;p.left=5;p.top=7;
    p.white=16383;p.iso=3200;p.bits=14;p.codec="ARW";p.model="Synthetic";
    p.phases[0]=0;p.phases[1]=1;p.phases[2]=3;p.phases[3]=2;
    p.wb[0]=2.f;p.wb[1]=1.f;p.wb[2]=1.6f;p.wb[3]=1.f;
    p.matrix[0][0]=p.matrix[1][1]=p.matrix[2][2]=1.f;
    for(unsigned i=0;i<4;i++)p.black[i]=512+i;
    size_t count=size_t(p.rawWidth)*p.rawHeight;
    p.pixels=decodeBuffers::Mosaic::take(count);
    std::fill_n(p.pixels.get(),count,uint16_t(0x7777));
    for(unsigned y=0;y<p.height;y++)for(unsigned x=0;x<p.width;x++){
        unsigned phase=p.phases[(y%2)*2+x%2];
        unsigned wave=(x+2*y)*17+((x*19+y*37)%237)+(x>141?2527:0);
        p.pixels[(y+p.top)*p.rawWidth+x+p.left]=uint16_t(wave/p.wb[phase]+p.black[phase]);
    }
    return p;
}
} // namespace

int main(int argc,char** argv) try {
    const bool requireCuda=argc>1 && std::string(argv[1])=="--require-cuda";
    std::string name;
    const bool available=alder::cudaAvailable(&name);
    if(requireCuda)check(available,"CUDA requested but unavailable");
    std::printf("Alder backend probe: %s\n",available?name.c_str():"CPU");
    auto p=mosaic();
    const std::vector<uint16_t> original(p.pixels.get(),p.pixels.get()+size_t(p.rawWidth)*p.rawHeight);
    alder::Options o;
    o.cuda=false;
    alder::Result cpu,other;
    for(unsigned flip=0;flip<8;flip++){
        p.flip=flip;
        p.iso=(flip&1)?12800:400;
        p.fixedWhite=(flip&2)!=0;
        check(alder::develop(p,o,cpu),"CFA development failed");
        verify(cpu,flip&4?p.height:p.width,flip&4?p.width:p.height);
        if(available || !flip){
            auto autoOpt=o;autoOpt.cuda=true;
            check(alder::develop(p,autoOpt,other),"GPU/fallback failed");
            if(available)parity(cpu,other);
            else check(!other.cuda && !other.diagnostic.empty() && other.bgra==cpu.bgra,"fallback");
        }
    }
    check(std::equal(original.begin(),original.end(),p.pixels.get()),"source pixels mutated");
    p.flip=0;
    o.lockedGain=1.75f;
    o.exposureEV=-1;
    check(alder::develop(p,o,cpu),"negative EV");
    o.exposureEV=1;
    check(alder::develop(p,o,other),"positive EV");
    check(cpu.gain==1.75f && other.gain==cpu.gain &&
          luminance(other)>luminance(cpu),"locked exposure");
    o.sharpenAmount=0;o.luma=false;o.chroma=false;
    check(alder::develop(p,o,cpu) && other.bgra!=cpu.bgra,"detail settings");
    p.top=p.rawHeight;
    check(!alder::develop(p,o,other) && other.bgra.empty(),"invalid crop");
    p.top=7;
    const auto wb=p.wb[0];
    p.wb[0]=std::numeric_limits<float>::infinity();
    check(!alder::develop(p,o,other) && other.bgra.empty(),"invalid white balance");
    p.wb[0]=wb;
    const auto pitch=p.rawWidth;
    p.rawWidth=pitch+8;
    check(!alder::develop(p,o,other) && other.bgra.empty(),"wrong source capacity");
    p.rawWidth=pitch;
    std::atomic<int> cancel{1};
    o.cancel=&cancel;
    check(!alder::develop(p,o,cpu) && cpu.bgra.empty(),"cancel");
    o=alder::Options{};o.cuda=false;
    constexpr int width=65,height=23;
    std::vector<uint16_t> rgba(width*height*4);
    for(size_t i=0;i<rgba.size();++i)rgba[i]=uint16_t(i*29);
    check(alder::developLinear(rgba.data(),width,height,400,o,cpu),"linear sRGB");
    verify(cpu,width,height);
    if(available){
        auto gpu=o;gpu.cuda=true;
        check(alder::developLinear(rgba.data(),width,height,400,gpu,other),"linear CUDA");
        parity(cpu,other);
    }
    check(!alder::developLinear(nullptr,width,height,100,o,other),"null input accepted");
    check(!alder::developLinear(rgba.data(),-1,height,100,o,other),"bad dimensions");
    LinearRaw arq;
    arq.width=width;arq.height=height;
    arq.pixels=std::make_unique<LinearPixel[]>(width*height);
    std::memcpy(arq.pixels.get(),rgba.data(),rgba.size()*sizeof(uint16_t));
    check(alder::develop(arq,o,other),"ARQ");
    verify(other,width,height);
    check(other.bgra!=cpu.bgra,"linear colour spaces should differ for coloured input");
    if(available){
        auto gpu=o;gpu.cuda=true;
        check(alder::develop(arq,gpu,cpu),"ARQ CUDA");
        parity(other,cpu);
    }
    // Cross both the CUDA stripe and stream-checkpoint boundaries with a
    // partial final block. Include tiny WIC frames to exercise tap clamping.
    for(int h:{1,2053}){
        const int w=h==1?1:47;
        rgba.resize(size_t(w)*h*4);
        for(size_t i=0;i<rgba.size();++i)rgba[i]=uint16_t((i*13+39)%63000);
        o.chroma=false;o.luma=true;o.sharpenAmount=55;
        check(alder::developLinear(rgba.data(),w,h,100,o,cpu),"linear strips");
        verify(cpu,w,h);
        if(available){
            auto gpu=o;gpu.cuda=true;
            check(alder::developLinear(rgba.data(),w,h,100,gpu,other),"linear CUDA strips");
            parity(cpu,other);
        }
    }
    std::puts("Alder smoke tests passed.");
    return 0;
} catch (const std::exception& e){
    std::fprintf(stderr,"Alder test failed: %s\n",e.what());
    return 1;
}
