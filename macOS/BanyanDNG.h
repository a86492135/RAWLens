// RawLens macOS, GPL-3.0-only.
#pragma once
#include "libraw/libraw.h"
#include <algorithm>
#include <climits>
#include <cstdint>
#include <vector>

namespace banyan::dng {
enum class Result { unsupported, complete, cancelled };

// TIFF packed integers are MSB first in either byte order. Each scanline
// restarts at a byte boundary. Decode groups directly and handle a final
// partial group without looking into padding or the next row.
template<unsigned bits>
inline void unpackRow(const uint8_t *src, uint16_t *dst, unsigned width) {
    static_assert(bits == 12 || bits == 14);
    if constexpr(bits == 12) {
        while(width >= 2) {
            dst[0]=(src[0]<<4) | (src[1]>>4);
            dst[1]=((src[1]&15)<<8) | src[2];
            src+=3;dst+=2;width-=2;
        }
    } else {
        while(width >= 4) {
            dst[0]=(src[0]<<6) | (src[1]>>2);
            dst[1]=((src[1]&3)<<12) | (src[2]<<4) | (src[3]>>4);
            dst[2]=((src[3]&15)<<10) | (src[4]<<2) | (src[5]>>6);
            dst[3]=((src[5]&63)<<8) | src[6];
            src+=7;dst+=4;width-=4;
        }
    }
    unsigned value=0,available=0;
    while(width) {
        while(available<bits) {value=(value<<8)|*src++;available+=8;}
        available-=bits;
        *dst++=(value>>available)&((1u<<bits)-1);
        --width;
    }
}

// Match packed_dng_load_raw's sequential input contract. Check every strip
// before writing any pixels. Other layouts stay with the compatibility path.
inline bool contiguous(const tiff_ifd_t &t, unsigned height, uint64_t rowBytes) {
    if(t.rows_per_strip<=0 || t.offset<=0 || t.bytes<=0)return false;
    const unsigned rows=unsigned(t.rows_per_strip);
    const unsigned strips=1+(height-1)/rows;
    if(strips==1)
        return !t.strip_offsets_count && !t.strip_byte_counts_count &&
               uint64_t(t.bytes)==height*rowBytes;
    if(strips>=16384 || t.strip_offsets_count!=int(strips) ||
       t.strip_byte_counts_count!=int(strips) || !t.strip_offsets || !t.strip_byte_counts ||
       t.bytes!=t.strip_byte_counts[0])return false;
    for(unsigned i=0;i<strips;++i) {
        const unsigned row=i*rows;
        if(t.strip_offsets[i]<=0 || t.strip_byte_counts[i]<=0 ||
           uint64_t(t.strip_offsets[i])!=uint64_t(t.offset)+row*rowBytes ||
           uint64_t(t.strip_byte_counts[i])!=std::min(rows,height-row)*rowBytes)return false;
    }
    return true;
}

// Called only from packed_dng_load_raw after LibRaw's tiled-image branch.
// LibRaw owns metadata, allocation, black-level handling, and postprocessing.
// A failed read can leave partial rows: caller rewinds and decodes from scratch.
template<class Read,class Stop>
Result decode(Read read,Stop stop,INT64 size,INT64 start,libraw_data_t &data,
              const libraw_internal_data_t &state,const tiff_ifd_t (&dirs)[LIBRAW_IFD_MAXCOUNT]) {
    const auto &u=state.unpacker_data;
    const auto &s=data.sizes;
    const unsigned width=s.raw_width,height=s.raw_height,bits=u.tiff_bps;
    auto *pixels=data.rawdata.raw_image;
    const unsigned idx=(u.dng_frames[0]>>8)&255;
    if(!pixels || !width || !height || s.raw_pitch!=width*2u ||
       !data.idata.dng_version || !data.idata.filters || data.idata.raw_count!=1 ||
       data.rawparams.shot_select || (u.dng_frames[0]&255) ||
       idx>=LIBRAW_IFD_MAXCOUNT || idx>=state.identify_data.tiff_nifds ||
       (bits!=12 && bits!=14 && bits!=16) || u.tiff_compress!=1 ||
       u.tiff_samples!=1 || u.tiff_sampleformat>1 || u.zero_after_ff || u.load_flags ||
       u.tile_length!=INT_MAX || u.tile_width!=INT_MAX ||
       (u.order!=0x4949 && u.order!=0x4d4d) || start<=0 || size<=start ||
       u.data_offset!=start)return Result::unsupported;
    const auto &t=dirs[idx];
    const uint64_t rowBytes=(uint64_t(width)*bits+7)/8;
    if(t.t_width!=int(width) || t.t_height!=int(height) || t.bps!=int(bits) ||
       t.comp!=1 || t.phint!=32803 || t.samples!=1 || t.extrasamples ||
       t.sample_format!=int(u.tiff_sampleformat) || (t.predictor!=0 && t.predictor!=1) ||
       t.t_tile_width || t.t_tile_length || t.offset!=start || t.bytes!=u.data_size ||
       height*rowBytes>uint64_t(size-start) || !contiguous(t,height,rowBytes))
        return Result::unsupported;

    const auto *curve=data.color.curve;
    bool mapped=false;
    for(unsigned i=0;i<(1u<<bits);++i)
        if(curve[i]!=i){mapped=true;break;}
    // Keep the working set small and bound cancellation latency. In the
    // common native-endian, linear 16-bit case no intermediate copy is needed.
    const unsigned block=std::clamp(unsigned((1024*1024)/rowBytes),1u,64u);
    std::vector<uint8_t> packed;
    if(bits!=16)packed.resize(block*rowBytes);
    const uint16_t native=1;
    const bool swap=(u.order==0x4949)!=(*reinterpret_cast<const uint8_t*>(&native)==1);
    for(unsigned y=0;y<height;y+=block) {
        if(stop(y,height))return Result::cancelled;
        const unsigned n=std::min(block,height-y);
        uint16_t *out=pixels+size_t(y)*width;
        void *dest=bits==16?static_cast<void*>(out):static_cast<void*>(packed.data());
        if(!read(start+y*rowBytes,dest,n*rowBytes))return Result::unsupported;
        const size_t count=size_t(n)*width;
        if(bits==16) {
            if(swap)for(size_t i=0;i<count;++i)out[i]=uint16_t((out[i]>>8)|(out[i]<<8));
        } else {
            for(unsigned r=0;r<n;++r) {
                auto *dst=out+r*width;
                auto *src=packed.data()+r*rowBytes;
                if(bits==12)unpackRow<12>(src,dst,width);
                else unpackRow<14>(src,dst,width);
            }
        }
        if(mapped)for(size_t i=0;i<count;++i)out[i]=curve[out[i]];
    }
    return Result::complete;
}
} // namespace banyan::dng
