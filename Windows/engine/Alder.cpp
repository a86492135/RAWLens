// RawLens • GPL-3.0-only
// Windows port of the macOS 3.9.0 Alder 1.7 display curve, sensor
// calibration and metering. No platform colour management in this module.
#include "AlderInternal.h"
#include "NativePlane.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <thread>

namespace alder::impl {
using pixel::Frame;
static inline double SrgbEncode01(double y) {
    if (y <= 0.0) return 0.0;
    if (y >= 1.0) return 1.0;
    return (y <= 0.0031308) ? 12.92 * y : 1.055 * std::pow(y, 1.0 / 2.4) - 0.055;
}

// Alder 1.4. Scene-linear Rec.2020 in, display-linear channels out.
// Shape-preserving Hermite segments: finite black slope, a contrast peak
// around metered grey, then a C1 rational shoulder with no finite hard white.
// Preview metering precedes the user EV offset.
static void BuildAlderYLut(float sceneGain, std::vector<float> &out, double ev, bool extended) {
    constexpr double x[]={0,.003,.012,.025,.05,.10,.18,.32,.60,1,2};
    constexpr double y[]={0,.00023,.0046,.017,.052,.159,.342,.572,.774,.871,.934};
    constexpr int n=sizeof(x)/sizeof(*x);
    double h[n-1], slope[n-1], d[n];
    for(int j=0;j<n-1;j++){
        h[j]=x[j+1]-x[j];
        slope[j]=(y[j+1]-y[j])/h[j];
    }
    d[0]=.055;
    d[n-1]=.041;
    for(int j=1;j<n-1;j++){
        const double a=2*h[j]+h[j-1], b=h[j]+2*h[j-1];
        d[j]=(a+b)/(a/slope[j-1]+b/slope[j]);
    }
    if(!std::isfinite(sceneGain) || sceneGain<=0) sceneGain=1;
    if(!std::isfinite(ev))ev=0;
    const double scale=sceneGain*std::exp2(std::clamp(ev,-1.,1.))/65535.;
    const int count=extended?131071:65536;
    out.resize(count);
    int i=0;
    for(int j=0;j<n-1 && i<count;j++){
        const double inv=1/h[j];
        const double a=h[j]*(d[j]+d[j+1]-2*slope[j]);
        const double b=h[j]*(3*slope[j]-2*d[j]-d[j+1]);
        const double c=h[j]*d[j];
        const int end=int(std::min(double(count),std::ceil(x[j+1]/scale)));
        for(;i<end;i++){
            const double t=(i*scale-x[j])*inv;
            out[i]=float(y[j]+t*(c+t*(b+t*a)));
        }
    }
    constexpr double room=1-y[n-1];
    const double rate=d[n-1]/room;
    for(;i<count;i++) out[i]=float(1-room/(1+rate*(i*scale-x[n-1])));
}

const std::vector<uint16_t> &displayOetf() {
    static const std::vector<uint16_t> oetf = [] {
        std::vector<uint16_t> t(65536);
        for (int i = 0; i < 65536; ++i) {
            const double v = (double)i / 65535.0;
            // oetf：线性 sRGB -> 8bit 定点（g*255*64）
            int q = (int)(SrgbEncode01(v) * 255.0 * 64.0 + 0.5);
            if (q < 0) q = 0;
            if (q > 65535) q = 65535;
            t[i] = (uint16_t)q;
        }
        return t;
    }();
    return oetf;
}

static float SceneGainFromHistogram(const uint32_t hist[256], uint64_t count,
                             int *p50Bin) {
    if (!hist || count == 0) {
        if (p50Bin) *p50Bin = -1;
        return 1.0f;
    }
    const uint64_t target = (count + 1) / 2;
    uint64_t acc = 0;
    int bin = 255;
    for (int i = 0; i < 256; ++i) {
        acc += hist[i];
        if (acc >= target) {
            bin = i;
            break;
        }
    }
    if (p50Bin) *p50Bin = bin;
    // Interpolate the quantile within its bin. Dark bursts otherwise jump
    // in exposure when the median crosses one of the lowest bin boundaries.
    const double fraction = hist[bin] && acc >= target
        ? (double(target) - double(acc - hist[bin])) / hist[bin] : 0.5;
    const double p50 = std::max(0.5, bin + fraction) / 256.0;
    // 高光保护测光：中灰目标给出基础增益，再用 99.9 百分位限制逆光场景的
    // 抬升幅度。两者取较小值，既不会把逆光树叶推成灰雾，也不会让平均亮度
    // 正常的高调画面被压暗。
    double p999 = 1.0;
    const uint64_t target999 = (uint64_t)std::ceil((double)count * 0.999);
    uint64_t acc999 = 0;
    for (int i = 0; i < 256; ++i) {
        acc999 += hist[i];
        if (acc999 >= target999) {
            const double sub = double(target999 - (acc999 - hist[i])) / hist[i];
            p999 = std::max(0.5, i + sub) / 256.0;
            break;
        }
    }
    const double exposure = std::exp2(0.7);
    double gainMid = 0.10 / p50;
    double gainHigh = 1.30 / (p999 * exposure);
    double gain = std::min(gainMid, gainHigh);
    return float(std::round(std::clamp(gain,1.,8.)*1024)/1024);
}

float sceneCurve(const Input& input, const Options& opt, const uint32_t* hist,
                 std::vector<float>& curve) {
    const auto& p=input.f;
    const auto* raw=input.camera;
    int p50=-1;
    float gain=opt.lockedGain;
    if(!std::isfinite(gain) || gain<=0.f){
        gain=SceneGainFromHistogram(hist,((p.w+3)/4)*((p.h+3)/4),&p50);
        float reference=std::clamp(1.45f/std::max(.20f,p.wb[1]),1.f,4.f);
        float metered=gain;
        float blend=metered<reference?.80f:.48f;
        gain=std::round(1024.f*metered*std::pow(reference/metered,blend))/1024.f;
        // Measured with the standard in-camera matrices for these two
        // bodies. Fade out at the extremes. Never stack on an external
        // profile, a manual gain, or an already-metered scene.
        if(raw && raw->codec=="CR3" && (raw->model=="EOS R5 C" || raw->model=="EOS R6 Mark II")){
            const float median=(p50+.5f)*gain/256.f;
            const float shadows=std::clamp((median-.012f)/.038f,0.f,1.f);
            const float highlight=std::clamp((.235f-median)/.12f,0.f,1.f);
            const float lift=(raw->model=="EOS R5 C"?.57f:.502f)*shadows*highlight;
            gain=std::min(8.f,std::round(gain*std::exp2(lift)*1024.f)/1024.f);
        }
        // Keep bright exposures out of the small midtone lift.
        if(raw && raw->codec=="ARW"){
            float key=(p50+.5f)*gain/256.f;
            float guard=std::clamp((.23f-key)/.09f,0.f,1.f);
            gain=std::round(gain*std::exp2(.032f*guard)*1024)/1024;
        }
        // Calibration lives in the auto-metering gain, never the EV field.
        if(raw && raw->codec=="NEF HE"){
            float key=(p50+.5f)*gain/256.f;
            float guard=std::clamp((.23f-key)/.07f,0.f,1.f);
            float bias=raw->model=="Z 9"?.034f:-.128f;
            gain=std::round(gain*std::exp2(bias*guard)*1024)/1024;
        }
    }
    gain=std::clamp(gain,1.f/1024.f,8.f);
    BuildAlderYLut(gain,curve,opt.exposureEV,true);
    return gain;
}

static bool dimensions(unsigned w,unsigned h){
    return w && h && w<=16384 && h<=16384;
}

static void configure(Frame& p,const Options& opt,unsigned iso,bool field){
    p.engine3=1; p.tone=2; p.nh=opt.luma;
    p.sharp=unsigned(std::clamp(opt.sharpenAmount,0,120));
    p.ns=std::clamp(iso,100u,12800u);
    p.chromaISO=opt.chroma?p.ns:0;
    const unsigned threshold=iso>=400?unsigned(std::min(32.f,.46f*std::sqrt(float(iso)))):3u;
    p.sharp|=threshold<<8;
    p.floorG=iso>=400?std::min(1050.f,5.f*std::sqrt(float(iso)))/65535.f:0.f;
    p.noiseShot=(field?3.03e-7f:3.8e-7f)*p.ns;
    float read=std::max(1.25f/p.white,1.8f*p.noiseShot);
    p.noiseRead2=read*read;
    p.headroom=std::clamp(1.f-2.f*std::sqrt(p.noiseShot+p.noiseRead2),.88f,.98f);
}

static bool prepare(const NativePlane& r,const Options& opt,Input& in){
    if(!r.pixels || r.width<32 || r.height<32 || !dimensions(r.rawWidth,r.rawHeight) ||
       r.width>r.rawWidth || r.height>r.rawHeight || r.left>r.rawWidth-r.width ||
       r.top>r.rawHeight-r.height || r.flip>7 || !r.white || r.white>65535)return false;
    in.samples=r.pixels.get();
    in.words=size_t(r.rawWidth)*r.rawHeight;
    const size_t capacity=r.pixels.get_deleter().size;
    if(capacity && capacity<in.words)return false;
    in.camera=&r;
    Frame& p=in.f;
    p.w=r.width;p.h=r.height;p.flip=r.flip;p.fixedWhite=r.fixedWhite;
    p.pitch=r.rawWidth;p.left=r.left;p.top=r.top;
    float largest=0;
    for(int j=0;j<4;j++){
        if(r.phases[j]>3 || r.black[j]>=r.white || !std::isfinite(r.wb[j]) || r.wb[j]<=0)return false;
        p.phases[j]=r.phases[j];p.black[j]=r.black[j];largest=std::max(largest,r.wb[j]);
    }
    p.white=float(r.white-*std::min_element(r.black,r.black+4));
    for(int j=0;j<4;j++)p.wb[j]=r.wb[j]/largest;
    p.clipValue=std::min({p.wb[0],p.wb[1],p.wb[2]});
    const bool field=r.model=="ILCE-1M2" && r.width==8660 && r.height==5784 &&
                     r.black[0]==512 && r.white==16383 && r.iso>=320 && r.iso<=3200;
    configure(p,opt,r.iso,field);
    constexpr double wide[3][3]={{.627452,.329249,.043299},{.069109,.919531,.011360},{.016398,.088030,.895572}};
    pixel::float4* rows[]={&p.r0,&p.r1,&p.r2};
    for(int a=0;a<3;a++)for(int b=0;b<3;b++){
        float value=0;
        for(int k=0;k<3;k++)value+=float(wide[a][k]*r.matrix[k][b]);
        if(!std::isfinite(value) || std::abs(value)>128.f)return false;
        (*rows[a])[b]=value;
    }
    return true;
}

// Workers own disjoint rows and private histograms. Atomics are used only
// between row strips, never on the CPU pixel path. A failed thread launch
// leaves the calling thread to drain any unclaimed rows.
constexpr unsigned maxThreads=32;
template<class Function> static bool rows(unsigned width,unsigned height,const Options& opt,Function fn){
    const unsigned workers=std::min({maxThreads,std::max(1u,std::thread::hardware_concurrency()),
                                     1+width*height/65536u});
    std::atomic<unsigned> next{0};
    auto work=[&](unsigned tid){
        while(!cancelled(opt)){
            unsigned first=next.fetch_add(4,std::memory_order_relaxed);
            if(first>=height)break;
            for(unsigned y=first;y<std::min(height,first+4);++y)fn(tid,y);
        }
    };
    std::vector<std::thread> pool;
    pool.reserve(workers-1);
    for(unsigned t=1;t<workers;t++){
        try {pool.emplace_back(work,t);} catch (...) {break;}
    }
    work(0);
    for(auto& thread:pool)thread.join();
    return !cancelled(opt);
}

struct alignas(64) Histogram {
    uint32_t channel[4][256]{};
};

static bool runCpu(const Input& input,const Options& opt,Result& out){
    const Frame& f=input.f;
    const auto* samples=input.samples;
    const size_t count=size_t(f.w)*f.h;
    auto partial=std::make_unique<Histogram[]>(maxThreads);
    std::unique_ptr<pixel::ushort2[]> green;
    if(!input.linear){
        unsigned peak=0;
        if(!f.fixedWhite){
            unsigned maxima[maxThreads]={};
            if(!rows(f.w,f.h,opt,[&](unsigned tid,unsigned y){
                unsigned m=maxima[tid];
                for(unsigned x=0;x<f.w;x++)
                    m=std::max(m,pixel::signalAt(f,samples,{int(x),int(y)}));
                maxima[tid]=m;
            }))return false;
            peak=*std::max_element(maxima,maxima+maxThreads);
        }
        const float norm=1.f/(!f.fixedWhite && peak>f.white*.75f && peak<f.white?float(peak):f.white);
        green.reset(new pixel::ushort2[count]);
        if(!rows(f.w,f.h,opt,[&](unsigned,unsigned y){
            for(unsigned x=0;x<f.w;x++){
                const pixel::uint2 lane(x,y);
                unsigned col=pixel::bayerSite(f,lane).x;
                green[y*f.w+col]=pixel::greenRAW(f,samples,norm,lane);
            }
        }))return false;
    }
    std::unique_ptr<pixel::Cell[]> scene(new pixel::Cell[count]);
    if(!rows(f.w,f.h,opt,[&](unsigned tid,unsigned y){
        auto* meter=partial[tid].channel[0];
        for(unsigned x=0;x<f.w;x++){
            const pixel::uint2 lane(x,y);
            const unsigned col=input.linear?x:pixel::bayerSite(f,lane).x;
            const unsigned index=y*f.w+col;
            const auto rgb=input.linear?pixel::importLinear(samples+4*index,input.wide)
                                       :pixel::developRAW(f,green.get(),lane);
            scene[index]=pixel::Cell(rgb);
            if(((col|y)&3)==0)++meter[pixel::meter(rgb)];
        }
    }))return false;
    green.reset();
    uint32_t bins[256]={};
    for(unsigned t=0;t<maxThreads;t++)for(int j=0;j<256;j++){
        bins[j]+=partial[t].channel[0][j];
        partial[t].channel[0][j]=0;
    }
    std::vector<float> curve;
    out.gain=sceneCurve(input,opt,bins,curve);
    const auto* encode=displayOetf().data();
    const auto cols=(f.w+7)/8u, lines=(f.h+7)/8u;
    std::unique_ptr<pixel::Cell[]> guide;
    if(needsGuide(f)){
        guide.reset(new pixel::Cell[size_t(cols)*lines]);
        if(!rows(f.w,lines,opt,[&](unsigned,unsigned y){
            for(unsigned x=0;x<cols;x++)guide[y*cols+x]=pixel::chromaGuide(f,scene.get(),{x,y});
        }))return false;
    }
    std::unique_ptr<pixel::uchar4[]> display(new pixel::uchar4[count]);
    const unsigned w=unsigned(out.w),h=unsigned(out.h);
    if(!rows(w,h,opt,[&](unsigned,unsigned y){
        for(unsigned x=0;x<w;x++)
            display[y*w+x]=pixel::displayRAW(f,scene.get(),guide.get(),curve.data(),encode,{x,y});
    }))return false;
    scene.reset();
    guide.reset();
    out.bgra.resize(count*4);
    if(!rows(w,h,opt,[&](unsigned tid,unsigned y){
        auto& hist=partial[tid].channel;
        for(unsigned x=0;x<w;x++){
            auto c=pixel::finish(f,display.get(),{x,y});
            ++hist[0][c.x];++hist[1][c.y];++hist[2][c.z];++hist[3][pixel::luma(c)];
            pixel::writeBGRA(out.bgra.data()+4*(y*w+x),c);
        }
    }))return false;
    for(unsigned t=0;t<maxThreads;t++)for(int c=0;c<4;c++)for(int i=0;i<256;i++)
        out.hist[c][i]+=partial[t].channel[c][i];
    out.device="CPU";
    out.cuda=false;
    return true;
}

static bool render(const Input& input,const Options& opt,Result& out) try {
    out=Result{};
    if(cancelled(opt))return false;
    Result working;
    const auto& f=input.f;
    const bool transpose=f.flip&4;
    working.w=int(transpose?f.h:f.w);
    working.h=int(transpose?f.w:f.h);
    if(opt.cuda){
#if RAWLENS_CUDA
        if(runCuda(input,opt,working)){
            if(cancelled(opt))return false;
            out=std::move(working);
            return true;
        }
        if(cancelled(opt))return false;
        // No partial bytes or histogram from a failed asynchronous kernel.
        std::memset(working.hist,0,sizeof(working.hist));
#else
        working.diagnostic="CUDA support was not built. Using CPU.";
#endif
    }
    if(!runCpu(input,opt,working) || cancelled(opt))return false;
    out=std::move(working);
    return true;
} catch (...) {
    out=Result{};
    out.diagnostic="Alder could not allocate the full-resolution render.";
    return false;
}

static bool linear(const uint16_t* rgba,int width,int height,int iso,bool wide,const Options& opt,Result& out){
    if(!rgba || !dimensions(unsigned(width),unsigned(height))){out=Result{};return false;}
    Input in;
    in.linear=true;
    in.wide=wide;
    in.samples=rgba;
    in.words=size_t(width)*height*4;
    in.f.w=unsigned(width);
    in.f.h=unsigned(height);
    in.f.wb=pixel::float4(1);
    in.f.white=65535;
    in.f.fixedWhite=1;
    configure(in.f,opt,unsigned(std::max(100,iso)),false);
    return render(in,opt,out);
}
} // namespace alder::impl

namespace alder {
bool develop(const NativePlane& raw,const Options& opt,Result& out){
    impl::Input input;
    if(!impl::prepare(raw,opt,input)){out=Result{};return false;}
    return impl::render(input,opt,out);
}
bool develop(const LinearRaw& raw,const Options& opt,Result& out){
    return impl::linear(raw.pixels?raw.pixels[0]:nullptr,raw.width,raw.height,100,true,opt,out);
}
bool developLinear(const uint16_t* rgba,int w,int h,int iso,const Options& opt,Result& out){
    return impl::linear(rgba,w,h,iso,false,opt,out);
}
bool cudaAvailable(std::string* device){
    if(device)device->clear();
#if RAWLENS_CUDA
    return impl::detectCuda(device);
#else
    return false;
#endif
}
} // namespace alder
