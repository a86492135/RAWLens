// RawLens for macOS • GPL-3.0-only
#import "../Bridge.h"
#include "../raw_engine.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cmath>

static void verify(RLFrame *frame,bool compressed=false){
    if(!frame.image)NSLog(@"Failed to develop: %@",frame.error);
    assert(frame.image && frame.bins.length==4096 && frame.gain>0);
    if(compressed){
        assert(frame.systemRaw && [frame.engine hasSuffix:RLAlderName]);
        assert(([frame.rows containsObject:@[@"压缩",@"C-RAW"]]));
        assert(([frame.rows containsObject:@[@"解码器",@"macOS RAW / 佳能 C-RAW"]]));
    }else assert(!frame.systemRaw && [frame.engine isEqualToString:RLAlderMetalLabel]);
    size_t w=CGImageGetWidth(frame.image),h=CGImageGetHeight(frame.image);
    if(frame.fitImage){
        assert(CGImageGetWidth(frame.fitImage)==(w+1)/2);
        assert(CGImageGetHeight(frame.fitImage)==(h+1)/2);
    }
    auto hist=static_cast<const uint32_t*>(frame.bins.bytes);
    for(int c=0;c<4;c++){
        size_t count=0;
        for(int j=0;j<256;j++)count+=hist[256*c+j];
        assert(count==w*h);
    }
}

int main(int argc,char **argv){@autoreleasepool{
    assert([RLAlderMetalLabel isEqualToString:[@"Metal · " stringByAppendingString:RLAlderName]]);
    for (float g : {1.f, 2.525391f, 8.f}) {
        std::vector<float> a,b,lower;
        for(double ev : {-1., -.33, 0., .6, 1.}){
            BuildAlderYLut(g,a,ev,false);
            BuildAlderYLut(g,b,ev,true);
            assert(a.size()==65536 && b.size()==131071);
            assert(std::equal(a.begin(),a.end(),b.begin()));
            assert(b[0]==0 && b.back()<1 && b.back()>b[65535]);
            for(size_t i=1;i<b.size();++i){
                assert(std::isfinite(b[i]) && b[i]>=b[i-1]);
                assert(lower.empty() || b[i]>=lower[i]);
            }
            lower=b;
        }
    }
    puts("PASS Alder: extended domain, monotonicity, exposure, highlight headroom");
    if(!MetalAvailable()){
        fprintf(stderr,"Required Metal device unavailable. Run in a logged-in desktop session.\n");return 77;
    }
    RLSettings s{};
    s.sharpen=s.demosaic=s.luma=s.metal=s.engine3=true;
    s.quality=11;s.tone=2;s.sharpenAmount=65;
    for(int n=1;n<=4;n++)@autoreleasepool{
        NSString *file=[NSString stringWithFormat:@".build/fixtures/测试 %02d.dng",n];
        RLFrame *frame=RLDecode(file,s);
        verify(frame);
        assert(CGImageGetWidth(frame.image)==(n%2?962:642));
        assert(CGImageGetHeight(frame.image)==(n%2?642:962));
    }
    RLFrame *bad=RLDecode(@".build/fixtures/损坏.dng",s);
    assert(!bad.image && bad.error.length);
    NSString *noise=@".build/fixtures/Chroma.dng";
    RLRequest *request=[RLRequest new];
    [request cancel];
    assert(![request decode:noise settings:s].image);
    RLSettings manual=s;manual.locked=2048;
    RLFrame *sharp=RLDecode(noise,manual);
    verify(sharp);
    assert(sharp.gain==2 && ![request adjust:sharp exposure:0.6]);
    manual.sharpen=false;manual.sharpenAmount=0;
    RLFrame *soft=RLDecode(noise,manual);
    verify(soft);
    assert(![sharp.bins isEqualToData:soft.bins]);
    puts("PASS native Alder Metal orientations, histograms, gain, sharpen 0/65, bad input and cancellation");
    // Optional real-file check, kept separate from the native-only suite.
    bool compressed=argc>1 && !strcmp(argv[1],"--craw");
    assert(!compressed || argc>2);
    for(int i=compressed?2:1;i<argc;i++)@autoreleasepool{
        RLFrame *frame=RLDecode(@(argv[i]),s);
        verify(frame,compressed);
        if(compressed){
            auto adjust=[RLRequest new];
            RLFrame *plus=[adjust adjust:frame exposure:.35];
            verify(plus,true);
            RLFrame *back=[adjust adjust:plus exposure:0];
            verify(back,true);
            assert([back.bins isEqualToData:frame.bins]);
        }
        NSLog(@"PASS %@ %@ %.2f ms",@(argv[i]),frame.engine,frame.ms);
    }
}}
