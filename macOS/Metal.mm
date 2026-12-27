// RawLens for macOS, 2026-12-22. GPL-3.0-only.
#import "Bridge.h"
#import <Metal/Metal.h>
#include "raw_engine.h"
#include "NativePlane.h"
#include "Sensor.h"
#include <malloc/malloc.h>
#include <unistd.h>

namespace {
// Buffers are checked out exclusively. The linear plane is private and
// rounded to reusable size classes. Shared display buffers are size-classed
// and return only after both the last CGDataProvider and frame let go.
struct PlanePool {
    std::mutex mutex;
    id<MTLBuffer> slots[10]={};
    size_t budget=0;
    void clear(){
        std::lock_guard<std::mutex> guard(mutex);
        for(auto &v:slots)v=nil;
        budget=0;
    }
    id<MTLBuffer> take(size_t bytes,size_t limit){
        std::lock_guard<std::mutex> guard(mutex);
        budget=limit;
        for(auto &v:slots)if(v && v.length==bytes){
            id<MTLBuffer> result=v;
            v=nil;
            return result;
        }
        return nil;
    }
    void give(id<MTLBuffer> v){
        if(!v)return;
        std::lock_guard<std::mutex> guard(mutex);
        // Most recently returned size first. Never cache two of the
        // same size and never let late releases refill an idle pool.
        if(v.length>budget)return;
        for(auto &slot:slots)if(slot.length==v.length)return;
        for(auto &slot:slots){
            if(!v)break;
            id<MTLBuffer> old=slot;
            slot=v;
            v=old;
        }
        size_t used=0;
        for(auto &slot:slots){
            if(used+slot.length>budget)slot=nil;
            else used+=slot.length;
        }
    }
};
constexpr size_t MiB=1024*1024;
static size_t linearCapacity(size_t bytes){
    constexpr size_t grain=64*MiB;
    const auto rounded=(bytes+grain-1)/grain*grain;
    return rounded<=bytes+bytes/3 && rounded<=420000000 ? rounded:bytes;
}
struct Engine {
    std::shared_ptr<PlanePool> pool=std::make_shared<PlanePool>();
    std::shared_ptr<PlanePool> displayPool=std::make_shared<PlanePool>();
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    id<MTLCommandQueue> queue = [device newCommandQueue];
    id<MTLComputePipelineState> pipelines[10];
    NSString *status = @"没有可用的 Metal 设备";
    bool ready=false;
    std::mutex lock;
    // Green reconstruction and display share a transient 4-byte plane.
    // This scratch never escapes to the UI or the per-photo cache.
    id<MTLBuffer> scratch=nil, guide=nil, sensorUpload=nil, encoding=nil;
    struct CachedCurve {
        id<MTLBuffer> buffer=nil;
        float gain=-1;
        double ev=0;
        bool extended=false;
    } displayCurve;
    std::vector<float> lutScratch;
    uint64_t frame=0;
    void recycleLater(){
        uint64_t ticket=++frame;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW,3*NSEC_PER_SEC),
            dispatch_get_global_queue(QOS_CLASS_UTILITY,0),^{
                std::lock_guard<std::mutex> guard(lock);
                if(ticket==frame){scratch=nil;guide=nil;sensorUpload=nil;pool->clear();displayPool->clear();decodeBuffers::clear();}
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
        if(!p.engine3 || (p.ns<320 && !p.crop[3]) || !(p.crop[3] || p.nh || (p.sharp&255)))return linear; // unused binding
        const uint w=(p.w+7)/8,h=(p.h+7)/8;
        const size_t bytes=size_t(w)*h*8;
        if(guide.length<bytes || guide.length>3*bytes)
            guide=[device newBufferWithLength:bytes options:MTLResourceStorageModePrivate];
        if(!guide)return nil;
        auto enc=[cmd computeCommandEncoder];
        if(!enc)return nil;
        [enc setComputePipelineState:pipelines[7]];
        [enc setBytes:&p length:sizeof(p) atIndex:0];
        [enc setBuffer:linear offset:0 atIndex:1];
        [enc setBuffer:guide offset:0 atIndex:2];
        [enc dispatchThreads:MTLSizeMake(w*8,h,1) threadsPerThreadgroup:rowGroup(7)];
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
        id<MTLFunction> quad=[lib newFunctionWithName:@"finishQuads"];
        if(quad){
            auto candidate=[device newComputePipelineStateWithFunction:quad error:&error];
            if(candidate.maxTotalThreadsPerThreadgroup>=256)pipelines[8]=candidate;
        }
        auto import=[lib newFunctionWithName:@"importLinear"];
        if(!import || !(pipelines[9]=[device newComputePipelineStateWithFunction:import error:&error]))return;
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
    std::shared_ptr<PlanePool> pool;
    ~ExposureSource(){if(pool)pool->give(linear);}
};

static bool render(NativePlane *raw,const DecodeOptions &opt,ImageData &out,
                   const LinearRaw *rgb=nullptr,int iso=0) try {
    const float *table=nullptr;uint hues=0,sats=0;
    const auto prior=out.exposureSource;
    Params p{};
    if(prior){
        p=prior->params;
    }else if(rgb){
        if(!rgb->pixels||rgb->width<32||rgb->height<32)return false;
        p.w=rgb->width;p.h=rgb->height;p.white=65535;p.fixedWhite=1;
        p.wb[0]=p.wb[1]=p.wb[2]=p.wb[3]=1.f;
        configure(opt,p,std::max(100,iso),false);
    }
    else if(!raw || !prepare(*raw,opt,p)) return false;
    Engine& e=engine();
    if(!e.ready)return false;
    std::lock_guard<std::mutex> guard(e.lock);
    if(opt.cancelled())return false;
    auto dev=e.device;
    const size_t count=size_t(p.w)*p.h;
    const size_t budget=dev.recommendedMaxWorkingSetSize;
    const bool roomy=budget>=12*1024*MiB && dev.currentAllocatedSize<budget/2;
    const size_t linearLimit=std::min<size_t>(budget/24,640*MiB);
    const size_t capacity=roomy?linearCapacity(count*8):count*8;
    const size_t displayLimit=roomy?std::min<size_t>(budget/48,640*MiB):0;
    if(!displayLimit)e.displayPool->clear();
    auto start=std::chrono::steady_clock::now();
    auto allocate=[&](size_t len){return [dev newBufferWithLength:len options:MTLResourceStorageModeShared];};
    auto display=[&](size_t bytes){
        // Different bodies often alternate between slightly different active
        // areas. Reuse their storage without exposing padding to a CGImage.
        // Only round on machines with spare memory, and cap waste at 1/6.
        size_t capacity=bytes;
        if(displayLimit && bytes<=displayLimit){
            const size_t step=bytes<64*MiB ? 8*MiB : 32*MiB;
            const size_t rounded=((bytes+step-1)/step)*step;
            if(rounded<=bytes+bytes/6 && rounded<=displayLimit)capacity=rounded;
            id<MTLBuffer> held=e.displayPool->take(capacity,displayLimit);
            if(held)return held;
        }
        return allocate(capacity);
    };
    auto upload=[&](const void *ptr,size_t len){return [dev newBufferWithBytes:ptr length:len options:MTLResourceStorageModeShared];};
    // The upload buffer is owned by the serialized engine until both
    // command buffers complete. Display buffers use separate ownership.
    id<MTLBuffer> bins=allocate(4100), sensor=nil, linear=nil;
    // Keep any display profile bindings on the same photo through EV re-renders.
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
        const size_t bytes=rgb?count*8:size_t(raw->rawWidth)*raw->rawHeight*2;
        if(!rgb){p.crop[0]=raw->rawWidth;p.crop[1]=raw->left;p.crop[2]=raw->top;}
        if(!bytes||bytes>dev.maxBufferLength||count*8>dev.maxBufferLength||
           count*20>dev.recommendedMaxWorkingSetSize/2)return false;
        // The input always belongs to the caller. The first command waits
        // for completion before the owner can recycle the underlying plane.
        void *pixels=rgb?(void*)rgb->pixels.get():(void*)raw->pixels.get();
        const size_t page=size_t(getpagesize());
        const size_t rounded=((bytes+page-1)/page)*page;
        if(dev.hasUnifiedMemory &&
           uintptr_t(pixels)%page==0 && rounded<=dev.maxBufferLength &&
           malloc_size(pixels)>=rounded){
            sensor=[dev newBufferWithBytesNoCopy:pixels length:rounded
                options:MTLResourceStorageModeShared deallocator:nil];
        }
        if(!sensor){
            if(e.sensorUpload.length<bytes || e.sensorUpload.length>3*bytes)
                e.sensorUpload=allocate(bytes);
            sensor=e.sensorUpload;
            if(!sensor)return false;
            memcpy(sensor.contents,pixels,bytes);
        }
        if(opt.cancelled())return false;
        // Bound the combined retained capacity across different resolutions.
        if(p.engine3 && capacity<=420000000 && capacity<=linearLimit &&
           dev.currentAllocatedSize<dev.recommendedMaxWorkingSetSize/2)
            linear=e.pool->take(capacity,linearLimit);
        else e.pool->clear();
        if(!linear)linear=[dev newBufferWithLength:capacity options:MTLResourceStorageModePrivate];
    }
    const bool keep=p.tone && count*12<=dev.recommendedMaxWorkingSetSize/5 && count*12<=800000000;
    const bool filtered=prior && prior->filtered;
    // Keep this predicate in sync with protectShadows() in Develop.metal.
    const bool protect=p.engine3 && p.nh && p.ns>=1600;
    // Cached renders must pass through the same code-value filter and
    // histogram kernel as direct renders, including the odd-size fringe.
    const bool post=protect || (p.engine3 && p.crop[3]);
    const int finish=p.engine3 && !protect && e.pipelines[8] ? 8:4;
    if(!filtered || post){
        if(e.scratch.length<count*4 || e.scratch.length>count*12)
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
        if(index==9 || index==0 || index==2 || index==4 || index==6 || index==8){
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
        if(index==4 || index==6 || index==8){
            const uint makeFit=fit!=nil;
            NSUInteger slot=index==6?8:4;
            [enc setBuffer:(fit ?: bins) offset:(fit ? 0:4096) atIndex:slot];
            [enc setBytes:&makeFit length:sizeof(makeFit) atIndex:slot+1];
        }
        auto group=(index==4 || index==6 || index==8) ? MTLSizeMake(16,16,1):e.rowGroup(index);
        if(index==8)[enc dispatchThreadgroups:MTLSizeMake((w+31)/32,(h+31)/32,1) threadsPerThreadgroup:group];
        else if(index==4 || index==6)[enc dispatchThreadgroups:MTLSizeMake((w+15)/16,(h+15)/16,1) threadsPerThreadgroup:group];
        else [enc dispatchThreads:MTLSizeMake(index==3?w:p.w,index==3?h:p.h,1) threadsPerThreadgroup:group];
        [enc endEncoding];
    };
    auto complete=[&](){[cmd commit];[cmd waitUntilCompleted];return cmd.status==MTLCommandBufferStatusCompleted;};
    if(!prior){
        cmd=[e.queue commandBuffer];
        if(rgb)run(9,sensor,linear);
        else{
            if(!p.fixedWhite)run(0,sensor,nil);
            run(1,sensor,e.scratch);
            run(2,e.scratch,linear);
        }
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
                result=display(count*4);
                if(makeFitImage)fit=display(fitBytes);
            }
        } @finally {
            [cmd waitUntilCompleted];
        }
        if(cmd.status!=MTLCommandBufferStatusCompleted || opt.cancelled())return false;
        sensor=nil;
    }else{
        result=display(count*4);
        if(makeFitImage)fit=display(fitBytes);
    }
    auto mid=std::chrono::steady_clock::now();
    auto hist=static_cast<unsigned*>(bins.contents);
    float gain=prior ? prior->gain : 1;
    int p50=prior ? prior->p50 : -1;
    id<MTLBuffer> curve=bins;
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
        auto &cached=e.displayCurve;
        if(!cached.buffer || cached.gain!=gain || cached.ev!=opt.exposureEV || cached.extended!=bool(p.engine3)){
            auto &y=e.lutScratch;
            BuildAlderYLut(gain,y,opt.exposureEV,p.engine3);
            const size_t bytes=sizeof(float)*y.size();
            if(cached.buffer.length<bytes)cached.buffer=allocate(bytes);
            if(!cached.buffer)return false;
            memcpy(cached.buffer.contents,y.data(),bytes);
            cached.extended=p.engine3;
            cached.ev=opt.exposureEV;
            cached.gain=gain;
        }
        curve=cached.buffer;
        if(!e.encoding){
            const auto &lut=DisplayOetf();
            e.encoding=upload(lut.data(),2*lut.size());
        }
    }
    id<MTLBuffer> encode=e.encoding;
    if(!result||!curve||!encode||opt.cancelled())return false;
    cmd=[e.queue commandBuffer];
    if(filtered){
        run(6,linear,post?e.scratch:result,curve,encode);
        if(post)run(finish,e.scratch,result);
    }
    else{
        if(prior)guide=e.encodeGuide(cmd,p,linear);
        if(!guide)return false;
        run(3,linear,e.scratch,curve,encode);
        run(finish,e.scratch,result);
    }
    if(!complete()||opt.cancelled())return false;
    for(int i=0;i<4;i++){
        size_t n=0;for(int k=0;k<256;k++)n+=hist[i*256+k];
        if(n!=count)return false;
    }
    // An aliasing shared_ptr points at mapped BGRA bytes, but owns a strong
    // Metal buffer reference. Never recycle a result still used by the UI.
    struct Storage {
        id<MTLBuffer> buffer;
        std::shared_ptr<PlanePool> pool;
        Storage(id<MTLBuffer> b,std::shared_ptr<PlanePool> p):buffer(b),pool(std::move(p)){}
        ~Storage(){ if(pool)pool->give(buffer); }
    };
    auto owner=displayLimit?e.displayPool:nullptr;
    out.sharedPixels=std::shared_ptr<void>(std::make_shared<Storage>(result,owner),result.contents);
    // On EV re-render even an allocation failure must drop the old fit image.
    out.fitPixels.reset();
    out.previewW=out.previewH=0;
    if(fit){
        out.fitPixels=std::shared_ptr<void>(std::make_shared<Storage>(fit,owner),fit.contents);
        out.previewW=fw;out.previewH=fh;
    }
    memcpy(out.histR,hist,1024);memcpy(out.histG,hist+256,1024);
    memcpy(out.histB,hist+512,1024);memcpy(out.histL,hist+768,1024);
    out.w=w;out.h=h;out.metal=true;out.engine3=p.engine3;
    if(!prior)out.sonyNoise=p.engine3 && raw && fieldProfile(*raw);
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
        out.sceneBytes=linear.length+(result.length-count*4)
            +(fit?fit.length-fitBytes:0);
        source->params=p;source->linear=linear;source->gain=gain;source->p50=p50;
        out.exposureSource=std::move(source);
    }
    out.processMs=std::chrono::duration<double,std::milli>(mid-start).count();
    out.convertMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-mid).count();
    return true;
}catch(...){return false;}

bool MetalDevelop(NativePlane &raw,const DecodeOptions &opt,ImageData &out){
    return render(&raw,opt,out);
}
bool MetalDevelopLinear(const LinearRaw&rgb,int iso,const DecodeOptions&opt,ImageData&out){
    return render(nullptr,opt,out,&rgb,iso);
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
    const size_t bytes=data.sceneBytes;
    std::unique_lock<std::mutex> guard(e.lock,std::try_to_lock);
    if(!guard)return false;
    if(source->filtered)return true;
    auto dev=e.device;
    const size_t budget=dev.recommendedMaxWorkingSetSize;
    if(bytes>budget/10 || dev.currentAllocatedSize>budget/2)return false;
    // A prefetch hit can warm the scene after the render timer expired.
    e.recycleLater();
    id<MTLBuffer> filtered=source->pool && bytes<=420000000 && bytes<=budget/24 ?
        source->pool->take(bytes,std::min<size_t>(budget/24,640*MiB)):nil;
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
