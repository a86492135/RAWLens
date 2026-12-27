// RawLens for macOS • GPL-3.0-only
#import "../Bridge.h"
#include "../EngineVersions.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdint>

// Each fixture has an independently generated .bin containing a 20-byte
// header (dimensions, sample depth, compression, CFA) and a 16-bit mosaic.
// All use orientation 6, the same black levels, D65 profile and white balance.
static NSString *field(RLFrame *f,NSString *name) {
    for(NSArray<NSString*>* row in f.rows)if([row.firstObject isEqual:name])return row.lastObject;
    return @"<missing>";
}
static NSData *pixels(CGImageRef image,size_t w,size_t h) {
    if(!image || CGImageGetWidth(image)!=w || CGImageGetHeight(image)!=h ||
       CGImageGetBitsPerComponent(image)!=8 || CGImageGetBitsPerPixel(image)!=32 ||
       CGImageGetBytesPerRow(image)!=4*w)return nil;
    auto provider=CGImageGetDataProvider(image);
    if(!provider)return nil;
    NSData *data=(__bridge_transfer NSData*)CGDataProviderCopyData(provider);
    return data.length==4*w*h?data:nil;
}

struct Counts {
    unsigned passed=0,failed=0,equal=0,crossCompression=0,fit=0,fitEqual=0;
    size_t pixelCount=0,comparisonPixels=0;
};

static bool checkOne(NSString *path,NSMutableDictionary<NSData*,NSArray*> *seen,Counts& counts) {
    NSString *name=path.lastPathComponent;
    auto fail=[&](NSString *reason){
        fprintf(stderr,"FAIL\t%s\t%s\n",name.UTF8String,reason.UTF8String);
        return false;
    };
    NSString *refPath=[path.stringByDeletingPathExtension stringByAppendingPathExtension:@"bin"];
    NSMutableData *ref=[NSMutableData dataWithContentsOfFile:refPath];
    if(ref.length<20)return fail(@"missing .bin reference");
    uint32_t header[4]={};
    std::memcpy(header,ref.bytes,sizeof(header));
    const size_t w=header[1],h=header[0]; // rotated in Metal
    const uint32_t depth=header[2],code=header[3];
    const size_t n=w*h;
    if(w<32||h<32||w>16384||h>16384||ref.length!=20+2*n)return fail(@"invalid .bin size");
    NSString *expectedDepth=[NSString stringWithFormat:@"%u bit",depth];
    NSString *expectedEncoding=code==1?(depth==16?@"未压缩":@"位打包"):code==7?@"无损 JPEG":
                               (code==8||code==32946)?@"无损 Deflate":nil;
    if(!expectedEncoding)return fail(@"unexpected compression tag");
    RLSettings settings={true,true,true,false,false,false,false,11,2,0,false,0.,true,false,true,65};
    RLFrame *f=RLDecode(path,settings);
    if(!f.image||f.error.length||f.systemRaw)
        return fail([NSString stringWithFormat:@"native decode failed, system=%d, engine=%@, error=%@",
                     f.systemRaw,f.engine,f.error]);
    NSString *decoder=field(f,@"解码器");
    NSString *reportedDepth=field(f,@"位深"),*encoding=field(f,@"压缩");
    if(![f.engine isEqual:RLAlderMetalLabel] || ![f.engine isEqual:@"Metal · " RL_ALDER_LABEL] ||
       ![decoder isEqual:@RL_BANYAN_LABEL " / DNG"] ||
       ![reportedDepth isEqual:expectedDepth] || ![encoding isEqual:expectedEncoding])
        return fail([NSString stringWithFormat:@"metadata: %@ / %@ / %@ / %@; wanted %@, %@",
                     f.engine,decoder,reportedDepth,encoding,expectedDepth,expectedEncoding]);
    if(!std::isfinite(f.gain)||f.gain<=0)return fail(@"invalid scene gain");
    NSData *full=pixels(f.image,w,h);
    if(!full)return fail(@"wrong image layout or orientation");
    const bool needsFit=std::max(w,h)>=5000;
    NSData *fit=f.fitImage?pixels(f.fitImage,(w+1)/2,(h+1)/2):nil;
    if((needsFit||f.fitImage)&&!fit)return fail(@"missing or invalid fit image");
    if(!fit)fit=[NSData data];
    if(f.bins.length!=4096)return fail(@"histogram size");
    // Recompute all four histograms from the final BGRA8 buffer, including
    // integer luminance. A channel-total check alone would miss permutations.
    const auto bgra=static_cast<const uint8_t*>(full.bytes);
    uint32_t bins[4][256]{};
    for(size_t k=0;k<4*n;k+=4){
        const unsigned b=bgra[k],g=bgra[k+1],r=bgra[k+2];
        if(bgra[k+3]!=255)return fail(@"unexpected alpha");
        ++bins[0][r];++bins[1][g];++bins[2][b];
        ++bins[3][(77*r+150*g+29*b)>>8];
    }
    if(std::memcmp(bins,f.bins.bytes,sizeof bins))return fail(@"Metal histogram differs from output pixels");
    unsigned lit=0;
    for(auto count:bins[3])if(count)++lit;
    if(lit<2 && ![name hasPrefix:@"contrast"])return fail(@"flat luminance");
    // Compression is the sole metadata difference in matching references.
    // Match the complete mosaic, dimensions, depth and Bayer phase exactly.
    [ref resetBytesInRange:NSMakeRange(12,4)];
    NSArray *prior=seen[ref];
    NSString *compared=@"-";
    if(prior){
        compared=prior[0];
        if(![full isEqualToData:prior[1]]||![f.bins isEqualToData:prior[2]]||
           ![fit isEqualToData:prior[3]])
            return fail([NSString stringWithFormat:@"final pixels, histogram or fit differ from %@",compared]);
        ++counts.equal;
        if([prior[4] unsignedIntValue]!=code)++counts.crossCompression;
        if(fit.length)++counts.fitEqual;
        counts.comparisonPixels+=n;
    }else{
        seen[ref]=@[name,full,[f.bins copy],fit,@(code)];
    }
    counts.pixelCount+=n;
    if(fit.length)++counts.fit;
    ++counts.passed;
    printf("PASS\t%s\t%zu\t%zu\t%s\t%s\t%s\t%s\t%u\t%s\t%zu\n",
           name.UTF8String,w,h,reportedDepth.UTF8String,encoding.UTF8String,
           f.engine.UTF8String,decoder.UTF8String,lit,compared.UTF8String,fit.length/4);
    return true;
}

static int run(NSString* base) {
    printf("# Metal: %s\n",RLMetalStatus().UTF8String);
    printf("result\tfile\twidth\theight\tdepth\tcompression\tengine\tdecoder\tluminanceBins\tequalTo\tfitPixels\n");
    NSMutableDictionary<NSData*,NSArray*> *seen=[NSMutableDictionary dictionary];
    Counts c;
    unsigned sizes[2]={};
    int k=0;
    for(NSString* dir in @[@"dng-fixtures",@"dng-fixtures/equal"]){
        NSString *folder=[base stringByAppendingPathComponent:dir];
        NSError *error=nil;
        NSArray<NSString*> *files=[[NSFileManager defaultManager] contentsOfDirectoryAtPath:folder error:&error];
        if(!files){fprintf(stderr,"Missing fixtures: %s\n",error.description.UTF8String);return 2;}
        for(NSString *file in [files sortedArrayUsingSelector:@selector(compare:)])@autoreleasepool{
            if(![file.pathExtension isEqual:@"dng"]||[file hasPrefix:@"bad-"])continue;
            ++sizes[k];
            if(!checkOne([folder stringByAppendingPathComponent:file],seen,c))++c.failed;
        }
        ++k;
    }
    bool ok=!c.failed&&sizes[0]==44&&sizes[1]==16&&c.passed==60&&seen.count==33&&c.equal==27&&
            c.crossCompression==13&&c.fit>=4&&c.fitEqual>=3;
    printf("# %s sensor=%u equalFixtures=%u passed=%u failed=%u distinctScenes=%zu comparisons=%u "
           "crossCompression=%u fitImages=%u fitComparisons=%u outputPixels=%zu comparedPixels=%zu\n",
           ok?"PASS":"FAIL",sizes[0],sizes[1],c.passed,c.failed,size_t(seen.count),c.equal,
           c.crossCompression,c.fit,c.fitEqual,c.pixelCount,c.comparisonPixels);
    return ok?0:3;
}

int main(int argc,char** argv){@autoreleasepool {
    if(argc!=2)return 1;
    setvbuf(stdout,nullptr,_IOLBF,0);
    NSString *base=@(argv[1]);
    NSOperationQueue *q=[NSOperationQueue new];
    q.qualityOfService=NSQualityOfServiceUserInitiated;
    q.maxConcurrentOperationCount=1;
    __block int result=99;
    [q addOperationWithBlock:^{@autoreleasepool{result=run(base);}}];
    [q waitUntilAllOperationsAreFinished];
    return result;
}}
