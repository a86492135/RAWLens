// RawLens for macOS, 2026-12-22. GPL-3.0-only.
#import "Bridge.h"
#import <Metal/Metal.h>
#include "raw_engine.h"
#include "libraw/libraw.h"
#include "Sensor.h"
#include <malloc/malloc.h>
#include <unistd.h>

namespace {
// Only the private, fully overwritten linear plane is eligible. A live
// exposure source, including an in-flight re-render or warmup, owns its
// plane exclusively. BGRA, fit, RAW input and UI buffers never enter here.
struct LinearPool {
    std::mutex mutex;
    id<MTLBuffer> spare=nil;
    size_t requested=0;
    id<MTLBuffer> take(size_t bytes) {
        std::lock_guard<std::mutex> guard(mutex);
        requested=bytes;
        id<MTLBuffer> buffer=spare;
        spare=nil;
        return buffer.length==bytes ? buffer:nil;
    }
    void give(id<MTLBuffer> buffer) {
        if(!buffer)return;
        std::lock_guard<std::mutex> guard(mutex);
        if(buffer.length==requested && !spare)spare=buffer;
    }
    void clear(){
        std::lock_guard<std::mutex> guard(mutex);
        spare=nil;
        requested=0;
    }
};
struct Engine {
    std::shared_ptr<LinearPool> pool=std::make_shared<LinearPool>();
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    id<MTLCommandQueue> queue = [device newCommandQueue];
    id<MTLComputePipelineState> pipelines[8];
    NSString *status = @"无 Metal 设备，使用 CPU";
    bool ready=false;
    std::mutex lock;
    // Green reconstruction and display share a transient 4-byte plane.
    // This scratch never escapes to the UI or the per-photo cache.
    id<MTLBuffer> scratch=nil, guide=nil, sensorUpload=nil, curve=nil, agxEncoding=nil, rawEncoding=nil;
    float lastGain=-1;
    double lastEV=0;
    bool extended=false;
    uint64_t frame=0;
    void recycleLater(){
        uint64_t ticket=++frame;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW,5*NSEC_PER_SEC),
            dispatch_get_global_queue(QOS_CLASS_UTILITY,0),^{
                std::lock_guard<std::mutex> guard(lock);
                if(ticket==frame){scratch=nil;guide=nil;sensorUpload=nil;pool->clear();}
            });
    }
    // Match the GPU SIMD width for contiguous row loads. Display and
    // histogram reductions with shared 16x16 tiles keep their fixed shape.
    MTLSize rowGroup(int pass) const {
        auto pipeline=pipelines[pass];
        NSUInteger lanes=pipeline.threadExecutionWidth;
        NSUInteger capacity=pipeline.maxTotalThreadsPerThreadgroup;
        if(!lanes || lanes>capacity)return MTLSizeMake(1,1,1);
        return MTLSizeMake(lanes,std::min<NSUInteger>(4,capacity/lanes),1);
    }
    // Encoded after reconstruction on the same ordered queue as display.
    // No guide persists with a frame. Exposure warmup uses the identical pass.
    id<MTLBuffer> encodeGuide(id<MTLCommandBuffer> cmd,const Params& p,id<MTLBuffer> linear){
        if(!p.engine3 || p.ns<320 || !(p.crop[3] || p.nh || (p.sharp&255)))return linear; // unused binding
        const uint w=(p.w+7)/8,h=(p.h+7)/8;
        const size_t bytes=size_t(w)*h*8;
        if(guide.length<bytes || guide.length>2*bytes)
            guide=[device newBufferWithLength:bytes options:MTLResourceStorageModePrivate];
        if(!guide)return nil;
        auto enc=[cmd computeCommandEncoder];
        if(!enc)return nil;
        [enc setComputePipelineState:pipelines[7]];
        [enc setBytes:&p length:sizeof(p) atIndex:0];
        [enc setBuffer:linear offset:0 atIndex:1];
        [enc setBuffer:guide offset:0 atIndex:2];
        [enc dispatchThreads:MTLSizeMake(w,h,1) threadsPerThreadgroup:rowGroup(7)];
        [enc endEncoding];
        return guide;
    }
    Engine(){
        if (!device || !queue) return;
        NSError *error=nil;
        NSURL *url=[NSBundle.mainBundle URLForResource:@"Develop" withExtension:@"metal"];
        NSString *src=url?[NSString stringWithContentsOfURL:url encoding:NSUTF8StringEncoding error:&error]:nil;
        auto lib=src?[device newLibraryWithSource:src options:nil error:&error]:nil;
        if (!lib){status=error.localizedDescription ?: @"缺少 Develop.metal";return;}
        int i=0;
        for(NSString *name in @[@"maximumRAW",@"greenRAW",@"developRAW",@"displayRAW",@"finishRAW",@"warmScene",@"presentScene",@"chromaGuide"]){
            id<MTLFunction> fn=[lib newFunctionWithName:name];
            pipelines[i]=fn?[device newComputePipelineStateWithFunction:fn error:&error]:nil;
            if(!pipelines[i++]){status=error.localizedDescription ?: name;return;}
        }
        ready=true; status=device.name;
    }
};
Engine& engine(){static Engine e;return e;}
}
bool MetalAvailable(){return engine().ready;}
NSString *RLMetalStatus(){return engine().status;}

// This buffer belongs to a photo, never to the reusable engine scratch.
// Each plane is read-only once published. An idle task can promote
// the unfiltered source to an equivalent filtered plane under the engine lock.
// The dimensions, metering, profile and storage cost never change.
struct ExposureSource {
    Params params;
    id<MTLBuffer> linear,profile;
    uint hues=0,sats=0;
    float gain;
    int p50;
    bool filtered=false;
    std::shared_ptr<LinearPool> pool;
    ~ExposureSource(){if(pool)pool->give(linear);}
};

static bool render(LibRaw *raw,const DecodeOptions &opt,ImageData &out,
                   const float *table=nullptr,uint hues=0,uint sats=0) try {
    const auto prior=out.exposureSource;
    Params p{};
    if(prior) p=prior->params;
    else if(!raw || !prepare(*raw,opt,p)) return false;
    Engine& e=engine();
    if(!e.ready)return false;
    std::lock_guard<std::mutex> guard(e.lock);
    if(opt.cancelled())return false;
    auto dev=e.device;
    const size_t count=size_t(p.w)*p.h;
    auto start=std::chrono::steady_clock::now();
    auto allocate=[&](size_t len){return [dev newBufferWithLength:len options:MTLResourceStorageModeShared];};
    auto upload=[&](const void *ptr,size_t len){return [dev newBufferWithBytes:ptr length:len options:MTLResourceStorageModeShared];};
    // The upload buffer is owned by the serialized engine until both
    // command buffers complete. Never pool the per-photo output buffers.
    id<MTLBuffer> bins=allocate(4100), sensor=nil, linear=nil;
    // The DCP hue/saturation map belongs to this photo, including EV re-renders.
    id<MTLBuffer> profile=nil;
    if(prior){
        profile=prior->profile; hues=prior->hues; sats=prior->sats;
    }else if(hues || sats){
        if(!table || hues<2 || hues>360 || sats<2 || sats>256)return false;
        profile=upload(table,sizeof(float)*3*hues*sats);
        if(!profile)return false;
    }
    e.recycleLater();
    if(prior) linear=prior->linear;
    else {
        const auto& s=raw->imgdata.sizes;
        p.crop[0]=s.raw_pitch/2; p.crop[1]=s.left_margin; p.crop[2]=s.top_margin;
        size_t bytes=size_t(s.raw_pitch)*s.raw_height;
        if(p.crop[0]<s.raw_width||bytes>dev.maxBufferLength||count*8>dev.maxBufferLength ||
           count*20>dev.recommendedMaxWorkingSetSize/2)return false;
        if(!raw->imgdata.rawdata.raw_image || !bytes)return false;
        // Only borrow the start of LibRaw's own contiguous allocation. Never
        // expose a partial trailing page, a pointer into a mapped source file,
        // or a packed external decoder buffer. The first command completes
        // synchronously before the caller is allowed to recycle LibRaw.
        auto pixels=raw->imgdata.rawdata.raw_image;
        const size_t page=size_t(getpagesize());
        const size_t rounded=((bytes+page-1)/page)*page;
        if(dev.hasUnifiedMemory && raw->imgdata.rawdata.raw_alloc==pixels &&
           uintptr_t(pixels)%page==0 && rounded<=dev.maxBufferLength &&
           malloc_size(pixels)>=rounded){
            sensor=[dev newBufferWithBytesNoCopy:pixels length:rounded
                options:MTLResourceStorageModeShared deallocator:nil];
        }
        if(!sensor){
            if(e.sensorUpload.length<bytes || e.sensorUpload.length>2*bytes)
                e.sensorUpload=allocate(bytes);
            sensor=e.sensorUpload;
            if(!sensor)return false;
            memcpy(sensor.contents,pixels,bytes);
        }
        if(opt.cancelled())return false;
        // One spare at most, only while actively browsing on a device with
        // adequate memory. Varying resolutions drop the old allocation.
        if(p.engine3 && count*8<=420000000 && count*8<=dev.recommendedMaxWorkingSetSize/24 &&
           dev.currentAllocatedSize<dev.recommendedMaxWorkingSetSize/2)
            linear=e.pool->take(count*8);
        else e.pool->clear();
        if(!linear)linear=[dev newBufferWithLength:count*8 options:MTLResourceStorageModePrivate];
    }
    const bool keep=p.tone && count*12<=dev.recommendedMaxWorkingSetSize/5 && count*12<=800000000;
    const bool filtered=prior && prior->filtered;
    if(!filtered){
        if(e.scratch.length<count*4 || e.scratch.length>count*8)
            e.scratch=[dev newBufferWithLength:count*4 options:MTLResourceStorageModePrivate];
        if(!e.scratch)return false;
    }
    if(!bins || !linear)return false;
    const uint w=p.flip&4?p.h:p.w,h=p.flip&4?p.w:p.h;
    // Generate the scrolling/fit rendition inside the final shader.
    // One extra byte per source pixel, no readback or separate GPU pass.
    const uint fw=(w+1)/2,fh=(h+1)/2;
    const size_t fitBytes=size_t(fw)*fh*4;
    id<MTLBuffer> fit=nil, result=nil, guide=nil;
    const bool makeFitImage=std::max(w,h)>=5000 && fitBytes<=96000000 &&
                            count*21<=dev.recommendedMaxWorkingSetSize/2;
    id<MTLCommandBuffer> cmd=nil;
    auto run=[&](int index,id<MTLBuffer> input,id<MTLBuffer> output,id<MTLBuffer> curve=nil,id<MTLBuffer> encode=nil){
        if(index==0 || index==2 || index==4 || index==6){
            auto clear=[cmd blitCommandEncoder];
            [clear fillBuffer:bins range:NSMakeRange(0,4096) value:0];
            [clear endEncoding];
        }
        auto enc=[cmd computeCommandEncoder];
        [enc setComputePipelineState:e.pipelines[index]];
        [enc setBytes:&p length:sizeof p atIndex:0];
        [enc setBuffer:input offset:0 atIndex:1];
        if(output)[enc setBuffer:output offset:0 atIndex:2];
        [enc setBuffer:bins offset:0 atIndex:3];
        if(curve)[enc setBuffer:curve offset:0 atIndex:4];
        if(encode)[enc setBuffer:encode offset:0 atIndex:5];
        if(index==3)[enc setBuffer:guide offset:0 atIndex:8];
        if(index==3 || index==6){
            const uint dims[]={hues,sats};
            [enc setBuffer:(profile ?: bins) offset:0 atIndex:6];
            [enc setBytes:dims length:sizeof dims atIndex:7];
        }
        if(index==4 || index==6){
            const uint makeFit=fit!=nil;
            NSUInteger slot=index==6?8:4;
            [enc setBuffer:(fit ?: bins) offset:(fit ? 0:4096) atIndex:slot];
            [enc setBytes:&makeFit length:sizeof(makeFit) atIndex:slot+1];
        }
        auto group=(index==4 || index==6) ? MTLSizeMake(16,16,1):e.rowGroup(index);
        if(index==4 || index==6)[enc dispatchThreadgroups:MTLSizeMake((w+15)/16,(h+15)/16,1) threadsPerThreadgroup:group];
        else [enc dispatchThreads:MTLSizeMake(index==3?w:p.w,index==3?h:p.h,1) threadsPerThreadgroup:group];
        [enc endEncoding];
    };
    auto complete=[&](){[cmd commit];[cmd waitUntilCompleted];return cmd.status==MTLCommandBufferStatusCompleted;};
    if(!prior){
        cmd=[e.queue commandBuffer];
        if(!p.fixedWhite)run(0,sensor,nil);
        run(1,sensor,e.scratch);
        run(2,e.scratch,linear);
        // The local guide depends only on scene colour. Build it in the
        // first submission so display does not wait on a separate encoder
        // after metering. Retain the sensor until the command has completed.
        guide=e.encodeGuide(cmd,p,linear);
        if(!guide)return false;
        // Allocate the independent display targets while the GPU reconstructs
        // the sensor plane. Never release borrowed RAW storage before the fence.
        [cmd commit];
        @try {
            if(!opt.cancelled()){
                result=allocate(count*4);
                if(makeFitImage)fit=allocate(fitBytes);
            }
        } @finally {
            [cmd waitUntilCompleted];
        }
        if(cmd.status!=MTLCommandBufferStatusCompleted || opt.cancelled())return false;
        sensor=nil;
    }else{
        result=allocate(count*4);
        if(makeFitImage)fit=allocate(fitBytes);
    }
    auto mid=std::chrono::steady_clock::now();
    auto hist=static_cast<unsigned*>(bins.contents);
    float gain=prior ? prior->gain : 1;
    int p50=prior ? prior->p50 : -1;
    if(p.tone){
        if(!prior) gain=opt.lockedGain?opt.lockedGain/1024.f:SceneGainFromHistogram(hist,((p.w+3)/4)*((p.h+3)/4),&p50);
        // WB normalisation divides all channels by the largest multiplier.
        // Anchor ordinary exposures to green instead of forcing bright scenes
        // back to middle grey. Blend in the histogram in stops. Preserve manual
        // locks and cached gains exactly; never meter a second time on EV edits.
        if(p.engine3 && !prior && !opt.lockedGain){
            float reference=std::clamp(1.45f/std::max(.20f,p.wb[1]),1.f,4.f);
            float metered=gain;
            float blend=metered<reference?.80f:.48f;
            gain=std::round(1024.f*metered*std::pow(reference/metered,blend))/1024.f;
        }
        if(!e.curve || e.lastGain!=gain || e.lastEV!=opt.exposureEV || e.extended!=bool(p.engine3)){
            std::vector<float> y;
            BuildAgxYLut(gain,y,opt.exposureEV,p.engine3);
            e.extended=p.engine3;
            e.lastEV=opt.exposureEV;
            if(e.curve.length!=4*y.size()) e.curve=allocate(4*y.size());
            if(e.curve) memcpy(e.curve.contents,y.data(),4*y.size());
            e.lastGain=gain;
        }
        if(!e.agxEncoding){
            const auto &lut=GetAgxOetf();
            e.agxEncoding=upload(lut.data(),2*lut.size());
        }
    }else if(!e.rawEncoding){
        std::vector<uint16_t> lut;
        BuildDisplayLut(lut);
        e.rawEncoding=upload(lut.data(),2*lut.size());
    }
    id<MTLBuffer> curve=p.tone?e.curve:bins,encode=p.tone?e.agxEncoding:e.rawEncoding;
    if(!result||!curve||!encode||opt.cancelled())return false;
    cmd=[e.queue commandBuffer];
    if(filtered)run(6,linear,result,curve,encode);
    else{
        if(prior)guide=e.encodeGuide(cmd,p,linear);
        if(!guide)return false;
        run(3,linear,e.scratch,curve,encode);
        run(4,e.scratch,result);
    }
    if(!complete()||opt.cancelled())return false;
    for(int i=0;i<4;i++){
        size_t n=0;for(int k=0;k<256;k++)n+=hist[i*256+k];
        if(n!=count)return false;
    }
    // An aliasing shared_ptr points at mapped BGRA bytes, but owns a strong
    // Metal buffer reference. Never recycle a result still used by the UI.
    struct Storage {id<MTLBuffer> buffer; explicit Storage(id<MTLBuffer> b):buffer(b){}};
    out.sharedPixels=std::shared_ptr<void>(std::make_shared<Storage>(result),result.contents);
    // On EV re-render even an allocation failure must drop the old fit image.
    out.fitPixels.reset();
    out.previewW=out.previewH=0;
    if(fit){
        out.fitPixels=std::shared_ptr<void>(std::make_shared<Storage>(fit),fit.contents);
        out.previewW=fw;out.previewH=fh;
    }
    memcpy(out.histR,hist,1024);memcpy(out.histG,hist+256,1024);
    memcpy(out.histB,hist+512,1024);memcpy(out.histL,hist+768,1024);
    out.w=w;out.h=h;out.metal=true;out.engine3=p.engine3;
    if(!prior)out.sonyNoise=p.engine3 && fieldProfile(*raw);
    out.quality=p.xt?90:91;out.sceneGain=gain;out.sceneP50Bin=p50;
    if(prior){
        // Leave original per-stage decode timings intact.
        out.adjustmentMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        return true;
    }
    if(keep){
        auto source=std::make_shared<ExposureSource>();
        source->profile=profile;source->hues=hues;source->sats=sats;
        if(p.engine3)source->pool=e.pool;
        source->params=p;source->linear=linear;source->gain=gain;source->p50=p50;
        out.exposureSource=std::move(source);
    }
    out.processMs=std::chrono::duration<double,std::milli>(mid-start).count();
    out.convertMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-mid).count();
    return true;
}catch(...){return false;}

bool MetalDevelop(LibRaw &raw,const DecodeOptions &opt,ImageData &out,
                  const float *table,uint hues,uint sats) {
    return render(&raw,opt,out,table,hues,sats);
}
bool MetalReExpose(ImageData &out,const DecodeOptions &opt) {
    return out.exposureSource && render(nullptr,opt,out);
}

// Once a user dwells on a full-size frame, move the expensive, EV-independent
// neighbourhood filter off the adjustment path. Keep the unfiltered source
// usable until the new plane is complete. No display scratch, histogram or per-engine
// lookup table is touched. Foreground work never waits for the CPU lock here.
bool MetalPrepareExposure(const ImageData &data) try {
    const auto source=data.exposureSource;
    if(!source || !source->params.engine3)return false;
    auto &e=engine();
    const auto &p=source->params;
    const size_t bytes=size_t(p.w)*p.h*8;
    std::unique_lock<std::mutex> guard(e.lock,std::try_to_lock);
    if(!guard)return false;
    if(source->filtered)return true;
    auto dev=e.device;
    const size_t budget=dev.recommendedMaxWorkingSetSize;
    if(bytes>budget/10 || dev.currentAllocatedSize>budget/2)return false;
    id<MTLBuffer> filtered=source->pool && bytes<=420000000 && bytes<=budget/24 ?
        source->pool->take(bytes):nil;
    if(!filtered)filtered=[dev newBufferWithLength:bytes options:MTLResourceStorageModePrivate];
    if(!filtered)return false;
    auto cmd=[e.queue commandBuffer];
    auto guide=e.encodeGuide(cmd,p,source->linear);
    if(!guide)return false;
    auto enc=[cmd computeCommandEncoder];
    if(!enc)return false;
    [enc setComputePipelineState:e.pipelines[5]];
    [enc setBytes:&p length:sizeof(p) atIndex:0];
    [enc setBuffer:source->linear offset:0 atIndex:1];
    [enc setBuffer:filtered offset:0 atIndex:2];
    [enc setBuffer:guide offset:0 atIndex:8];
    [enc dispatchThreads:MTLSizeMake(p.w,p.h,1) threadsPerThreadgroup:e.rowGroup(5)];
    [enc endEncoding];
    [cmd commit];
    guard.unlock();
    [cmd waitUntilCompleted];
    if(cmd.status!=MTLCommandBufferStatusCompleted)return false;
    guard.lock();
    if(!source->filtered){
        if(source->pool)source->pool->give(source->linear);
        source->linear=filtered;
        source->filtered=true;
    }
    return true;
}catch(...){return false;}
