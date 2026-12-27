// RawLens macOS • GPL-3.0-only
#include "../raw_engine.h"
#include "../AFFrame.h"
#include <cassert>
#include <cstdio>
static bool near(double x,double y){return std::abs(x-y)<1.e-9;}
int main(){
    for(bool little:{false,true}){
        NativeTags tags;
        tags.little=little;
        auto put=[&](int p,int v){
            tags.af.at(p+!little)=uint8_t(v);
            tags.af.at(p+little)=uint8_t(unsigned(v)>>8);
        };
        tags.af.resize(8);put(0,6000);put(2,4000);put(4,1200);put(6,1200);
        const double xy[][2]={{.2,.3},{.8,.3},{.2,.7},{.8,.7},{.3,.2},{.3,.8},{.7,.2},{.7,.8}};
        for(int i=0;i<8;i++){
            tags.flip=i;
            auto points=af::read(tags);
            assert(points.size()==1 && near(points[0].x,xy[i][0]) && near(points[0].y,xy[i][1]));
        }
        put(0,100);assert(af::read(tags).empty());
        tags.flip=0;
        tags.af.assign(34,0);
        put(0,34);put(4,2);put(6,2);put(12,6000);put(14,4000);
        put(16,360);put(18,100);put(20,320);put(22,240);
        put(24,-1200);put(26,300);put(28,600);put(30,0);put(32,1);
        auto regions=af::read(tags,true);
        assert(regions.size()==1 && near(regions[0].x,.3) && near(regions[0].y,.35));
        put(32,3);assert(af::read(tags,true).size()==2);
        put(32,0);assert(af::read(tags,true).empty());
        put(32,1);put(4,65535);assert(af::read(tags,true).empty());
        unsigned crop[]={2,8280,5520,5408,3608,1436,956},inset[]={8,8,5392,3592};
        std::copy_n(crop,7,tags.sensorCrop);std::copy_n(inset,4,tags.inset);
        for(int offset:{42,62}){
            tags.af.assign(76,0);
            std::memcpy(tags.af.data(),offset==62?"0400":"0300",4);
            int j=0;
            for(int v:{8256,5504,2569,2990,1060,608}){put(offset+j,v);j+=2;}
            assert(af::read(tags).empty());
            tags.af[7]=1;
            regions=af::read(tags);
            assert(regions.size()==1 && near(regions[0].x,1137./5392) && near(regions[0].y,2034./3592));
            tags.af[1]='9';assert(af::read(tags).empty());
            tags.af[1]=offset==62?'4':'3';
            for(int n=offset+11;n>=9;n--){tags.af.resize(n);assert(af::read(tags).empty());}
        }
    }
    puts("PASS Sony rotations, Canon masks, Nikon DX crop, endian handling and malformed AF records");
}
