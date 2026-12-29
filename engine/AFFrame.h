// RawLens for Windows, adapted from macOS • GPL-3.0-only
#pragma once
#include "NativePlane.h"
#include <algorithm>
#include <vector>
#include <cstring>

namespace af {
// Normalized top-left coordinates in the oriented display image.
struct Region { double x,y,w,h; };
using Regions = std::vector<Region>;
inline void add(Regions &out,int flip,double w,double h,double x,double y,double bw,double bh) {
    if(w<16 || h<16 || x<0 || y<0 || x>=w || y>=h || bw<0 || bh<0 || bw>w || bh>h ||
       (bw==0)!=(bh==0) || flip<0 || flip>7 || out.size()>=256) return;
    Region r{x/w,y/h,bw/w,bh/h};
    if(flip&1) r.x=1-r.x;
    if(flip&2) r.y=1-r.y;
    if(flip&4) {std::swap(r.x,r.y);std::swap(r.w,r.h);}
    out.push_back(r);
}


inline Regions read(const NativeTags&t,bool canon=false){
    Regions out;
    auto n=t.af.size();
    if(!n)return out;
    auto word=[&](size_t k)->int{
        return t.little?t.af[k]+256*t.af[k+1]:t.af[k+1]+256*t.af[k];
    };
    if(!canon && n==8){
        if(word(4)||word(6))add(out,t.flip,word(0),word(2),word(4),word(6),0,0);
    }else if(!canon && n>=54 && t.af[7]==1){
        unsigned pos=!memcmp(t.af.data(),"0400",4)?62:!memcmp(t.af.data(),"0300",4)?42:0;
        if(!pos||n<pos+12)return out;
        double w=word(pos),h=word(pos+2),x=word(pos+4),y=word(pos+6);
        auto c=t.sensorCrop,i=t.inset;
        if(c[0]&&c[3]&&c[4]&&(w>c[3]+64||h>c[4]+64)){
            if(c[1]<w||c[2]<h||c[1]-w>128||c[2]-h>128||
               c[5]+c[3]>c[1]||c[6]+c[4]>c[2]||i[0]+i[2]>c[3]||i[1]+i[3]>c[4])return out;
            x+=(c[1]-w)/2-c[5]-i[0];y+=(c[2]-h)/2-c[6]-i[1];
            w=i[2];h=i[3];
        }
        if(word(pos+8)&&word(pos+10))add(out,t.flip,w,h,x,y,word(pos+8),word(pos+10));
    }else if(canon && n>=16 && size_t(word(0))==n){
        unsigned count=word(4),valid=word(6),mask=16+8*count;
        if(!count||valid>count||count>4096||mask+2*((count+15)/16)>n)return out;
        double w=word(12),h=word(14);
        for(unsigned j=0;j<valid && out.size()<256;j++){
            if(!(word(mask+2*(j/16)) & (1<<(j%16))))continue;
            unsigned k=16+2*j;
            int bw=word(k),bh=word(k+2*count);
            if(bw&&bh)add(out,t.flip,w,h,w/2+int16_t(word(k+4*count)),h/2-int16_t(word(k+6*count)),bw,bh);
        }
    }
    return out;
}
}
