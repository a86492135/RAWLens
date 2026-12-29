// RawLens for Windows, adapted from macOS • GPL-3.0-only
// Independent lossless 14-bit Nikon F0 reader. TIFF layout is checked by NativePlane.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include "BanyanPort.h"
#include <memory>
#if defined(__aarch64__) && !defined(_WIN32) && !defined(BANYAN_SCALAR)
#include <arm_neon.h>
#endif

namespace banyan::nikon {
enum class Result { unsupported, complete, cancelled, truncated };

// Canonical lengths and magnitude widths for the NEF 14-bit lossless table.
// A 9-bit prefix contains the code and the sign bit (if present). Upper
// bits of each entry remove the prefix and sign-extend the residual at once.
struct Table {
    uint32_t values[512]{};
    constexpr Table(){
        constexpr unsigned counts[]={0,1,4,2,2,3,1,2};
        constexpr unsigned widths[]={7,6,8,5,9,4,10,3,11,12,2,0,1,13,14};
        unsigned code=0,index=0;
        for(unsigned n=1;n<=8;n++){
            code*=2;
            for(unsigned j=0;j<counts[n-1];j++,code++){
                unsigned width=widths[index++],span=1u<<(9-n);
                for(unsigned k=0;k<span;k++){
                    unsigned bias=(code<<width)+(k<span/2 ? (1u<<width)-1 : 0);
                    values[code*span+k]=(bias<<5)|(n+width);
                }
            }
        }
    }
};
inline constexpr Table table{};
constexpr unsigned minBits=6,maxBits=22,lookahead=1024;
constexpr unsigned chunk=32768,workers=64;
constexpr unsigned stride=(chunk+lookahead)*8/minBits+1;
static_assert([]{
    for(auto e:table.values)if((e&31)<minBits || (e&31)>maxBits)return false;
    return true;
}());

// Read-only buffer has a 4-byte guard. The longest residual including its
// prefix is 22 bits, so this word is sufficient even at a 7-bit offset.
inline uint32_t peek(const uint8_t* src,unsigned bit) noexcept {
    uint32_t v;std::memcpy(&v,src+(bit>>3),4);
#if BANYAN_LE
    v=banyan::port::swap32(v);
#endif
    return v<<(bit&7);
}

// The camera emits a continuous stream with no row restart markers. The
// next code boundary must be one of the first 22 positions. Propagate ALL
// candidates until only one distinct position remains. A split is exact
// or rejected; finding a plausible sequence of pixels is never sufficient.
inline unsigned boundary(const uint8_t* src) noexcept {
    unsigned candidates=(1u<<maxBits)-1;
    for(unsigned i=0;i<8*lookahead-maxBits;i++){
        if(candidates && !(candidates&(candidates-1)))return i+banyan::port::trailing(candidates);
        if(candidates&1u)candidates|=1u<<(table.values[peek(src,i)>>23]&31);
        candidates>>=1;
    }
    return 0;
}

inline uint16_t residual(const uint8_t* src,unsigned& bit) noexcept {
    unsigned v=peek(src,bit),e=table.values[v>>23],width=e&31;
    bit+=width;
    return uint16_t((v>>(32-width))-(e>>5));
}

template<class Work>
inline void parallel(unsigned count,Work work){
    banyan::port::parallel(count,[&](size_t i){work(unsigned(i));});
}

// Each of the two CFA columns accumulates the residual two samples back.
// Initial predictors for each row have already been reconstructed vertically.
inline bool horizontal(uint16_t* row,unsigned width) noexcept {
    unsigned x=2,high=row[0]|row[1];
#if defined(__aarch64__) && !defined(_WIN32) && !defined(BANYAN_SCALAR)
    auto zero=vdupq_n_u16(0);
    auto prev=vsetq_lane_u16(row[1],vsetq_lane_u16(row[0],zero,6),7);
    auto mask=zero;
    for(;x+8<=width;x+=8){
        auto v=vld1q_u16(row+x);
        v=vaddq_u16(v,vextq_u16(zero,v,6));
        v=vaddq_u16(v,vextq_u16(zero,v,4));
        prev=vaddq_u16(v,vreinterpretq_u16_u32(vdupq_laneq_u32(vreinterpretq_u32_u16(prev),3)));
        vst1q_u16(row+x,prev);
        mask=vorrq_u16(mask,prev);
    }
    high|=vmaxvq_u16(mask);
#endif
    for(;x<width;x++){
        row[x]=uint16_t(row[x]+row[x-2]);
        high|=row[x];
    }
    return high<16384;
}

template<class Read,class Stop>
Result decode(Read read,Stop stop,int64_t size,int64_t start,int64_t encodedBytes,
              int64_t predictors,uint16_t *out,unsigned w,unsigned h){
    if(!out || w<2 || w%2 || !h || w>16384 || h>16384 ||
       start<10 || predictors<=0 || predictors>start-10 || encodedBytes<=0)
        return Result::unsupported;
    const uint64_t total=uint64_t(w)*h;
    if(uint64_t(encodedBytes)<(total*minBits+7)/8 || uint64_t(encodedBytes)>(total*maxBits+7)/8)
        return Result::unsupported;
    if(size<start || encodedBytes>size-start)return Result::truncated;
    uint8_t hdr[10];
    if(!read(predictors,hdr,sizeof hdr))return Result::truncated;
    if(hdr[0]!=0x46 || hdr[1]!=0x30)return Result::unsupported;
    uint16_t seeds[4];
    for(unsigned i=0;i<4;i++){
        seeds[i]=hdr[2+2*i]|unsigned(hdr[3+2*i])<<8;
        if(seeds[i]>=16384)return Result::unsupported;
    }

    // Approximately 7.6 MiB for the slab and residuals combined. Each worker writes into its
    // own residual range; only the caller ever touches the input datastream.
    std::unique_ptr<uint8_t[]> input(new uint8_t[(workers+1)*chunk+lookahead+4]);
    std::unique_ptr<uint16_t[]> scratch(new uint16_t[workers*stride]);
    uint64_t written=0;
    unsigned spill=0;
    for(int64_t offset=0;offset<encodedBytes;){
        if(stop(written/w,2u*h))return Result::cancelled;
        const auto left=encodedBytes-offset;
        const unsigned blocks=unsigned(std::min<int64_t>(workers,std::max<int64_t>(0,left-lookahead)/chunk));
        const bool tail=left<(workers+1)*chunk+lookahead;
        const unsigned bytes=tail ? unsigned(left) : blocks*chunk+lookahead;
        if(!read(start+offset,input.get(),bytes))return Result::truncated;
        std::memset(input.get()+bytes,0,4);
        unsigned cuts[workers+1]={spill},length[workers]={};
        parallel(blocks,[&](unsigned i) noexcept {
            cuts[i+1]=boundary(input.get()+(i+1)*chunk);
        });
        for(unsigned i=1;i<=blocks;i++)if(!cuts[i])return Result::unsupported;
        // Interleave independent streams to hide the latency of lookups
        // whose offsets depend on the previously decoded residual.
        static constexpr unsigned lanes=4;
        parallel((blocks+lanes-1)/lanes,[&](unsigned k) noexcept {
            const unsigned first=lanes*k;
            const unsigned count=std::min(lanes,blocks-first);
            unsigned pos[lanes],end[lanes],n=0;
            auto src=input.get()+first*chunk;
            auto dst=scratch.get()+first*stride;
            for(unsigned j=0;j<count;j++){
                pos[j]=cuts[first+j];
                end[j]=chunk*8+cuts[first+j+1];
            }
            if(count==lanes){
                for(;;){
                    bool active=true;
                    for(unsigned j=0;j<lanes;j++)active&=pos[j]<end[j];
                    if(!active)break;
                    for(unsigned j=0;j<lanes;j++)dst[n+j*stride]=residual(src+j*chunk,pos[j]);
                    n++;
                }
            }
            for(unsigned j=0;j<count;j++){
                unsigned m=n;
                while(pos[j]<end[j]){
                    dst[j*stride+m]=residual(src+j*chunk,pos[j]);
                    m++;
                }
                length[first+j]=pos[j]==end[j] ? m : 0;
            }
        });
        for(unsigned i=0;i<blocks;i++){
            if(!length[i] || written+length[i]>total)return Result::unsupported;
            std::memcpy(out+written,scratch.get()+i*stride,length[i]*2);
            written+=length[i];
        }
        spill=cuts[blocks];
        offset+=int64_t(blocks)*chunk;
        if(tail){
            auto src=input.get()+blocks*chunk;
            unsigned pos=spill,bits=(bytes-blocks*chunk)*8;
            while(written<total && pos<bits)out[written++]=residual(src,pos);
            if(pos>bits || written<total)return Result::truncated;
            if(bits-pos>=8)return Result::unsupported;
            break;
        }
    }
    if(written!=total)return Result::unsupported;
    for(unsigned y=0;y<h;y++){
        auto row=out+size_t(y)*w;
        auto pred=seeds+2*(y&1);
        for(unsigned x=0;x<2;x++)row[x]=pred[x]=uint16_t(pred[x]+row[x]);
    }
    constexpr unsigned stripes=32;
    bool valid[stripes]{};
    for(unsigned base=0;base<h;base+=1024){
        if(stop(h+base,2u*h))return Result::cancelled;
        const unsigned count=std::min(h-base,1024u);
        parallel(stripes,[&](unsigned i) noexcept {
            bool ok=true;
            for(unsigned j=i*count/stripes;j<(i+1)*count/stripes;j++)
                ok&=horizontal(out+size_t(base+j)*w,w);
            valid[i]=ok;
        });
        for(bool ok:valid)if(!ok)return Result::unsupported;
    }
    return Result::complete;
}
}
