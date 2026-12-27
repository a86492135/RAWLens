// RawLens macOS, GPL-3.0-only.
#import "Bridge.h"
#import <CoreImage/CoreImage.h>
#include "raw_engine.h"
#include "NativePlane.h"
#include "CanonPlane.h"
#include "PlainSensor.h"
#import <ImageIO/ImageIO.h>
#include <fcntl.h>
#include <unistd.h>
#include "AFFrame.h"
#include "EngineVersions.h"

NSString * const RLAlderName = @RL_ALDER_LABEL;
NSString * const RLBanyanName = @RL_BANYAN_LABEL;
NSString * const RLAlderMetalLabel = @"Metal · " RL_ALDER_LABEL;

// Decode sensor data, never the camera JPEG. Render directly into the
// 16-bit buffer used by the same Alder pipeline as native Bayer frames.
bool AppleRawLinear(const std::wstring &path,const DecodeOptions &opt,LinearRaw &out) {
    @autoreleasepool {
        @try {
            static CIContext *context;
            static dispatch_once_t once;
            dispatch_once(&once, ^{
                context=[CIContext contextWithOptions:@{kCIContextCacheIntermediates:@NO}];
            });
            auto url=[NSURL fileURLWithPath:@(NarrowUtf8(path).c_str())];
            CIRAWFilter *filter=[CIRAWFilter filterWithImageURL:url];
            if(!filter || opt.cancelled()) return false;
            filter.draftModeEnabled=NO;
            filter.scaleFactor=1;
            filter.boostAmount=0;
            // Retain the camera's baseline. Leave one stop of highlight
            // headroom before Alder metering and the user's exposure offset.
            filter.exposure=-1;
            if(filter.isSharpnessSupported) filter.sharpnessAmount=0;
            if(!opt.chroma && filter.isColorNoiseReductionSupported) filter.colorNoiseReductionAmount=0;
            if(!opt.luma && filter.isLuminanceNoiseReductionSupported) filter.luminanceNoiseReductionAmount=0;
            CIImage *image=filter.outputImage;
            if(!image || opt.cancelled()) return false;
            CGRect rect=image.extent;
            auto w=rect.size.width,h=rect.size.height;
            if(!std::isfinite(w) || !std::isfinite(h) || w<32 || h<32 || w>20000 || h>20000 ||
               w*h>120000000 || w!=floor(w) || h!=floor(h)) return false;
            out.width=int(w); out.height=int(h);
            const size_t count=size_t(w)*size_t(h);
            out.pixels.reset(new LinearPixel[count]());
            auto dest=[[CIRenderDestination alloc] initWithBitmapData:out.pixels.get()
                width:out.width height:out.height bytesPerRow:out.width*sizeof(LinearPixel) format:kCIFormatRGBA16];
            auto space=CGColorSpaceCreateWithName(kCGColorSpaceLinearITUR_2020);
            if(!space) return false;
            dest.colorSpace=space;
            CGColorSpaceRelease(space);
            dest.flipped=YES;
            NSError *error=nil;
            auto task=[context startTaskToRender:image fromRect:rect toDestination:dest atPoint:CGPointZero error:&error];
            if(!task || ![task waitUntilCompletedAndReturnError:&error] || error || opt.cancelled()) return false;
            // A missing platform codec can yield a transparent placeholder.
            return out.pixels[count/2][3]!=0;
        } @catch(NSException *exception) { return false; }
    }
}

static NSArray<NSValue *> *Regions(const af::Regions &focus) {
    auto areas=[NSMutableArray array];
    for(const auto &r:focus)
        [areas addObject:[NSValue valueWithRect:CGRectMake(r.x-r.w/2,r.y-r.h/2,r.w,r.h)]];
    return areas;
}

@implementation RLFrame {

    CGImageRef _image, _fitImage;
    std::shared_ptr<ImageData> _payload;
}
-(std::shared_ptr<ImageData>)payload {return _payload;}
-(BOOL)canPrepareExposure {return _payload && _payload->engine3;}
-(BOOL)prepareExposure {
    return _payload && _payload->engine3 && !NSThread.isMainThread && MetalPrepareExposure(*_payload);
}
-(NSUInteger)linearCost {return _payload ? _payload->sceneBytes : 0;}
-(double)adjustmentMs {return _payload ? _payload->adjustmentMs : 0;}
-(CGImageRef)image{return _image;}
-(CGImageRef)fitImage{return _fitImage;}
-(void)dealloc{if(_image)CGImageRelease(_image);if(_fitImage)CGImageRelease(_fitImage);}
-(void)load:(std::shared_ptr<ImageData>)data {
    auto &d=*data;
    if(d.w<=0||d.h<=0||(!d.sharedPixels && d.bgra.size()!=size_t(d.w)*d.h*4)){self.error=@"图像尺寸异常";return;}
    // A layer transition needs only final pixels, not the linear exposure
    // buffer or any metadata once the owning photo has been evicted.
    auto keeper=new std::shared_ptr<void>(d.sharedPixels ? d.sharedPixels : std::shared_ptr<void>(data));
    auto provider=CGDataProviderCreateWithData(keeper,d.pixels(),size_t(d.w)*d.h*4,[](void* value,const void*,size_t){
        delete static_cast<std::shared_ptr<void>*>(value);
    });
    auto space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    _image=CGImageCreate(d.w,d.h,8,32,d.w*4,space,kCGBitmapByteOrder32Little|kCGImageAlphaNoneSkipFirst,provider,nullptr,true,kCGRenderingIntentDefault);
    if(d.fitPixels && d.previewW>0 && d.previewH>0) {
        auto storage=new std::shared_ptr<void>(d.fitPixels);
        auto fit=CGDataProviderCreateWithData(storage,d.fitPixels.get(),size_t(d.previewW)*d.previewH*4,
            [](void *p,const void*,size_t){delete static_cast<std::shared_ptr<void>*>(p);});
        if(fit) {
            _fitImage=CGImageCreate(d.previewW,d.previewH,8,32,d.previewW*4,space,
                kCGBitmapByteOrder32Little|kCGImageAlphaNoneSkipFirst,fit,nullptr,true,kCGRenderingIntentDefault);
            CGDataProviderRelease(fit);
        }else delete storage;
    }
    CGColorSpaceRelease(space);CGDataProviderRelease(provider);
    self.focusAreas=Regions(d.exif.focus);
    if(!_image){self.error=@"图像创建失败";return;}
    if(d.exposureSource) _payload=data;
    self.ms=d.totalMs; self.gain=d.sceneGain;
    self.systemRaw=d.systemRaw;
    self.engine=d.systemRaw?@"macOS RAW · " RL_ALDER_LABEL:RLAlderMetalLabel;
    auto rows=[NSMutableArray array];
    for(auto &kv:d.exif.rows){
        auto key=@(NarrowUtf8(kv.first).c_str());
        if([key isEqual:@"文件夹"]||[key isEqual:@"输出尺寸"]||[key isEqual:@"文件"])continue;
        [rows addObject:@[key,@(NarrowUtf8(kv.second).c_str())]];
    }
    [rows addObject:@[@"解码器",[NSString stringWithUTF8String:banyan::name(d.decoder)]]];
    if(d.engine3) [rows addObject:@[@"噪声模型",d.sonyNoise?@"α1 II · 实拍估计":@"通用 ISO"]];
    [rows addObject:@[@"配置文件",d.systemRaw?@"macOS RAW":@"相机矩阵"]];
    [rows addObject:@[@"打开",[NSString stringWithFormat:@"%.0f ms",d.openMs]]];
    if(!d.systemRaw) [rows addObject:@[@"解包",[NSString stringWithFormat:@"%.0f ms",d.unpackMs]]];
    [rows addObject:@[@"显影",[NSString stringWithFormat:@"%.0f ms",d.processMs]]];
    [rows addObject:@[@"转换",[NSString stringWithFormat:@"%.0f ms",d.convertMs]]];
    // Include setup, queue waits, EXIF and other work outside timed passes.
    double overhead=d.totalMs-d.openMs-d.unpackMs-d.processMs-d.convertMs;
    if(overhead>=0.5)[rows addObject:@[@"准备与其他",[NSString stringWithFormat:@"%.0f ms",overhead]]];
    self.rows=rows;
    NSMutableData *bins=[NSMutableData data];
    for(auto c:{d.histR,d.histG,d.histB,d.histL})[bins appendBytes:c length:1024];
    self.bins=bins;
}
@end

@implementation RLRequest {
    std::atomic<int> _cancelled;
}
-(instancetype)init {
    if((self=[super init]))_cancelled.store(0);
    return self;
}
-(void)cancel {_cancelled.store(1);}
-(BOOL)isCancelled {return _cancelled.load()!=0;}
-(RLFrame *)adjust:(RLFrame *)previous exposure:(double)ev {
    auto data=[previous payload];
    return data ? [self adjust:previous exposure:ev tone:data->tone] : nil;
}
-(RLFrame *)adjust:(RLFrame *)previous exposure:(double)ev tone:(int)tone {
    if(tone!=2)return nil;
    try {
        auto data=[previous payload];
        if (!data || !data->exposureSource || !std::isfinite(ev) || std::abs(ev)>1 || self.isCancelled) return nil;
        auto next=std::make_shared<ImageData>(*data);
        DecodeOptions opt;opt.cancel=&_cancelled;opt.exposureEV=ev;opt.tone=tone;next->tone=tone;
        if (!MetalReExpose(*next,opt) || self.isCancelled) return nil;
        RLFrame *f=[RLFrame new]; f.error=@"";
        [f load:next];
        return f.image ? f : nil;
    } catch(...) {return nil;}
}
-(RLFrame *)decode:(NSString *)path settings:(RLSettings)c {
    RLFrame *f=[RLFrame new];f.rows=@[];f.focusAreas=@[];f.error=@"";f.engine=@"";f.bins=[NSData data];
    try{
        DecodeOptions o;o.cancel=&_cancelled;o.metal=c.metal;o.engine3=c.engine3;o.demosaic=c.demosaic;o.sharpen=c.sharpen;o.sharpenAmount=c.sharpen?std::clamp(c.sharpenAmount,0,120):0;o.colorMode=c.embedded;
        if (auto cb=self.onUnpacked) o.unpacked=[cb](){cb();};
        o.dcp=c.dcp;o.xtrans=c.xtrans;o.noiseReduction=c.noise;o.quality=c.quality;o.tone=2;o.lockedGain=c.locked;o.chroma=!c.disableChroma;
        o.exposureEV=c.exposureEV;o.luma=c.luma;o.preferSystem=c.preferSystem;
        std::shared_ptr<ImageData> data;
        std::wstring err;
        if(DecodeFullRaw(WidenUtf8(path.fileSystemRepresentation),o,&_cancelled,0,data,err)){
            data->tone=2;
            [f load:data];
        }else f.error=err.empty()?@"无法显影此 RAW":@(NarrowUtf8(err).c_str());
    }catch(...){f.error=@"解码失败，请检查文件是否完整或可用内存是否充足";}
    return f;
}
@end
RLFrame *RLDecode(NSString *path,RLSettings c){
    return [[RLRequest new] decode:path settings:c];
}
@implementation RLMetadata
@end
RLMetadata *RLReadMetadata(NSString *path){
    try{
        NativeTags tags;bool isCanon=[path.pathExtension.lowercaseString isEqual:@"cr3"];
        bool found=isCanon?canonTags(path.fileSystemRepresentation,tags):nativeTags(path.fileSystemRepresentation,tags);
        if(!found)return nil;
        auto result=[RLMetadata new];
        result.focusAreas=Regions(af::read(tags,isCanon));
        if(!tags.xmp.empty())result.packet=[NSData dataWithBytes:tags.xmp.data() length:tags.xmp.size()];
        return result;
    }catch(...){return nil;}
}
NSData *RLPreview(NSString *path,int *flip,int edge){
    try{
        auto file=path.fileSystemRepresentation;
        uint64_t at=0;size_t n=0;int orient=0;
        if([path.pathExtension.lowercaseString isEqual:@"cr3"]){
            NativeTags tags;
            if(!canonTags(file,tags,&at,&n,edge))return nil;
            orient=tags.flip;
        }else if(!nativePreview(file,at,n,orient,edge))return nil;
        if(n<4||n>48*1024*1024||at>INT64_MAX-n)return nil;
        auto data=[NSMutableData dataWithLength:n];
        int fd=open(file,O_RDONLY|O_CLOEXEC);if(fd<0)return nil;
        auto p=(uint8_t*)data.mutableBytes;
        auto got=pread(fd,p,n,at);close(fd);
        if(got!=ssize_t(n)||p[0]!=0xff||p[1]!=0xd8)return nil;
        if(flip)*flip=orient;
        return data;
    }catch(...){return nil;}
}
CGImageRef RLReduced(NSString *path) {
    if([path.pathExtension.lowercaseString isEqual:@"dng"])try{
        NativePlane plane;
        if(plainDNGPreview(path.fileSystemRepresentation,plane) && MetalAvailable()){
            auto data=std::make_shared<ImageData>();
            DecodeOptions opt;opt.tone=2;opt.sharpen=false;
            if(MetalDevelop(plane,opt,*data)){
                RLFrame *frame=[RLFrame new];
                [frame load:data];
                if(frame.image)return CGImageRetain(frame.image);
            }
        }
    }catch(...){return nullptr;}
    @try{
        auto url=[NSURL fileURLWithPath:path];
        auto source=CGImageSourceCreateWithURL((__bridge CFURLRef)url,nullptr);
        if(!source)return nullptr;
        // The Swift caller only requests a reduced RAW. Do not let a
        // renamed ordinary JPEG or PNG bypass the embedded-preview check.
        NSString *type=(__bridge NSString *)CGImageSourceGetType(source);
        if(!type || [type isEqual:@"public.jpeg"] || [type isEqual:@"public.png"] ||
           [type isEqual:@"public.heic"] || [type isEqual:@"com.compuserve.gif"]){
            CFRelease(source);
            return nullptr;
        }
        NSDictionary *settings=@{(id)kCGImageSourceCreateThumbnailWithTransform:@YES,
            (id)kCGImageSourceCreateThumbnailFromImageIfAbsent:@YES,
            (id)kCGImageSourceThumbnailMaxPixelSize:@464};
        auto result=CGImageSourceCreateThumbnailAtIndex(source,0,(__bridge CFDictionaryRef)settings);
        CFRelease(source);
        return result;
    }@catch(NSException*){return nullptr;}
}
static NSDictionary* properties(NSString* path){
    NSURL*url=[NSURL fileURLWithPath:path];
    auto src=CGImageSourceCreateWithURL((__bridge CFURLRef)url,(__bridge CFDictionaryRef)@{(id)kCGImageSourceShouldCache:@NO});
    if(!src)return @{};
    id p=CFBridgingRelease(CGImageSourceCopyPropertiesAtIndex(src,0,nullptr));
    CFRelease(src);
    return [p isKindOfClass:NSDictionary.class]?p:@{};
}
static int readExif(NSString*path,ExifInfo&ex,const NativePlane*plane){
    NSDictionary *dict=plane && plane->codec!="DNG" ? @{} : properties(path);
    NSDictionary *e=dict[(id)kCGImagePropertyExifDictionary],*t=dict[(id)kCGImagePropertyTIFFDictionary];
    auto line=[&](const wchar_t*k,id v){
        if(v&&[v description].length)ex.rows.emplace_back(k,WidenUtf8([v description].UTF8String));
    };
    line(L"相机",plane?@(plane->model.c_str()):t[@"Model"]);
    line(L"镜头",e[@"LensModel"]);line(L"拍摄时间",e[@"DateTimeOriginal"]);
    if(plane){
        if(plane->codec!="DNG"){
            line(L"镜头",@(plane->lens.c_str()));line(L"拍摄时间",@(plane->date.c_str()));
            if(plane->focal>0)ex.rows.emplace_back(L"焦距",FormatFocal(plane->focal));
            if(plane->aperture>0)ex.rows.emplace_back(L"光圈",FormatAperture(plane->aperture));
            if(plane->shutter>0)ex.rows.emplace_back(L"快门",FormatShutter(plane->shutter));
            if(plane->focal35)ex.rows.emplace_back(L"35mm 等效",FormatFocal(plane->focal35));
            line(L"软件",@(plane->software.c_str()));line(L"作者",@(plane->artist.c_str()));
        }
        ex.rawWidth=plane->rawWidth;ex.rawHeight=plane->rawHeight;
        ex.focus=af::read(plane->tags,plane->codec=="CR3");
        line(L"传感器尺寸",[NSString stringWithFormat:@"%u × %u",plane->rawWidth,plane->rawHeight]);
        line(L"位深",[NSString stringWithFormat:@"%u bit",plane->bits ? plane->bits : (plane->codec=="DNG" ? 16u : 14u)]);
        line(L"压缩",!plane->encoding.empty() ? @(plane->encoding.c_str()) : plane->codec=="NEF HE"?@"高效率（模式未标注）":plane->codec=="DNG"?@"未压缩":@"无损压缩");
    }
    auto value=[&](NSString*k){id n=e[k];return [n isKindOfClass:NSNumber.class]?[n doubleValue]:0.;};
    if(auto v=value(@"FocalLength"))ex.rows.emplace_back(L"焦距",FormatFocal(v));
    if(auto v=value(@"FNumber"))ex.rows.emplace_back(L"光圈",FormatAperture(v));
    if(auto v=value(@"ExposureTime"))ex.rows.emplace_back(L"快门",FormatShutter(v));
    if(auto v=value(@"FocalLenIn35mmFilm"))ex.rows.emplace_back(L"35mm 等效",FormatFocal(v));
    id iso=e[@"ISOSpeedRatings"];
    if([iso isKindOfClass:NSArray.class])iso=[iso firstObject];
    int speed=plane && plane->iso?int(plane->iso):[iso isKindOfClass:NSNumber.class]?[iso intValue]:0;
    if(speed>0)line(L"ISO",@(speed));
    line(L"软件",t[@"Software"]);line(L"作者",t[@"Artist"]);
    return speed;
}

bool DecodeFullRaw(const std::wstring &path,const DecodeOptions&opt,const std::atomic<int>*,int,
                   std::shared_ptr<ImageData>&out,std::wstring&err,bool){
    using Clock=std::chrono::steady_clock;
    auto start=Clock::now();
    if(opt.cancelled())return false;
    auto narrow=NarrowUtf8(path);auto file=narrow.c_str();auto name=@(file);

    bool canon=[name.pathExtension.lowercaseString isEqual:@"cr3"];
    auto data=std::make_shared<ImageData>();
    auto &d=*data;
    if(!MetalAvailable()){err=L"需要可用的 Metal 设备";return false;}
    bool handedOff=false;
    auto notify=[&](){if(!handedOff&&opt.unpacked)opt.unpacked();handedOff=true;};
    auto apple=[&](){
        LinearRaw rgb;
        if(!AppleRawLinear(path,opt,rgb))return false;
        auto iso=readExif(name,d.exif,nullptr);
        // Only inspect CMP1 for a system decode. A native lossless CR3
        // should never pay for a second file open or directory walk.
        if(canon && canonIsCRaw(file)){
            d.decoder=banyan::Decoder::canonCompressed;
            d.exif.rows.emplace_back(L"压缩",L"C-RAW");
            NativeTags tags;
            if(canonTags(file,tags))d.exif.focus=af::read(tags,true);
        }else d.decoder=banyan::Decoder::system;
        d.openMs=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        notify();
        d.systemRaw=true;
        return MetalDevelopLinear(rgb,iso,opt,d);
    };
    bool ok=opt.preferSystem && apple();
    if(!ok&&!opt.cancelled()){
        if(opt.preferSystem)d=ImageData{};
        NativePlane plane;
        bool native=canon?canonPlane(file,plane,opt.cancel):readNativePlane(file,plane,opt.cancel);
        if(!native && [name.pathExtension.lowercaseString isEqual:@"dng"])
            native=plainDNG(file,plane,opt.cancel);
        if(!native && [name.pathExtension.lowercaseString isEqual:@"arq"]){
            LinearRaw rgb;
            if(plainARQ(file,rgb,opt.cancel)){
                d.decoder=banyan::Decoder::arq;
                notify();
                ok=MetalDevelopLinear(rgb,readExif(name,d.exif,nullptr),opt,d);
            }
        }
        if(native && !opt.cancelled()){
            notify();
            d.systemRaw=false;
            d.decoder=canon?banyan::Decoder::canonCRX:plane.codec=="ARW"?banyan::Decoder::sonyLossless:
                plane.codec=="NEF HE"?(plane.encoding=="HE*"?banyan::Decoder::nikonHEStar:
                    plane.encoding=="HE"?banyan::Decoder::nikonHE:banyan::Decoder::nikonHighEfficiency):
                plane.codec=="DNG"?banyan::Decoder::dng:banyan::Decoder::nikonLossless;
            d.openMs=plane.openMs;d.unpackMs=plane.unpackMs;
            readExif(name,d.exif,&plane);
            ok=MetalDevelop(plane,opt,d);
        }
    }
    if(!ok&&!opt.cancelled()&&!opt.preferSystem){
        d=ImageData{};
        ok=apple();
    }
    if(!ok||opt.cancelled()){err=L"此文件暂不支持全尺寸显影，或原片不完整";return false;}
    d.totalMs=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    out=std::move(data);return true;
}
