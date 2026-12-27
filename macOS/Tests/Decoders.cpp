// RawLens for macOS • GPL-3.0-only
#include "NativeCheck.h"
#include <cassert>
#include <cmath>
#include <cstdio>

static void fixtures() {
    NativePlane p;
    unsigned flips[]={0,6,3,5};
    for(unsigned n=0;n<4;n++){
        char path[128];snprintf(path,sizeof path,".build/fixtures/测试 %02d.dng",n+1);
        assert(plainDNG(path,p,nullptr));
        assert(p.width==962&&p.height==642&&p.flip==flips[n]&&p.white==16383&&p.black[0]==64&&p.pixels[0]==64);
        assert(p.wb[0]==2&&p.wb[1]==1&&p.wb[2]==1.5&&p.wb[3]==1);
        for(int x=0;x<3;x++)for(int y=0;y<3;y++)assert(fabs(p.matrix[x][y]-(x==y))<.001);
    }
    for(int iso : {100,3200,12800}){
        char path[128];snprintf(path,sizeof path,".build/quality-fixtures/RLQuality-%d.dng",iso);
        assert(plainDNG(path,p,nullptr)&&p.iso==iso);
    }
    assert(plainDNG(".build/fixtures/Chroma.dng",p,nullptr)&&p.iso==3200);
    assert(!plainDNG(".build/fixtures/损坏.dng",p,nullptr)&&p.iso==3200);
    LinearRaw arq;
    assert(!plainARQ(".build/fixtures/Chroma.dng",arq,nullptr));
    puts("PASS DNG orientations, WB, D65 matrix, EXIF/direct ISO, bad files and ARQ rejection");
}

int main(int argc,char **argv){
    NativePlane p;
    assert(!canonPlane("/dev/null",p,nullptr));
    assert(!readNativePlane("/dev/null",p));
    assert(!plainDNG("/dev/null",p,nullptr));
    puts("PASS native decoders reject empty input");
    for(int i=1;i<argc;i++){
        const char *path=argv[i];
        if(!strcmp(path,"--fixtures")){fixtures();continue;}
        NativePlane a,b;
        std::atomic<int> stop{1};
        assert(!decodePlane(path,a,&stop)&&!a.pixels);
        stop.store(0);
        if(!decodePlane(path,a,&stop)){fprintf(stderr,"Native decode failed: %s\n",path);return 1;}
        assert(a.pixels&&a.width&&a.height&&a.white&&!a.codec.empty());
        assert(a.left+a.width<=a.rawWidth&&a.top+a.height<=a.rawHeight);
        assert(decodePlane(path,b));
        assert(a.rawWidth==b.rawWidth&&a.rawHeight==b.rawHeight&&a.codec==b.codec);
        size_t n=size_t(a.rawWidth)*a.rawHeight;
        assert(!memcmp(a.pixels.get(),b.pixels.get(),2*n));
        printf("PASS %s %s %ux%u, %zu sensor samples repeat exactly, stop respected\n",a.codec.c_str(),a.model.c_str(),a.rawWidth,a.rawHeight,n);
    }
}
