// RawLens • GPL-3.0-only
// NVIDIA CUDA backend. Keep the sensor, scene and display planes on the
// selected device. Only metering bins cross back before the final readout.
#include <cuda_runtime.h>
#include "AlderInternal.h"
#include <algorithm>
#include <string>
#include <vector>

namespace alder::impl {
namespace {
using pixel::Frame;
using pixel::Cell;
constexpr unsigned threads=256;
constexpr unsigned blockW=32,blockH=8;
static_assert(blockW*blockH==threads);

__device__ inline unsigned threadIndex() { return threadIdx.y*blockW+threadIdx.x; }
__device__ inline pixel::uint2 site(unsigned first=0) {
    return {blockIdx.x*blockW+threadIdx.x,first+blockIdx.y*blockH+threadIdx.y};
}

__global__ void peakKernel(Frame f,const uint16_t* sensor,unsigned* result) {
    __shared__ unsigned maxima[threads];
    const auto pos=site();
    const unsigned i=threadIndex();
    maxima[i]=(pos.x<f.w && pos.y<f.h)?
        pixel::signalAt(f,sensor,pixel::int2(pos)):0;
    __syncthreads();
    for(unsigned step=threads/2;step>0;step>>=1){
        if(i<step)maxima[i]=pixel::max(maxima[i],maxima[i+step]);
        __syncthreads();
    }
    if(!i)atomicMax(result,maxima[0]);
}

__global__ void greenKernel(Frame f,const uint16_t* sensor,const unsigned* peak,
                            pixel::ushort2* green) {
    auto lane=site();
    if(lane.x>=f.w || lane.y>=f.h)return;
    float m=float(*peak);
    float norm=1.f/(!f.fixedWhite && m>f.white*.75f && m<f.white?m:f.white);
    const auto pos=pixel::bayerSite(f,lane);
    green[pos.y*f.w+pos.x]=pixel::greenRAW(f,sensor,norm,lane);
}

__global__ void sceneKernel(Frame f,const pixel::ushort2* green,const uint16_t* linear,
                            bool wide,Cell* scene,unsigned* meter) {
    const auto lane=site();
    if(lane.x>=f.w || lane.y>=f.h)return;
    const auto pos=linear?lane:pixel::bayerSite(f,lane);
    const unsigned k=pos.y*f.w+pos.x;
    const auto rgb=linear?pixel::importLinear(linear+4*k,wide):pixel::developRAW(f,green,lane);
    scene[k]=Cell(rgb);
    if(((pos.x|pos.y)&3u)==0)atomicAdd(meter+pixel::meter(rgb),1u);
}

// One warp covers four independent 8×8 guide cells. A partial cell
// replicates the last valid site, retaining every eighth lane for reduction.
__global__ void guideKernel(Frame f,const Cell* scene,Cell* guide) {
    auto p=site();
    if(p.y*8>=f.h)return;
    const unsigned x=pixel::min(p.x,f.w-1);
    const pixel::float3 coeff(.2627f,.6780f,.0593f);
    pixel::float4 sum=0;
    #pragma unroll
    for(unsigned j=0;j<8;j++){
        const auto c=scene[pixel::min(p.y*8+j,f.h-1)*f.w+x].rgb();
        float y=pixel::dot(c,coeff);
        sum+=pixel::float4(c,y*y);
    }
    #pragma unroll
    for(int mask=1;mask<=4;mask*=2){
        sum.x+=__shfl_xor_sync(0xffffffffu,sum.x,mask,8);
        sum.y+=__shfl_xor_sync(0xffffffffu,sum.y,mask,8);
        sum.z+=__shfl_xor_sync(0xffffffffu,sum.z,mask,8);
        sum.w+=__shfl_xor_sync(0xffffffffu,sum.w,mask,8);
    }
    if((p.x&7) || p.x>=f.w)return;
    const auto mean=sum*(1.f/64.f);
    const float y=pixel::dot(mean.xyz(),coeff);
    guide[p.y*((f.w+7)/8)+p.x/8]=Cell(pixel::float4(mean.rb()-y,y,pixel::max(0.f,mean.w-y*y)));
}

__global__ void displayKernel(Frame f,const Cell* scene,const Cell* guide,
                              const float* curve,const uint16_t* encode,pixel::uchar4* display,
                              unsigned w,unsigned end,unsigned first) {
    auto pos=site(first);
    if(pos.x<w && pos.y<end)
        display[pos.y*w+pos.x]=pixel::displayRAW(f,scene,guide,curve,encode,pos);
}

// Bin locally to avoid four global increments for every pixel. No early
// returns before the barriers, even on the right and bottom fringes.
__global__ void finishKernel(Frame f,const pixel::uchar4* display,uint8_t* bgra,
                             unsigned* hist,unsigned w,unsigned h) {
    __shared__ unsigned blockHist[1024];
    const unsigned i=threadIndex();
    for(unsigned k=i;k<1024;k+=threads)blockHist[k]=0;
    __syncthreads();
    const auto pos=site();
    if(pos.x<w && pos.y<h){
        const auto c=pixel::finish(f,display,pos);
        pixel::writeBGRA(bgra+4*(pos.y*w+pos.x),c);
        atomicAdd(blockHist+c.x,1u);
        atomicAdd(blockHist+256+c.y,1u);
        atomicAdd(blockHist+512+c.z,1u);
        atomicAdd(blockHist+768+pixel::luma(c),1u);
    }
    __syncthreads();
    for(unsigned k=i;k<1024;k+=threads){
        unsigned n=blockHist[k];
        if(n)atomicAdd(hist+k,n);
    }
}

struct DeviceStorage {
    void* ptr=nullptr;
    DeviceStorage()=default;
    DeviceStorage(const DeviceStorage&)=delete;
    DeviceStorage& operator=(const DeviceStorage&)=delete;
    ~DeviceStorage(){ if(ptr)cudaFree(ptr); }
    void allocate(size_t bytes) {
        cudaError_t status=cudaMalloc(&ptr,bytes);
        if(status!=cudaSuccess)throw status;
    }
    template<class T> T* as()const {return static_cast<T*>(ptr);}
};

struct WorkStream {
    cudaStream_t stream=nullptr;
    WorkStream(){
        auto status=cudaStreamCreateWithFlags(&stream,cudaStreamNonBlocking);
        if(status!=cudaSuccess)throw status;
    }
    WorkStream(const WorkStream&)=delete;
    WorkStream& operator=(const WorkStream&)=delete;
    ~WorkStream(){
        // Early cancellation or a thrown error must fence borrowed host storage.
        cudaStreamSynchronize(stream);
        cudaStreamDestroy(stream);
    }
};

void check(cudaError_t status) {
    if(status!=cudaSuccess)throw status;
}

struct Selection {
    int previous=-1,chosen=-1;
    cudaDeviceProp properties{};
    Selection(){
        int count=0;
        check(cudaGetDeviceCount(&count));
        if(count<=0)throw cudaErrorNoDevice;
        check(cudaGetDevice(&previous));
        for(int i=0;i<count;i++){
            cudaDeviceProp props{};
            if(cudaGetDeviceProperties(&props,i)!=cudaSuccess || props.computeMode==cudaComputeModeProhibited
                || props.warpSize!=32 || props.maxThreadsPerBlock<int(threads))continue;
            if(chosen<0 || props.totalGlobalMem>properties.totalGlobalMem){
                chosen=i;
                properties=props;
            }
        }
        if(chosen<0)throw cudaErrorNoDevice;
        if(chosen!=previous)check(cudaSetDevice(chosen));
    }
    ~Selection(){if(previous!=chosen)cudaSetDevice(previous);}
};
} // namespace

bool detectCuda(std::string* name) try {
    Selection selected;
    cudaFuncAttributes info{};
    check(cudaFuncGetAttributes(&info,displayKernel));
    if(info.maxThreadsPerBlock<int(threads))return false;
    if(name)*name=selected.properties.name;
    return true;
} catch (...) {
    // A missing NVIDIA driver should not leave stale errors for a later probe.
    (void)cudaGetLastError();
    return false;
}

bool runCuda(const Input& input,const Options& opt,Result& out) try {
    Selection selected;
    if(cancelled(opt))return false;
    const auto& f=input.f;
    const unsigned w=unsigned(out.w),h=unsigned(out.h);
    const size_t n=size_t(w)*h;
    const size_t srcSize=input.words*sizeof(uint16_t);
    const size_t uploadSize=std::max(n*4,srcSize);
    const size_t guideSize=needsGuide(f)?size_t((f.w+7)/8)*((f.h+7)/8)*sizeof(Cell):0;
    const size_t sceneSize=n*sizeof(Cell);
    // One shared address per lifetime. Source is overwritten only after
    // ray reconstruction. Green is dead before the final BGRA pass.
    size_t freeBytes=0,totalBytes=0;
    check(cudaMemGetInfo(&freeBytes,&totalBytes));
    if(freeBytes<uploadSize+sceneSize+guideSize+n*4+32u*1024*1024)throw cudaErrorMemoryAllocation;

    DeviceStorage source,scene,green,guide,bins,curve,encode;
    source.allocate(uploadSize);
    green.allocate(n*4);
    scene.allocate(sceneSize);
    if(guideSize)guide.allocate(guideSize);
    bins.allocate(1024*sizeof(unsigned));
    const auto& codes=displayOetf();
    std::vector<float> lut;
    unsigned meter[256]{};
    // Keep the stream destructor ahead of all referenced host buffers.
    WorkStream commands;
    cudaStream_t st=commands.stream;
    const dim3 block(blockW,blockH);
    const dim3 grid((f.w+blockW-1)/blockW,(f.h+blockH-1)/blockH);
    const auto* sensor=source.as<uint16_t>();
    auto* tmp=green.as<pixel::ushort2>();
    auto* sceneCells=scene.as<Cell>();
    auto* guideCells=guide.as<Cell>();
    auto* histogram=bins.as<unsigned>();
    check(cudaMemsetAsync(histogram,0,1024*sizeof(unsigned),st));
    check(cudaMemcpyAsync(source.ptr,input.samples,srcSize,cudaMemcpyHostToDevice,st));
    if(!input.linear){
        // Keep the maximum outside the 256 metering bins.
        if(!f.fixedWhite){
            peakKernel<<<grid,block,0,st>>>(f,sensor,histogram+256);
            check(cudaGetLastError());
        }
        greenKernel<<<grid,block,0,st>>>(f,sensor,histogram+256,tmp);
        check(cudaGetLastError());
    }
    sceneKernel<<<grid,block,0,st>>>(f,tmp,input.linear?sensor:nullptr,input.wide,sceneCells,histogram);
    check(cudaGetLastError());
    if(guideSize){
        const dim3 guideGrid((f.w+blockW-1)/blockW,(f.h+8*blockH-1)/(8*blockH));
        guideKernel<<<guideGrid,block,0,st>>>(f,sceneCells,guideCells);
        check(cudaGetLastError());
    }
    check(cudaMemcpyAsync(meter,histogram,sizeof(meter),cudaMemcpyDeviceToHost,st));
    check(cudaStreamSynchronize(st));
    if(cancelled(opt))return false;
    out.gain=sceneCurve(input,opt,meter,lut);
    curve.allocate(lut.size()*sizeof(float));
    encode.allocate(codes.size()*sizeof(uint16_t));
    check(cudaMemcpyAsync(curve.ptr,lut.data(),lut.size()*sizeof(float),cudaMemcpyHostToDevice,st));
    check(cudaMemcpyAsync(encode.ptr,codes.data(),codes.size()*sizeof(uint16_t),cudaMemcpyHostToDevice,st));
    check(cudaMemsetAsync(histogram,0,1024*sizeof(unsigned),st));
    auto* display=source.as<pixel::uchar4>();
    // Bound launches to avoid one long WDDM watchdog interval on slow GPUs.
    for(unsigned first=0;first<h;first+=512){
        if(cancelled(opt))return false;
        const auto end=std::min(first+512,h);
        const dim3 region((w+blockW-1)/blockW,(end-first+blockH-1)/blockH);
        displayKernel<<<region,block,0,st>>>(f,sceneCells,guideCells,curve.as<float>(),
                                             encode.as<uint16_t>(),display,w,end,first);
        check(cudaGetLastError());
        if((first&2047)==1536)check(cudaStreamSynchronize(st));
    }
    if(cancelled(opt))return false;
    const dim3 finalGrid((w+blockW-1)/blockW,(h+blockH-1)/blockH);
    finishKernel<<<finalGrid,block,0,st>>>(f,display,green.as<uint8_t>(),histogram,w,h);
    check(cudaGetLastError());
    out.bgra.resize(n*4);
    check(cudaMemcpyAsync(out.bgra.data(),green.ptr,n*4,cudaMemcpyDeviceToHost,st));
    check(cudaMemcpyAsync(out.hist,histogram,sizeof(out.hist),cudaMemcpyDeviceToHost,st));
    check(cudaStreamSynchronize(st));
    for(const auto& channel:out.hist){
        size_t samples=0;
        for(auto value:channel)samples+=value;
        if(samples!=n){
            out.diagnostic="CUDA histogram mismatch. Using CPU.";
            return false;
        }
    }
    out.device=selected.properties.name;
    out.cuda=true;
    return true;
} catch (cudaError_t status) {
    const char* reason=cudaGetErrorString(status);
    out.diagnostic=std::string("CUDA: ")+(reason?reason:"unknown error")+". Using CPU.";
    (void)cudaGetLastError();
    return false;
}
} // namespace alder::impl
