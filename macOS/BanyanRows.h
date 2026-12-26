// Banyan·榕 — fixed-size CFA rows, GPL-3.0-only.
#pragma once
#include "BanyanDNG.h"
#include <atomic>
#include <cstring>
#include <dispatch/dispatch.h>
#include <memory>

namespace banyan::rows {
enum class Layout { none, fuji14, nikon14, nikon12, pana14, pana12, sonyDelta,
                    packed12, packed14, words };
enum class Result { unsupported, complete, cancelled, truncated };
struct Format {
    Layout layout=Layout::none;
    unsigned rowBytes=0;
};

// LibRaw has already selected the loader using EXIF, camera overrides and
// storage geometry. Never select a kernel solely from a suffix or make.
inline Format identify(const char* loader,const libraw_data_t& d,const libraw_internal_data_t& state){
    const auto& s=d.sizes;
    const auto& u=state.unpacker_data;
    const unsigned w=s.raw_width,h=s.raw_height;
    if(!loader || !w || !h || !d.idata.filters || d.idata.dng_version ||
       d.idata.raw_count!=1 || d.rawparams.shot_select || !d.rawdata.raw_image ||
       d.rawdata.raw_alloc!=d.rawdata.raw_image || s.raw_pitch!=w*2u)return {};
    auto is=[&](const char* name){return !std::strcmp(loader,name);};
    auto maker=d.idata.maker_index;
    if(is("sony_arw2_load_raw()") && maker==LIBRAW_CAMERAMAKER_Sony && w%32==0 &&
       u.order==0x4949 && s.height==h && !(d.rawparams.specials&LIBRAW_RAWSPECIAL_SONYARW2_ALLFLAGS))
        return {Layout::sonyDelta,w};
    if(is("fuji_14bit_load_raw()") && maker==LIBRAW_CAMERAMAKER_Fujifilm && w%16==0)
        return {Layout::fuji14,w*7/4};
    if(is("nikon_14bit_load_raw()") && maker==LIBRAW_CAMERAMAKER_Nikon && w%4==0)
        return {Layout::nikon14,(w*7/4+15u)&~15u};
    if(is("nikon_load_padded_packed_raw()") && maker==LIBRAW_CAMERAMAKER_Nikon && w%2==0){
        unsigned stride=(w*3/2+15u)&~15u;
        if(stride>=2000 && stride<=64000)return {Layout::nikon12,stride};
    }
    if(is("panasonicC7_load_raw()") && u.pana_encoding==7 && h%16==0){
        if(u.pana_bpp==14 && w%9==0)return {Layout::pana14,w/9*16};
        if(u.pana_bpp==12 && w%10==0)return {Layout::pana12,w/10*16};
    }
    if(is("packed_load_raw()") && u.load_flags==0){
        if(u.tiff_bps==12 && w%2==0)return {Layout::packed12,w*3/2};
        if(u.tiff_bps==14 && w%4==0)return {Layout::packed14,w*7/4};
    }
    if(is("unpacked_load_raw()") && (u.order==0x4949 || u.order==0x4d4d) &&
       u.load_flags<=4 && d.color.maximum>0 && d.color.maximum<=65535)
        return {Layout::words,w*2};
    return {};
}

// 56 bits are four consecutive little-endian 14-bit samples. Never load
// an eighth byte from the final group (it may end on a page boundary).
inline void little14(const uint8_t *src,uint16_t *dst){
    uint64_t v=0;std::memcpy(&v,src,7);
    for(unsigned i=0;i<4;i++)dst[i]=uint16_t((v>>(14*i))&0x3fff);
}
inline void little12(const uint8_t *src,uint16_t *dst){
    dst[0]=src[0]|((src[1]&15u)<<8);
    dst[1]=(src[1]>>4)|(src[2]<<4);
}

// Each ARW2 group stores two anchors and fourteen 7-bit residuals. Decode
// the two parity planes into interleaved CFA positions, applying the
// camera's tone expansion table only once.
inline bool sony16(const uint8_t *src,uint16_t *dst,const uint16_t *curve){
    uint32_t header;std::memcpy(&header,src,4);
    unsigned hi=header&2047,lo=(header>>11)&2047;
    unsigned peak=(header>>22)&15,trough=(header>>26)&15;
    if(hi<lo || peak==trough)return false;
    unsigned span=hi-lo;
    unsigned shift=(span>=128)+(span>=256)+(span>=512)+(span>=1024);
    unsigned pos=30;
    for(unsigned i=0;i<16;i++){
        unsigned sample;
        if(i==peak)sample=hi;
        else if(i==trough)sample=lo;
        else{
            const unsigned index=pos>>3;
            unsigned bits=src[index];
            if(index<15)bits|=unsigned(src[index+1])<<8;
            sample=std::min(2047u,lo+(((bits>>(pos&7))&127)<<shift));
            pos+=7;
        }
        dst[2*i]=curve[2*sample];
    }
    return true;
}

inline bool unpack(Layout layout,const uint8_t *src,uint16_t *out,unsigned width,
                   const uint16_t *curve){
    switch(layout){
        case Layout::sonyDelta:
            for(unsigned x=0;x<width;x+=32)
                if(!sony16(src+x,out+x,curve)||!sony16(src+x+16,out+x+1,curve))return false;
            break;
        case Layout::fuji14:
            for(unsigned x=0;x<width;x+=16,src+=28){
                uint8_t msb[28];
                for(unsigned j=0;j<28;j++)msb[j]=src[j^3u];
                dng::unpackRow<14>(msb,out+x,16);
            }
            break;
        case Layout::nikon14:
            for(unsigned x=0;x<width;x+=4,src+=7)little14(src,out+x);
            break;
        case Layout::nikon12:
            for(unsigned x=0;x<width;x+=2,src+=3)little12(src,out+x);
            break;
        case Layout::pana14:
            for(unsigned x=0;x<width;x+=9,src+=16){
                little14(src,out+x);little14(src+7,out+x+4);
                out[x+8]=src[14]|((src[15]&63u)<<8);
            }
            break;
        case Layout::pana12:
            for(unsigned x=0;x<width;x+=10,src+=16)
                for(unsigned i=0;i<5;i++)little12(src+i*3,out+x+i*2);
            break;
        case Layout::packed12:dng::unpackRow<12>(src,out,width);break;
        case Layout::packed14:dng::unpackRow<14>(src,out,width);break;
        default:return false;
    }
    return true;
}

// Fetch a bounded slab at a time on the calling thread. Workers see a
// read-only slab, have disjoint destinations and never seek a shared file.
template<class Read,class Stop>
Result decode(Format format, Read read, Stop stop, int64_t size,int64_t start,
              libraw_data_t& d,const libraw_internal_data_t& state){
    const auto& s=d.sizes;
    const auto& u=state.unpacker_data;
    const unsigned w=s.raw_width,h=s.raw_height,stride=format.rowBytes;
    const uint64_t length=uint64_t(stride)*h;
    if(!stride || !w || !h || start<0 || size<=start || start!=u.data_offset ||
       format.layout==Layout::none || !d.rawdata.raw_image || s.raw_pitch!=2*w ||
       (u.data_size>0 && uint64_t(u.data_size)!=length))return Result::unsupported;
    if(length>uint64_t(size-start))return Result::truncated;
    const bool direct=format.layout==Layout::words;
    unsigned bits=1;
    if(direct)while(bits<16 && (1u<<bits)<d.color.maximum)++bits;
    const unsigned block=std::clamp(2097152u/stride,1u,128u);
    std::unique_ptr<uint8_t[]> scratch(direct?nullptr:new uint8_t[block*stride]);
    std::atomic<bool> valid{true};
    for(unsigned y=0;y<h;y+=block){
        if(stop(y,h))return Result::cancelled;
        const unsigned count=std::min(block,h-y);
        auto dst=d.rawdata.raw_image+size_t(y)*w;
        void *buffer=direct?static_cast<void*>(dst):static_cast<void*>(scratch.get());
        if(!read(start+int64_t(y)*stride,buffer,count*stride))return Result::truncated;
        if(direct && u.order==0x4949 && !u.load_flags && bits==16)continue;
        auto run=[&](size_t i) noexcept {
            auto out=dst+i*w;
            if(direct){
                unsigned maxValue=0;
                for(unsigned j=0;j<w;j++){
                    unsigned sample=out[j];
                    if(u.order==0x4d4d)sample=__builtin_bswap16(sample);
                    out[j]=uint16_t(sample>>u.load_flags);
                    maxValue|=out[j];
                }
                // Preserve the compatibility decoder's precise active-area
                // checks if optical-black or active pixels exceed its limit.
                if(maxValue>>bits)valid.store(false,std::memory_order_relaxed);
            }else if(!unpack(format.layout,scratch.get()+i*stride,out,w,d.color.curve)){
                valid.store(false,std::memory_order_relaxed);
            }
        };
        if(count*w<65536)for(unsigned i=0;i<count;i++)run(i);
        else dispatch_apply_f(count,DISPATCH_APPLY_AUTO,&run,[](void* p,size_t i){
            (*static_cast<decltype(run)*>(p))(i);
        });
        if(!valid.load())return Result::unsupported;
    }
    return Result::complete;
}
} // namespace banyan::rows
