// Run python3 Tests/quality-fixtures.py "$work/quality" before calling this
// from a GUI test host with the normal Metal kernels. Add only to that host:
// FOUNDATION_EXPORT NSString * _Nonnull QualityReport(NSString * _Nonnull folder);
// Call on a background queue. No source or output files are written here.
#import "../Bridge.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#import <dispatch/dispatch.h>

namespace {
struct Sample {
    double r, g, b;
    double y() const { return .2126*r + .7152*g + .0722*b; }
};

struct Image {
    const uint8_t *data;
    size_t stride;
    Sample operator()(int x, int y) const {
        auto p = data + y*stride + 4*x;
        return {double(p[2]), double(p[1]), double(p[0])};
    }
};

struct Stats {
    double sum = 0, sum2 = 0;
    int n = 0;
    void add(double x) { sum += x; sum2 += x*x; ++n; }
    double mean() const { return sum/n; }
    double variance() const { return std::max(0., sum2/n - mean()*mean()); }
};

struct Patch {
    Stats y, rg, bg;
    void add(Sample p) {
        y.add(p.y());
        rg.add(p.r-p.g);
        bg.add(p.b-p.g);
    }
    double chromaNoise() const { return std::sqrt(rg.variance() + bg.variance()); }
    double cast() const { return std::hypot(rg.mean(), bg.mean()); }
};

Patch region(Image image, int x0, int y0, int w, int h) {
    Patch patch;
    for (int y=y0; y<y0+h; ++y)
        for (int x=x0; x<x0+w; ++x) patch.add(image(x,y));
    return patch;
}

// Project four slanted edges onto their normals. Interpolate 10% and 90%
// crossings in 1/8-pixel bins, normalizing to each edge's own two plateaus.
void edges(Image image, NSMutableString *out) {
    const double slopes[] = {.137, -.323, .719, -.957};
    Patch transition;
    double width = 0;
    for (int row=0; row<4; ++row) {
        const double m = slopes[row];
        Stats low, high;
        std::array<Stats,96> bins{};
        for (int y=12; y<116; ++y) for (int x=656; x<880; ++x) {
            const double d = (x-768 - m*(y-63.5)) / std::sqrt(1+m*m);
            const auto p = image(x,128*row+y);
            if (d < -10) low.add(p.y());
            if (d > 10) high.add(p.y());
            if (std::abs(d) < 3) transition.add(p);
            const int bin = int(std::floor(8*d)) + 48;
            if (bin >= 0 && bin < 96) bins[bin].add(p.y());
        }
        auto crossing = [&](double level) -> double {
            if (high.mean() <= low.mean()) return NAN;
            const double target = low.mean() + level*(high.mean()-low.mean());
            double prevX = -6, prevY = low.mean();
            for (int i=0; i<96; ++i) {
                if (!bins[i].n) continue;
                const double x = (i+.5)/8 - 6, y = bins[i].mean();
                if (y >= target) return prevX + (x-prevX)*(target-prevY)/(y-prevY);
                prevX = x;
                prevY = y;
            }
            return NAN;
        };
        width += (crossing(.9)-crossing(.1)) / 4;
    }
    [out appendFormat:@" edge10-90=%.2fpx edgeC=%.2f",width,transition.chromaNoise()];
}

// Estimate contrast at the *known* input frequency, not the variance of
// noisy pixels. All sample windows span whole cycles in both dimensions.
// Normalize to each orientation's low-frequency response before averaging.
void texture(Image image, NSMutableString *out) {
    constexpr int cycles[2][4] = {{6,18,24,33},{4,13,17,23}};
    double relative[3] = {}, signal = 0, residual = 0;
    Patch fine;
    for (int row=0; row<4; ++row) {
        double reference = 0;
        for (int col=0; col<4; ++col) {
            double a = 0, b = 0;
            Stats luma;
            for (int j=16; j<112; ++j) for (int i=48; i<336; ++i) {
                const int x = col*384+i, y = 512+row*128+j;
                const int axis[] = {x,y,x+y,x-y};
                const double phase = 2*M_PI*cycles[row/2][col]*axis[row]/96;
                const auto p = image(x,y);
                luma.add(p.y());
                a += p.y()*std::sin(phase);
                b += p.y()*std::cos(phase);
                if (col) fine.add(p);
            }
            const double amplitude = 2*std::hypot(a,b)/(288*96);
            if (!col) reference = amplitude;
            else {
                relative[col-1] += reference > .01 ? 25*amplitude/reference : NAN;
                // The phase is known. Count only in-phase contrast, with
                // noise, phase errors and distortion in a separate RMS.
                const double aligned = 2*a/(288*96);
                signal += aligned/12;
                residual += std::max(0., luma.variance()-.5*aligned*aligned)/12;
            }
        }
    }
    [out appendFormat:@" detail%%=%.1f/%.1f/%.1f textureC=%.2f fineAmplitude=%.3f fineResidual=%.3f",
        relative[0],relative[1],relative[2],fine.chromaNoise(),signal,std::sqrt(residual)];
}

NSString *measure(CGImageRef cg) {
    const auto stride = CGImageGetBytesPerRow(cg);
    if (CGImageGetWidth(cg)!=1536 || CGImageGetHeight(cg)!=1024 ||
        CGImageGetBitsPerPixel(cg)!=32 || CGImageGetBitsPerComponent(cg)!=8 ||
        (CGImageGetBitmapInfo(cg)&kCGBitmapByteOrderMask)!=kCGBitmapByteOrder32Little ||
        CGImageGetAlphaInfo(cg)!=kCGImageAlphaNoneSkipFirst || stride < 1536*4)
        return @"ERROR unexpected image geometry or format";
    NSData * __attribute__((objc_precise_lifetime)) bytes =
        CFBridgingRelease(CGDataProviderCopyData(CGImageGetDataProvider(cg)));
    if (bytes.length < stride*1024) return @"ERROR truncated image";
    const Image image{static_cast<const uint8_t *>(bytes.bytes),stride};
    NSMutableString *out = [NSMutableString string];
    for (int i=0; i<2; ++i) {
        const auto p = region(image,24+256*i,24,208,464);
        [out appendFormat:@" %@=%.2f/%.2f/%.2f",i?@"mid":@"dark",
            p.y.mean(),std::sqrt(p.y.variance()),p.chromaNoise()];
    }
    edges(image,out);
    texture(image,out);
    double spread = 0, cast = 0, lastY = 0;
    int steps = 0;
    for (int i=0; i<6; ++i) {
        const auto p = region(image,1044+512*i/6,24,44,208);
        const double r = p.rg.mean(), b = p.bg.mean();
        spread += (std::max({r,0.,b})-std::min({r,0.,b}))/6;
    }
    for (int i=0; i<16; ++i) {
        const auto p = region(image,1032+32*i,280,16,208);
        if (i && p.y.mean()-lastY >= 1) ++steps;
        lastY = p.y.mean();
        cast += p.cast()/16;
    }
    [out appendFormat:@" colorSpread=%.1f highlightSteps=%d/15 highlightCast=%.2f",
        spread,steps,cast];
    return out;
}
// Histograms by themselves cannot detect a mirrored or transposed image.
bool samePixels(RLFrame *a, RLFrame *b) {
    if (!a.image || !b.image || ![a.bins isEqualToData:b.bins] ||
        CGImageGetWidth(a.image)!=CGImageGetWidth(b.image) ||
        CGImageGetHeight(a.image)!=CGImageGetHeight(b.image)) return false;
    CFDataRef x=CGDataProviderCopyData(CGImageGetDataProvider(a.image));
    CFDataRef y=CGDataProviderCopyData(CGImageGetDataProvider(b.image));
    bool same=x && y && CFEqual(x,y);
    if(x)CFRelease(x);
    if(y)CFRelease(y);
    return same;
}

bool checkExposure(NSString *path,RLSettings settings) {
    settings.tone=2;settings.engine3=true;settings.exposureEV=0;
    RLFrame *first=RLDecode(path,settings);
    if(!first.image || !first.linearCost)return false;
    RLRequest *r=[RLRequest new];
    if([r adjust:first exposure:0 tone:1] || [r adjust:first exposure:1.01])return false;
    RLFrame *cold=[r adjust:first exposure:.60];
    RLSettings direct=settings;
    direct.exposureEV=.60;
    if(!samePixels(cold,RLDecode(path,direct)) || [cold.bins isEqualToData:first.bins])return false;
    // Run the same idle work from GUI and command-line hosts. dispatch_sync
    // alone can run on the calling thread, which may be the main thread.
    dispatch_semaphore_t done=dispatch_semaphore_create(0);
    __block BOOL warm=NO;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY,0),^{
        @autoreleasepool{warm=[first prepareExposure] && [first prepareExposure];}
        dispatch_semaphore_signal(done);
    });
    if(dispatch_semaphore_wait(done,dispatch_time(DISPATCH_TIME_NOW,10*NSEC_PER_SEC)) || !warm)
        return false;
    RLFrame *hot=[r adjust:first exposure:.60];
    RLFrame *back=hot?[r adjust:hot exposure:0]:nil;
    return hot.linearCost==first.linearCost && hot.gain==first.gain &&
           samePixels(hot,cold) && samePixels(first,back);
}
} // namespace

extern "C" NSString *QualityReport(NSString *folder) {
    NSMutableString *out = [NSMutableString stringWithFormat:
        @"%@ | Synthetic Bayer 1536x1024, gain=1 EV=0, 1 warmup + 5 timed RLDecode runs per mode\n"
         "8-bit units. dark/mid=mean Y / sigma Y / sigma C. C=(R-G,B-G). "
         "detail=relative contrast at ~0.19/0.25/0.34 cycles per pixel. "
         "colorSpread=mean RGB range (not color accuracy). highlightSteps=adjacent Y increases >=1.\n",
        RLMetalStatus()];
    RLSettings s{};
    s.metal = s.demosaic = s.sharpen = s.luma = true;
    s.tone=2;s.engine3=true;
    s.quality = 11;
    s.locked = 1024;
    using Clock = std::chrono::steady_clock;
    for (int iso : {100,3200,12800}) {
        NSString *name = [NSString stringWithFormat:@"RLQuality-%d.dng",iso];
        NSString *path = [folder stringByAppendingPathComponent:name];
        double ms[2][5]{};
        NSString *metrics[2]{}, *engine[2]{};
        bool valid = true;
        for (int pass=0; pass<=5 && valid; ++pass) {
            for (int order=0; order<2; ++order) @autoreleasepool {
                const int mode = order ^ (pass & 1);
                s.sharpen=mode;s.sharpenAmount=mode?65:0;
                auto start = Clock::now();
                RLFrame *frame = RLDecode(path,s);
                auto end = Clock::now();
                if (!frame.image || (pass && ![engine[mode] isEqualToString:frame.engine])) {
                    [out appendFormat:@"ERROR %@ mode=%d %@\n",name,mode,
                        frame.image?@"engine changed during test":frame.error];
                    valid = false;
                    break;
                }
                if (!pass) engine[mode] = frame.engine;
                else ms[mode][pass-1] = std::chrono::duration<double,std::milli>(end-start).count();
                if (pass==5) metrics[mode] = measure(frame.image);
            }
        }
        if (!valid) continue;
        if ([metrics[0] isEqualToString:metrics[1]])
            [out appendFormat:@"ERROR sharpening did not change metrics at ISO %d\n",iso];
        for (int mode=0; mode<2; ++mode) {
            auto &times = ms[mode];
            std::sort(times,times+5);
            [out appendFormat:@"ISO %d %@ [%@] p50=%.2fms (%.2f-%.2f)%@\n",iso,
                mode?@"sharpen65":@"sharpen0",engine[mode],times[2],times[0],times[4],metrics[mode]];
        }
        if (![engine[0] isEqualToString:RLAlderMetalLabel] || ![engine[1] isEqualToString:RLAlderMetalLabel])
            [out appendString:@"WARNING fallback detected, not a Metal comparison\n"];
    }
    // Keep support for old manually prepared three-target folders.
    NSString *weak = [folder stringByAppendingPathComponent:@"RLQuality-Weak-12800.dng"];
    if ([[NSFileManager defaultManager] fileExistsAtPath:weak]) {
        for (int amount : {50,65}) @autoreleasepool {
            RLSettings selected=s;
            selected.sharpen=true; selected.sharpenAmount=amount;
            RLFrame *frame=RLDecode(weak,selected);
            if (frame.image && [frame.engine isEqualToString:RLAlderMetalLabel])
                [out appendFormat:@"ISO 12800 weak sharpen%d%@\n",amount,measure(frame.image)];
            else [out appendString:@"ERROR weak texture target unavailable on Metal\n"];
        }
    } else [out appendString:@"SKIP optional half-contrast fixture\n"];
    // Check both sides of the high-ISO threshold, including the bypass
    // and colour-only paths. Cached and direct frames must match exactly.
    bool match=true;
    for(int iso : {100,3200,12800}) for(unsigned flags=0;flags<4;flags++) @autoreleasepool {
        RLSettings selected=s;
        selected.sharpen=true;selected.sharpenAmount=65;
        selected.disableChroma=(flags&1)!=0;
        selected.luma=(flags&2)!=0;
        NSString *name=[NSString stringWithFormat:@"RLQuality-%d.dng",iso];
        if(!checkExposure([folder stringByAppendingPathComponent:name],selected)){
            match=false;
            [out appendFormat:@"ERROR cache mismatch or unavailable ISO %d flags %u\n",iso,flags];
        }
    }
    if(match)[out appendString:@"PASS 12 Alder exposure cache cases, all bytes match at 0 and +0.60 EV\n"];
    return out;
}

#ifdef QUALITY_CLI
#include <cstdio>
int main(int argc,char **argv) {
    @autoreleasepool {
        if(argc!=2)return 2;
        if([RLMetalStatus() containsString:@"无 Metal 设备"]){
            fprintf(stderr,"SKIP Metal unavailable, run from a logged-in Mac desktop\n");
            return 77;
        }
        NSString *report=QualityReport(@(argv[1]));
        puts(report.UTF8String);
        return [report containsString:@"ERROR"] || [report containsString:@"WARNING"] ||
               ![report containsString:[NSString stringWithFormat:@"sharpen65 [%@]", RLAlderMetalLabel]];
    }
}
#endif
