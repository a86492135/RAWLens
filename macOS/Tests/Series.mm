// RawLens for macOS • GPL-3.0-only
// One fresh process per series. The input files are only ever read.
// Keep decoded images, NSError strings and actual paths out of the TSV.
#import "../Bridge.h"
#include <chrono>
#include <cstdio>
#include <cstdint>

namespace {
using Timer=std::chrono::steady_clock;
static NSString *field(RLFrame *frame, NSString *key) {
    for (NSArray<NSString *> *pair in frame.rows)
        if (pair.count==2 && [pair.firstObject isEqualToString:key]) return pair.lastObject;
    return @"?";
}

static bool samePixels(CGImageRef a, CGImageRef b) {
    if (!a || !b || CGImageGetWidth(a)!=CGImageGetWidth(b) ||
        CGImageGetHeight(a)!=CGImageGetHeight(b)) return false;
    auto p=CGDataProviderCopyData(CGImageGetDataProvider(a));
    auto q=CGDataProviderCopyData(CGImageGetDataProvider(b));
    bool same=p && q && CFEqual(p,q);
    if (p) CFRelease(p);
    if (q) CFRelease(q);
    return same;
}

static bool validBins(RLFrame *frame, size_t pixels) {
    if (frame.bins.length!=4*256*sizeof(uint32_t)) return false;
    const auto *bins=static_cast<const uint32_t *>(frame.bins.bytes);
    for (int channel=0;channel<4;channel++) {
        size_t sum=0;
        for (int i=0;i<256;i++) sum+=bins[channel*256+i];
        if (sum!=pixels) return false;
    }
    return true;
}

static int run(NSString *mode, NSArray<NSString *> *files) {
    const bool sustained=[mode isEqualToString:@"long"];
    const bool keep=sustained || [mode isEqualToString:@"keep"];
    const bool mixed=[mode isEqualToString:@"m"];
    if (!mixed && !keep && ![mode isEqualToString:@"seq"]) return 1;
    // Report only fixed aliases, even for --files and failed decodes.
    NSArray<NSString *> *labels=mixed
        ? @[@"Z8.NEF",@"Z8HE.NEF",@"Z9HE.NEF",@"R6.CR3",@"R5C.CR3",@"DSC07926.ARW"]
        : @[@"DSC06538.ARW",@"DSC06539.ARW",@"DSC06540.ARW",@"DSC06541.ARW",@"DSC06542.ARW"];
    if (sustained) {
        NSMutableArray<NSString *> *aliases=[NSMutableArray array];
        for (NSUInteger i=0;i<files.count;++i)
            [aliases addObject:[NSString stringWithFormat:@"frame-%03lu", (unsigned long)i+1]];
        labels=aliases;
    }
    if (!files.count || files.count!=labels.count) return 1;
    NSMutableArray<RLFrame *> *live=[NSMutableArray array];
    RLFrame *first=nil;

    // Initialize Metal before the first decode, not inside its timer.
    NSString *gpu=RLMetalStatus();
    if ([gpu hasPrefix:@"Apple "] && ![gpu containsString:@"/"] && ![gpu containsString:@"\n"])
        printf("# %s\n",gpu.UTF8String);
    puts("name\tpass\twall\topen\tunpack\tdevelop\tconvert\tgain\tengine\tdecoder\twidth\theight\tencoding");
    const int passes=sustained ? 33 : 8;
    for (int pass=0;pass<passes;pass++) {
        for (NSUInteger j=0;j<files.count;j++) @autoreleasepool {
            // A full warm-up, then 32 uninterrupted traversals. End on
            // frame 1 so the held buffer can be checked after the run.
            bool reverse=sustained ? pass>0 && !(pass&1) : (pass&1);
            NSUInteger index=reverse ? files.count-1-j:j;
            NSString *file=files[index], *label=labels[index];
            RLSettings opts={};
            opts.metal=opts.demosaic=opts.sharpen=opts.luma=opts.engine3=true;
            opts.quality=11;
            opts.tone=2;
            opts.sharpenAmount=65;
            const auto start=Timer::now();
            RLFrame *frame=RLDecode(file,opts);
            const double ms=std::chrono::duration<double,std::milli>(Timer::now()-start).count();
            if (!frame.image || frame.systemRaw || ![frame.engine isEqualToString:RLAlderMetalLabel]) {
                fprintf(stderr,"No native Metal frame for %s in pass %d\n",label.UTF8String,pass);
                return 2;
            }
            const size_t w=CGImageGetWidth(frame.image), h=CGImageGetHeight(frame.image);
            if (!validBins(frame,w*h)) {
                fprintf(stderr,"Histogram mismatch for %s in pass %d\n",label.UTF8String,pass);
                return 3;
            }
            printf("%s\t%d\t%.3f\t%s\t%s\t%s\t%s\t%.6f\t%s\t%s\t%zu\t%zu\t%s\n",
                   label.UTF8String,pass,ms,field(frame,@"打开").UTF8String,
                   field(frame,@"解包").UTF8String,field(frame,@"显影").UTF8String,
                   field(frame,@"转换").UTF8String,frame.gain,frame.engine.UTF8String,
                   field(frame,@"解码器").UTF8String,w,h,field(frame,@"压缩").UTF8String);
            if (keep) {
                if (!pass && !j) first=frame;
                [live addObject:frame];
                if (live.count>3) [live removeObjectAtIndex:0];
                if (pass==passes-1 && j==files.count-1 && !samePixels(first.image,frame.image)) {
                    fputs("Retained frame differs from its final decode\n",stderr);
                    return 4;
                }
            }
        }
    }
    puts("# PASS");
    return (fflush(stdout)==0 && !ferror(stdout)) ? 0:5;
}
}

int main(int argc,char **argv) { @autoreleasepool {
    if (argc<3) return 1;
    NSString *mode=[NSString stringWithUTF8String:argv[1]];
    NSMutableArray<NSString *> *files=[NSMutableArray array];
    for (int i=2;i<argc;i++) {
        NSString *file=[NSString stringWithUTF8String:argv[i]];
        if (!file.length) return 1;
        [files addObject:file];
    }
    NSOperationQueue *queue=[NSOperationQueue new];
    queue.qualityOfService=NSQualityOfServiceUserInitiated;
    queue.maxConcurrentOperationCount=1;
    __block int result=1;
    [queue addOperationWithBlock:^{ @autoreleasepool { result=run(mode,files); } }];
    [queue waitUntilAllOperationsAreFinished];
    return result;
}}
