#pragma once
// RawLens macOS • GPL-3.0-only
// Nikon HE and HE*. Bounded reader for the 14-bit, four-channel, 5H/1V profile.
// Offsets and lengths are untrusted. Unsupported profiles return false before
// reconstruction. A caller must discard the destination whenever false.
#include "DecodeBuffers.h"
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <dispatch/dispatch.h>
#include <memory>
#include <vector>
#include <arm_neon.h>

namespace banyan_he_detail {
using Byte=uint8_t;
using Sample=int32_t;
using U64=uint64_t;

inline unsigned u16(const Byte* p) { return (unsigned(p[0])<<8)+p[1]; }
inline unsigned u24(const Byte* p) { return (u16(p)<<8)+p[2]; }
inline unsigned u32(const Byte* p) { return (u24(p)<<8)+p[3]; }
inline U64 u64(const Byte* p) {
    U64 n;
    std::memcpy(&n,p,8);
    return __builtin_bswap64(n);
}

// Nikon MakerNote 0x0051, Nikon NEFCompression. Nikon ships two
// codestream rates with the same transform. Read the recording mode from
// the metadata, never from file size, pixel dimensions or the JPEG preview.
// Ref. https://exiftool.sourceforge.net/TagNames/Nikon.html
enum class Mode { unspecified, lossless, he, heStar, other };
inline Mode recordingMode(const Byte* data,size_t n) {
    if(!data || n!=24 || (std::memcmp(data,"0101",4) && std::memcmp(data,"0102",4)))
        return Mode::unspecified;
    switch(unsigned(data[10])|(unsigned(data[11])<<8)) {
    case 3:return Mode::lossless;
    case 13:return Mode::he;
    case 14:return Mode::heStar;
    default:return Mode::other;
    }
}
inline bool consistent(Mode mode,bool tico) {
    if(mode==Mode::unspecified)return true;
    if(tico)return mode==Mode::he || mode==Mode::heStar;
    return mode==Mode::lossless;
}

// All four sample widths share one code. In the bitstream the most
// significant plane arrives first. Use byte transposition for the common
// case of two planes or less, accumulating wider groups in base four.
struct Codes {
    U64 digits[256]{};
    U64 polarity[16][16]{};
    unsigned advance[16]{};
    uint32_t multiplier[16]{};
    Byte level[16][64]{};
    constexpr Codes() {
        for(int a=0;a<16;++a) {
            for(int b=0;b<16;++b){
                int n=0;
                for(int j=0;j<4;++j){
                    int mask=8>>j;
                    U64 digit=2*bool(a&mask)+bool(b&mask);
                    digits[16*a+b]+=digit<<(16*j);
                    if(a&mask){
                        if(b&(8>>n)) polarity[a][b]+=U64(65535)<<(16*j);
                        ++n;
                    }
                }
                advance[a]=n;
            }
            if(a) multiplier[a]=65536u+(65536u/((2u<<a)-1));
            // Above the floor, unary residuals alternate between
            // negative and positive until the floor is reached.
            for(int i=0;i<64;++i){
                int delta=(i&1) ? (-1-i)/2 : i/2;
                level[a][i]=(i<=2*a ? a+delta : i);
            }
        }
    }
};
inline constexpr Codes code{};

struct Packet {
    const Byte *run,*unary,*body,*sign,*stop;
    unsigned runBit=0, unaryBit=0, nibble=0, signBit=0;
    // This points at the two EOC bytes. A sign read may fetch one of
    // them as lookahead. The consumed bit count is bounded by stop.
    const Byte *limit;
    bool open(const Byte*& p,const Byte* end,unsigned flags,const Byte* eof) {
        if(end-p<7 || (p[0]&128)) return false;
        const U64 sizes=(U64(u24(p))<<32)|u32(p+3);
        unsigned streamSize=(sizes>>35)&1048575;
        unsigned lengthSize=(sizes>>15)&1048575;
        unsigned signSize=sizes&32767;
        p+=7;
        if(size_t(end-p)<flags+streamSize+lengthSize+signSize)return false;
        run=p;
        unary=run+flags;
        body=unary+lengthSize;
        sign=body+streamSize;
        stop=sign+signSize;
        p=stop;
        limit=eof;
        return true;
    }
    bool done() const {
        return (runBit+7)/8==unary-run && (unaryBit+7)/8==body-unary && (nibble+1)/2==sign-body &&
            (signBit+7)/8==stop-sign;
    }
    U64 window(const Byte *p) const {
        if(__builtin_expect(limit-p>=8,true)) return u64(p);
        U64 part=0;
        std::memcpy(&part,p,size_t(limit-p));
        return __builtin_bswap64(part);
    }
    // Full runs have a fixed trip count, so the compiler can overlap
    // table lookups with the next unary scan. A final short run must
    // read and update only the predictors owned by this band.
    template<unsigned fixed>
    bool lengths(Byte* predictor,int threshold,U64 zeros,unsigned used){
        unsigned consumed=0,validate=0;
        for(unsigned k=0;k<(fixed?fixed:used);++k){
            unsigned a=__builtin_clzll(zeros);
            unsigned prior=std::max(0,int(predictor[k])-threshold);
            unsigned value=code.level[prior][a]+threshold;
            validate|=value;
            predictor[k]=Byte(value);
            consumed+=a+1;
            zeros<<=(a+1)&63;
        }
        if(validate>15)return false;
        unaryBit+=consumed;
        return true;
    }
    bool expand(Sample* output, Byte* count, unsigned groups,int threshold) {
        // First consume the unary lengths. Each length is predicted
        // from the group above, clamped to this row's quantizer.
        for(unsigned base=0;base<groups;base+=8){
            Byte* predictor=count+base;
            unsigned used=std::min(8u,groups-base);
            bool repeat=run[runBit/8]&(128>>(runBit%8));
            ++runBit;
            if(__builtin_expect(repeat,false)) {
                for(unsigned k=0;k<used;k++)
                    predictor[k]=std::max(predictor[k],Byte(threshold));
                continue;
            }
            if(unaryBit>=8*(body-unary))return false;
            U64 zeros=~window(unary+unaryBit/8)<<(unaryBit%8);
            // Every unary length ends on zero. Prove all terminators
            // are present before doing the unchecked CLZ operations.
            if(unsigned(__builtin_popcountll(zeros))>=used) {
                if(used==8){
                    if(!lengths<8>(predictor,threshold,zeros,used))return false;
                } else if(!lengths<0>(predictor,threshold,zeros,used))return false;
            } else {
                for(unsigned k=0;k<used;++k){
                    if(unaryBit>=8*(body-unary))return false;
                    unsigned a=__builtin_clzll(~(window(unary+unaryBit/8)<<(unaryBit%8))|1ull);
                    unsigned prior=std::max(0,int(predictor[k])-threshold);
                    unsigned value=code.level[prior][a]+threshold;
                    if(value>15)return false;
                    predictor[k]=Byte(value);
                    unaryBit+=a+1;
                }
            }
        }
        for(unsigned i=0;i<groups;++i,output+=4){
            int planes=int(count[i])-threshold;
            if(__builtin_expect(!planes,false)){
                vst1q_s32(output,vdupq_n_s32(0));
                continue;
            }
            if(nibble+unsigned(planes)>2*(sign-body) || signBit>=8*(stop-sign))return false;
            U64 packed=(window(body+nibble/2)<<(4*(nibble%2)))>>(64-4*planes);
            nibble+=planes;
            // Zero extension makes the second lookup neutral for one
            // or two planes. Fold only the occupied portion of the
            // word to find the samples that have a sign bit.
            U64 lanes=code.digits[packed&255] | (code.digits[(packed>>8)&255]<<2);
            unsigned mask=unsigned(packed);
            if(__builtin_expect(planes>4,false)){
                mask|=unsigned(packed>>32);
                mask|=mask>>16;
                lanes|=code.digits[(packed>>16)&255]<<4;
                lanes|=code.digits[(packed>>24)&255]<<6;
                if(__builtin_expect(planes>8,false)){
                    lanes|=code.digits[(packed>>32)&255]<<8;
                    lanes|=code.digits[(packed>>40)&255]<<10;
                    lanes|=code.digits[(packed>>48)&255]<<12;
                    lanes|=code.digits[packed>>56]<<14;
                }
            }
            mask|=mask>>8;
            mask=(mask|(mask>>4))&15;
            unsigned signs=(u16(sign+signBit/8)>>(12-(signBit%8)))&15;
            signBit+=code.advance[mask];
            auto flip=vmovl_s16(vreinterpret_s16_u64(vcreate_u64(code.polarity[mask][signs])));
            auto magnitude=vmovl_u16(vcreate_u16(lanes))*code.multiplier[planes];
            auto scaled=vshlq_u32(magnitude,vdupq_n_s32(threshold-16));
            auto result=vreinterpretq_s32_u32(scaled);
            vst1q_s32(output,vshlq_n_s32((result^flip)-flip,4));
        }
        return true;
    }
};

// The two borders of the linear 5/3 wavelet use reflected neighbours.
inline void merge(Sample* dst,const Sample* approx,const Sample* detail,int size) {
    int pairs=size/2;
    int pair=0;
    for(;pair+4<pairs;pair+=4) {
        auto here=vld1q_s32(detail+pair);
        auto before=pair ? vld1q_s32(detail+pair-1) : vextq_s32(here,here,3);
        if(!pair) before=vsetq_lane_s32(here[0],before,0);
        auto after=vld1q_s32(detail+pair+1);
        auto base=vld1q_s32(approx+pair)-vrshrq_n_s32(before+here,2);
        auto next=vld1q_s32(approx+pair+1)-vrshrq_n_s32(here+after,2);
        auto offset=here+vhaddq_s32(base,next);
        const int32x4x2_t result={base,offset}; vst2q_s32(dst+2*pair,result);
    }
    auto even=[&](int i){
        int a=detail[std::max(i-1,0)],b=detail[std::min(i,pairs-1)];
        return approx[i]-((a+b+2)>>2);
    };
    for(;pair<pairs;++pair) {
        int left=even(pair),right=pair*2+2>=size ? left : even(pair+1);
        dst[2*pair]=left;
        dst[2*pair+1]=detail[pair]+((left+right)>>1);
    }
    if(size&1) dst[size-1]=even(pairs);
}

// Eight packets per precinct, one per vertical phase and channel.
// Y-high is sent without any wavelet transform. It therefore predicts
// both phases from the preceding row, using a shared band index.
struct Layout {
    struct Band {
        int width, groups, prediction;
        Byte gain, priority;
    };
    Band band[25];
    int groupCount=0, flags[8]{};
    static constexpr int start[8]={0,6,12,13,19,21,12,23};
    static constexpr int bands[8]={6,6,1,6,2,2,1,2};
    int w;
    bool init(int width,const Byte* weights){
        w=width;
        for(int packet=0;packet<8;++packet) {
            int n=bands[packet],length=width;
            for(int i=n-1;i>=0;--i) {
                int id=start[packet]+i;
                auto& b=band[id];
                if(packet!=6){
                    b.width=i ? length/2 : length;
                    b.groups=(b.width+3)/4;
                    b.prediction=groupCount;
                    groupCount+=b.groups;
                    b.gain=weights[2*id]; b.priority=weights[2*id+1];
                    if(b.gain>15 || b.priority>=25)return false;
                }
                flags[packet]+=(b.groups+7)/8;
                length-=b.width;
            }
            flags[packet]=(flags[packet]+7)/8;
        }
        return true;
    }
};

struct PlaneRow {
    int32_t *channel[4];
    PlaneRow(int32_t* head,int w):channel{head,head+w,head+2*w,head+3*w}{}
};
struct Scratch {
    std::unique_ptr<Sample[]> work;
    std::vector<Byte> memory;
    Scratch(const Layout& l):work(new Sample[3*l.w+64]),memory(l.groupCount){}
    bool row(const Byte* p,const Byte* limit,const Layout& l,int32_t* dst) {
        int q=p[3],r=p[4];
        const Byte *end=p+12+u24(p);
        p+=12;
        for(int k=0;k<8;++k){
            PlaneRow row(dst+(k/4)*4*l.w,l.w);
            Packet data;
            if(!data.open(p,end,l.flags[k],limit))return false;
            Sample* low=work.get();
            Sample* high=low+l.w+16;
            Sample* other=high+l.w+16;
            // A single band needs no inverse horizontal lifting. Groups
            // write four samples each, so keep padding in scratch.
            const bool direct=l.bands[k]==1 && l.w%4==0;
            if(direct)low=row.channel[k%4];
            int accum=0;
            for(int j=0;j<l.bands[k];++j){
                const auto& b=l.band[l.start[k]+j];
                int t=std::clamp(q-b.gain-(r>b.priority),0,15);
                if(!data.expand(j?high:low, memory.data()+b.prediction,b.groups,t))return false;
                accum+=b.width;
                if(j) {
                    merge(j+1==l.bands[k]?row.channel[k%4]:other,low,high,accum);
                    std::swap(low,other);
                }
            }
            if(l.bands[k]==1 && !direct) std::copy_n(low,l.w,row.channel[k%4]);
            if(!data.done()) return false;
        }
        return true;
    }
};
// Convert a pair of lines from the vertical wavelet domain to CFA planes.
// The low coefficients can be inverted independently in every strip. No
// previous strip's output, nor decoded halo packets, are needed here.
// Sixteen rolling plane lines and two additional G0 lines are sufficient
// to reconstruct each strip, including reflected image boundaries.
struct Rebuild {
    int w,h;
    Sample *stripes;
    uint16_t* image;
    std::unique_ptr<int32_t[]> scratch;

    Rebuild(int width,int height,Sample* data,uint16_t* out):
        w(width),h(height),stripes(data),image(out),scratch(new int32_t[18*w]){}
    int valid(int y) const { return std::clamp(y,0,h-1); }
    Sample* row(int y,int c) const { return stripes+(valid(y)*4+c)*w; }
    Sample* line(int y,int c) const { return scratch.get()+((valid(y)%4)*4+c)*w; }
    void invert(int y) {
        int pos=y&~1;
        for(int c:{0,1,3}){
            auto *a=row(pos,c),*b=row(pos+1,c),*prev=row(std::max(1,pos-1),c);
            auto *out=line(y,c==3?2:c);
            auto *next=row(std::min(pos+2,h-2),c),*detail=row(pos+3,c);
            int x=0;
            if(!(y&1) || y==h-1){
                for(;x+4<=w;x+=4){
                    auto high=vld1q_s32(b+x);
                    auto even=vld1q_s32(a+x)-vrshrq_n_s32(vld1q_s32(prev+x)+high,2);
                    vst1q_s32(out+x,y==h-1?even+high:even);
                }
            } else {
                for(;x+4<=w;x+=4){
                    auto high=vld1q_s32(b+x);
                    auto even=vld1q_s32(a+x)-vrshrq_n_s32(vld1q_s32(prev+x)+high,2);
                    auto right=vld1q_s32(next+x)-vrshrq_n_s32(vld1q_s32(detail+x)+high,2);
                    vst1q_s32(out+x,high+vhaddq_s32(even,right));
                }
            }
            for(;x<w;x++) {
                int even=a[x]-((prev[x]+b[x]+2)>>2);
                int right=y==h-1 ? even : next[x]-((b[x]+detail[x]+2)>>2);
                out[x]=(y&1)?b[x]+((even+right)>>1):even;
            }
        }
        auto *y0=line(y,0),*delta=row(y,2),*above=row(y-1,2);
        int x=0;
        for(;x+4<w;x+=4){
            auto sum=vld1q_s32(delta+x)+vld1q_s32(delta+x+1)+
                vld1q_s32(above+x)+vld1q_s32(above+x+1);
            vst1q_s32(y0+x,vld1q_s32(y0+x)-vshrq_n_s32(sum,3));
        }
        for(;x<w;x++){
            int r=std::min(x+1,w-1);
            y0[x]-=(delta[x]+delta[r]+above[x]+above[r])>>3;
        }
    }
    void greens(int y) {
        auto *l=line(y,0),*down=line(y+1,0),*detail=row(y,2);
        auto *cr=line(y,1),*redDown=line(y+1,1);
        auto *cb=line(y,2),*blueUp=line(y-1,2);
        auto *g0=scratch.get()+(16+y%2)*w;
        auto *g1=line(y,3);
        int x=0;
        auto one=[&](int x) {
            int r=std::min(x+1,w-1), a=std::max(x-1,0);
            int smooth=(l[x]+down[x]+l[a]+down[a])>>2;
            g0[x]=l[x]-((cr[x]+cr[r]+cb[x]+blueUp[x])>>3);
            g1[x]=smooth+detail[x]-((cb[x]+cb[a]+cr[x]+redDown[x])>>3);
        };
        one(x++);
        for(;x+4<w;x+=4){
            auto Y=vld1q_s32(l+x);
            auto smooth=Y+vld1q_s32(l+x-1)+vld1q_s32(down+x)+vld1q_s32(down+x-1);
            auto rb=vld1q_s32(cb+x)+vld1q_s32(cr+x);
            auto a=rb+vld1q_s32(blueUp+x)+vld1q_s32(cr+x+1);
            auto b=rb+vld1q_s32(redDown+x)+vld1q_s32(cb+x-1);
            vst1q_s32(g0+x,Y-vshrq_n_s32(a,3));
            vst1q_s32(g1+x,vld1q_s32(detail+x)+vshrq_n_s32(smooth,2)-vshrq_n_s32(b,3));
        }
        for(;x<w;x++)one(x);
    }

    // The curve is exactly representable with 32-bit integer arithmetic.
    // The two highest signed inputs map to 16383 and 16384 before
    // 14-bit saturation. Clamping the input at 32766 preserves the
    // saturated result and saves a min on each output vector. The
    // largest product, 49,279 × 84,429 + 32,768, fits in uint32_t.
    static uint16x4_t quantize(int32x4_t v) {
        auto d=vmaxq_s32(vdupq_n_s32(-32768),vminq_s32(vdupq_n_s32(32766),v))+16513;
        auto m=vreinterpretq_u32_s32(d);
        auto p=vrshrq_n_u32(m*84429u,16);
        auto t=vbslq_u32(vcgtq_s32(d,vdupq_n_s32(0)),p,m);
        auto magnitude=vreinterpretq_s32_u32(vrshrq_n_u32(t*t,16));
        auto signedValue=vbslq_s32(vcltq_s32(d,vdupq_n_s32(0)),-magnitude,magnitude);
        return vqrshrun_n_s32(signedValue+4032,2);
    }
    void emit(int y) {
        auto *a=scratch.get()+(16+y%2)*w,*b=line(y,3);
        auto *below=scratch.get()+(16+valid(y+1)%2)*w,*above=line(y-1,3);
        auto *cr=line(y,1),*cb=line(y,2);
        auto *top=image+4*w*y,*bottom=top+2*w;
        int x=0;
        auto one=[&](int x){
            auto pack=[](int v){return vget_lane_u16(quantize(vdupq_n_s32(v)),0);};
            int center=a[x]+b[x];
            int red=cr[x]+((center+above[x]+a[std::max(0,x-1)])>>2);
            int blue=cb[x]+((center+below[x]+b[std::min(w-1,x+1)])>>2);
            top[2*x]=pack(red);top[2*x+1]=pack(a[x]);
            bottom[2*x]=pack(b[x]);bottom[2*x+1]=pack(blue);
        };
        one(x++);
        for(;x+4<w;x+=4) {
            auto g0=vld1q_s32(a+x),g1=vld1q_s32(b+x);
            auto red=vld1q_s32(cr+x)+vshrq_n_s32(g0+g1+vld1q_s32(above+x)+vld1q_s32(a+x-1),2);
            auto blue=vld1q_s32(cb+x)+vshrq_n_s32(g0+g1+vld1q_s32(below+x)+vld1q_s32(b+x+1),2);
            const uint16x4x2_t upper={quantize(red),quantize(g0)},lower={quantize(g1),quantize(blue)};
            vst2_u16(top+2*x,upper);
            vst2_u16(bottom+2*x,lower);
        }
        for(;x<w;x++)one(x);
    }
    void range(int start,int end) {
        int first=std::max(start-1,0);
        for(int y=std::max(start-2,0);y<first;++y) invert(y);
        invert(first);
        for(int y=first;y<=std::min(end,h-1);++y) {
            if(y+1<h) invert(y+1);
            greens(y);
            if(y>start) emit(y-1);
        }
        if(end==h) emit(h-1);
    }
};

template<class F>
bool parallel(size_t count,const std::atomic<int>* cancel,F f){
    std::atomic<bool> ok{true};
    auto block=[&](size_t i) noexcept{
        if(!ok.load(std::memory_order_relaxed))return;
        try{
            if((cancel && cancel->load(std::memory_order_relaxed)) || !f(int(i)))
                ok.store(false);
        } catch(...) {ok.store(false);}
    };
    dispatch_apply_f(count,DISPATCH_APPLY_AUTO,&block,[](void* thunk,size_t i){
        (*static_cast<decltype(block)*>(thunk))(i);
    });
    return ok.load() && !(cancel && cancel->load(std::memory_order_relaxed));
}
} // namespace

inline bool banyanHE(const unsigned char *payload,size_t bytes,unsigned short *dst,
              unsigned width,unsigned height,const std::atomic<int>* cancel) {
    using namespace banyan_he_detail;
    if(!payload || !dst || bytes<157 || bytes>512*1024*1024 ||
       width<256 || width>12288 || height<4 || height>10000 ||
       (width&1) || (height&3) || size_t(width)*height>64000000 ||
       (cancel && cancel->load(std::memory_order_relaxed)))return false;
    // These 14-bit HE and HE* profiles use eight packets per precinct with
    // vertical prediction and significance maps. The extension bytes include
    // the transfer constants and CFA transform. Reject mismatches.
    static constexpr uint8_t cap[]={0xff,0x10,0xff,0x50,0,34};
    static constexpr uint8_t pih[]={0,0,0,16,4,4,8,18,0x44,0x10,0x51,0x14,
        0x50,0x88,0x70,0x83,0xf0,0x15,0x23,0xd1,0x49,0xcd,0x3f,0x7f,7,
        0xff,0x13,0,14,14,17,0x51,14,17,0x51,14,17,0,14,17,0x51,0xff,0x14,0,52};
    if(std::memcmp(payload,cap,sizeof cap) || std::memcmp(payload+6,"CONTACT_INTOPIX_",16) ||
       u16(payload+22)!=0xefc0 || u32(payload+38)!=0xff120027 ||
       u32(payload+42)!=bytes || u32(payload+46)!=0 ||
       u16(payload+50)!=width || u16(payload+52)!=height ||
       std::memcmp(payload+54,pih,sizeof pih) || u16(payload+bytes-2)!=0xff11)return false;
    for(int i=24;i<38;++i) if(payload[i])return false;
    int w=int(width)/2,h=int(height)/2;
    Layout l;
    if(!l.init(w,payload+99))return false;
    try {
        std::vector<const Byte*> entries(h/2);
        const Byte *p=payload+149,*eof=payload+bytes-2;
        for(int i=0;i<h/2;i++){
            if(i%16==0){
                if(eof-p<6 || u32(p)!=0xff200004 || u16(p+4)!=unsigned(i/16))return false;
                p+=6;
            }
            if(eof-p<12 || u32(p+5)!=0xffffffff || u16(p+9)!=65535 ||
               p[11]!=0xc0 || p[4]>25 || p[3]>31)return false;
            unsigned span=u24(p)+12;
            if(size_t(eof-p)<span)return false;
            entries[i]=p;
            p+=span;
        }
        if(p!=eof)return false;
        auto slices=decodeBuffers::Stripes::take(size_t(width)*height);
        int n=(h+31)/32;
        if(!parallel(n,cancel,[&](int i){
            Scratch codec(l);
            for(int j=16*i;j<std::min(h/2,16*i+16);++j){
                if(cancel && cancel->load(std::memory_order_relaxed))return false;
                if(!codec.row(entries[j],eof,l,slices.get()+j*8*w))return false;
            }
            return true;
        }))return false;
        return parallel(n,cancel,[&](int i){
            Rebuild task(w,h,slices.get(),dst);
            task.range(i*32,std::min(h,i*32+32));
            return true;
        });
    }catch(...){return false;}
}
