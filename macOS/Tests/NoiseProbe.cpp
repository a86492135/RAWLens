// RawLens for macOS, GPL-3.0-only.
// Read-only field estimate of Var(X) = read2 + shot*X, before white balance.
// X = (DN-black)/(white-black). No source paths or image pixels are printed.
// Use homogeneous sets of full-resolution, lossless 14-bit Sony ILCE-1M2 ARW.
// Take the median shot/ISO across four phases, then across frames. Natural
// images can bias the slope. Signed intercepts are diagnostic only, not a
// read noise calibration (which needs controlled dark and flat fields).
// Starting in macOS/, after compile.sh:
// clang++ -std=c++17 -O3 -DUSE_JPEG -DUSE_ZLIB -DUSE_X3FTOOLS -DRAWLENS_MAC_DECODERS -I../third_party/LibRaw-202611 Tests/NoiseProbe.cpp .build/libraw/libraw.a -lz -o /tmp/NoiseProbe
// /tmp/NoiseProbe /path/to/photos/*.ARW
#include "../ParallelRaw.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace {
struct Patch { double level, spread, noise; };
using Samples=std::vector<Patch>;
struct Point { double level,noise; };

double median(std::vector<double> x) {
    const size_t mid=x.size()/2;
    std::nth_element(x.begin(), x.begin()+mid, x.end());
    return x.size()%2 ? x[mid] : .5*(x[mid]+*std::max_element(x.begin(),x.begin()+mid));
}

// 32x32 pixels, one CFA phase at a time. For independent equal-variance
// noise the diagonal Haar residual (a-b-c+d)/2 has the original variance
// and rejects a planar signal. Rank patches on the much coarser low-pass
// subband, *not* on the noise estimate, to avoid selecting low residuals.
bool sample(const unsigned short *p,int pitch, double black,double scale,Patch &patch) {
    double sum=0,sum2=0,total=0;
    for(int y=0;y<32;y+=4) for(int x=0;x<32;x+=4) {
        const auto *q=p+y*pitch+x;
        const double a=q[0],b=q[2],c=q[2*pitch],d=q[2*pitch+2];
        if(std::max({a,b,c,d}) >= black+scale*.97 || std::min({a,b,c,d})<=0)return false;
        const double avg=(a+b+c+d)*.25-black;
        const double detail=(a-b-c+d)*.5;
        sum+=avg;sum2+=avg*avg;total+=detail*detail;
    }
    const double mean=sum/(64*scale);
    if(mean<.00015||mean>.70)return false;
    patch={mean,(sum2-sum*sum/64)/(63*scale*scale),total/(64*scale*scale)};
    return true;
}

bool estimate(ParallelRaw &raw,int index) {
    const auto &d=raw.imgdata;
    const auto &s=d.sizes;
    const auto &color=d.color;
    if(std::strcmp(d.idata.model,"ILCE-1M2") || d.other.iso_speed<=0 ||
       color.raw_bps!=14 || std::strcmp(raw.unpack_function_name(),"sony_ljpeg_load_raw()") ||
       !d.rawdata.raw_image || color.maximum!=16383 || color.black!=512 ||
       color.cblack[4] || color.cblack[5] || s.width!=8660 || s.height!=5784 ||
       s.left_margin+s.width>s.raw_width || s.top_margin+s.height>s.raw_height ||
       s.raw_pitch%2 || s.raw_pitch<2*s.raw_width || !d.idata.filters || d.idata.filters==9)return false;
    const int pitch=s.raw_pitch/2;
    const auto *active=d.rawdata.raw_image+s.top_margin*pitch+s.left_margin;
    const double scale=color.maximum-color.black;
    int phases=0;
    for(int k=0;k<4;k++){
        const int phase=raw.COLOR(k/2,k%2);
        if(phase<0||phase>3||color.cblack[phase]!=0)continue;
        Samples bins[40];
        for(int y=32+k/2;y+32<s.height-32;y+=66)
          for(int x=32+k%2;x+32<s.width-32;x+=66) {
            Patch p;
            if(sample(active+y*pitch+x,pitch,color.black,scale,p)){
                const int b=std::clamp(int(std::floor(-std::log2(p.level)*3)),0,39);
                bins[b].push_back(p);
            }
          }
        std::vector<Point> points;
        for(auto &set:bins) {
            if(set.size()<60)continue;
            const int keep=int(set.size()/3);
            std::nth_element(set.begin(),set.begin()+keep,set.end(),
                             [](Patch a,Patch b){return a.spread<b.spread;});
            std::vector<double> signal,noise;
            for(int i=0;i<keep;i++){
                signal.push_back(set[i].level);
                noise.push_back(set[i].noise);
            }
            // Median of chi-squared(64)/64 is approximately 0.9896.
            points.push_back({median(signal),median(noise)/.9896});
        }
        if(points.size()<6 || points.front().level<4*points.back().level)continue;
        // A Theil–Sen slope across well separated signal bins resists
        // high-frequency texture in individual bins and flat-field defects.
        std::vector<double> slopes,intercepts;
        for(auto a:points)for(auto b:points)if(a.level>2*b.level)
            slopes.push_back((a.noise-b.noise)/(a.level-b.level));
        if(slopes.empty())continue;
        const double shot=median(slopes);
        for(auto p:points)intercepts.push_back(p.noise-shot*p.level);
        const double read2=median(intercepts);
        std::printf("%d,%.0f,%d,%zu,%.7g,%.7g,%.7g,%.7g\n",index,d.other.iso_speed,phase,
                    points.size(),points.back().level,points.front().level,shot,read2);
        phases++;
    }
    return phases>0;
}
}
int main(int argc,char **argv) {
    if(argc<2)return 2;
    std::puts("frame,iso,phase,bins,min_x,max_x,shot,read2");
    int valid=0;
    for(int i=1;i<argc;i++) {
        auto raw=std::make_unique<ParallelRaw>();
        if(!raw->open_file(argv[i]) && !raw->unpack() && estimate(*raw,i))valid++;
        else std::fprintf(stderr,"#%d: unreadable, unsupported or insufficient signal range\n",i);
        std::fflush(stdout);
    }
    return valid==argc-1 ? 0:1;
}
