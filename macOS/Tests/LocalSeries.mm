// RawLens macOS • GPL-3.0-only. Reads the supplied originals, makes no sidecars.
#import "../Bridge.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <vector>

using Clock=std::chrono::steady_clock;
static NSString *field(RLFrame *f, NSString *key){
    for(NSArray<NSString*> *row in f.rows)
        if(row.count==2 && [row.firstObject isEqualToString:key])return row.lastObject;
    return nil;
}
static bool valid(RLFrame *f){
    if(!f.image || f.bins.length!=4096 || ![f.engine isEqualToString:RLAlderMetalLabel])return false;
    size_t pixels=CGImageGetWidth(f.image)*CGImageGetHeight(f.image);
    auto bins=static_cast<const uint32_t*>(f.bins.bytes);
    for(int c=0;c<4;c++){
        size_t total=0;
        for(int j=0;j<256;j++)total+=bins[256*c+j];
        if(total!=pixels)return false;
    }
    return pixels>0;
}
static void summary(const char *label, std::vector<double>& times){
    std::sort(times.begin(),times.end());
    const size_t n=times.size();
    auto under=std::lower_bound(times.begin(),times.end(),100.)-times.begin();
    printf("%s p50=%.2f p95=%.2f max=%.2f under100=%td/%zu\n", label,
            .5*(times[(n-1)/2]+times[n/2]),times[(95*n-1)/100],times.back(),under,n);
}
int main(int argc,char **argv){@autoreleasepool{
    if(argc<2)return 2;
    if(![RLMetalStatus() length] || [RLMetalStatus() containsString:@"无 Metal"]){
        fprintf(stderr,"SKIP requires a logged-in desktop and Metal device\n");return 77;
    }
    RLSettings settings{};
    settings.metal=settings.demosaic=settings.sharpen=settings.luma=settings.engine3=true;
    settings.sharpenAmount=65;settings.quality=11;settings.tone=2;settings.exposureEV=0;
    std::vector<double> wall, unpack;
    NSMutableArray<RLFrame*> *held=[NSMutableArray array];
    for(int pass=1;pass<=4;pass++){
        for(int i=1;i<argc;i++)@autoreleasepool{
            NSString *path=[NSString stringWithUTF8String:argv[i]];
            auto start=Clock::now();
            RLFrame *f=RLDecode(path,settings);
            double ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
            if(!valid(f) || !field(f,@"解包").length){
                fprintf(stderr,"FAIL #%d: expected full Metal frame and valid histogram\n",i);return 1;
            }
            wall.push_back(ms);
            unpack.push_back(field(f,@"解包").doubleValue);
            printf("pass=%d #%d decoder=%s unpack=%.0f wall=%.3f\n",pass,i,
                   (field(f,@"解码器")?:@"unknown").UTF8String,unpack.back(),ms);
            [held addObject:f];
            if(held.count>3)[held removeObjectAtIndex:0];
            // Confirm a still-live frame is untouched after its neighbours render.
            if(held.count==3 && held.firstObject.linearCost && pass%2==0 && wall.size()%10==0){
                RLFrame *again=[[RLRequest new] adjust:held.firstObject exposure:0];
                if(!valid(again) || ![again.bins isEqualToData:held.firstObject.bins]){
                    fprintf(stderr,"FAIL previous frame changed\n");return 1;
                }
            }
        }
    }
    summary("unpack (rounded ms)",unpack);summary("wall (ms)",wall);
    return 0;
}}
