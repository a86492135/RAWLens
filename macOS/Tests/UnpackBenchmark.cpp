// RawLens for macOS • GPL-3.0-only
#include "NativeCheck.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>

int main(int argc,char **argv){
    if(argc<2)return 2;
    using Clock=std::chrono::steady_clock;
    for(int i=1;i<argc;i++){
        std::array<double,21> elapsed;
        unsigned slow=0;
        for(int j=-1;j<int(elapsed.size());j++){
            NativePlane p;
            auto start=Clock::now();
            if(!decodePlane(argv[i],p)){fprintf(stderr,"Native decode failed: %s\n",argv[i]);return 1;}
            double ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
            if(j<0)continue;
            elapsed[j]=ms;
            slow+=ms>100;
        }
        std::sort(elapsed.begin(),elapsed.end());
        printf("%s  native open + unpack, 21 runs  p50 %.2f ms  p95 %.2f ms  max %.2f ms  >100 ms %u\n",
               argv[i],elapsed[10],elapsed[19],elapsed.back(),slow);
    }
}
