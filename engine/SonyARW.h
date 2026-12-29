// RawLens for Windows, adapted from macOS • GPL-3.0-only
// Sony lossless ARW reader. Independent TIFF and JPEG decoding.
// Callers supply readAt(offset,pointer,count) and a synchronous progress check.
#pragma once
#include "SonyLossless.h"
#include "DecodeBuffers.h"
#include <algorithm>
#include <atomic>
#include <cstdint>
#include "BanyanPort.h"
#include <memory>
#include <vector>

namespace rlsony {
struct Tile {
    uint32_t offset, length, index;
};
inline uint16_t le16(const uint8_t *p) {return uint16_t(p[0]) | uint16_t(p[1])<<8;}
inline uint32_t le32(const uint8_t *p) {return le16(p) | uint32_t(le16(p+2))<<16;}

// Only little-endian classic TIFF with one full-resolution CFA SubIFD.
// Reject ambiguity rather than guessing a layout from the camera name.
template<typename Read>
bool directory(Read read, uint64_t size, unsigned width, unsigned height,
               uint64_t expectedTable, std::vector<Tile>& tiles) {
    if (!width || !height || width%512 || height%512 || width>16384 || height>16384) return false;
    const uint32_t n=(width/512)*(height/512);
    if(n<4 || n>512 || size>UINT32_MAX) return false;
    auto get=[&](uint64_t offset,void *dst,size_t length){
        return offset<=size && length<=size-offset && read(offset,dst,length);
    };
    uint8_t buf[8];
    if(!get(0,buf,8) || le32(buf)!=0x002a4949) return false;
    uint32_t ifd=le32(buf+4), offsets=0, lengths=0;
    for(int depth=0;depth<2;depth++){
        if(ifd<8 || !get(ifd,buf,2))return false;
        unsigned count=le16(buf);
        if(!count || count>512)return false;
        std::vector<uint8_t> records(12*count);
        if(!get(uint64_t(ifd)+2,records.data(),records.size()))return false;
        uint32_t sub=0, make=0;
        unsigned seen=0;
        for(unsigned i=0;i<count;i++){
            auto p=records.data()+12*i;
            unsigned tag=le16(p), type=le16(p+2), number=le32(p+4), value=le32(p+8);
            if(depth==0){
                if(tag==271){
                    if(make || type!=2 || number!=5 || !value)return false;
                    make=value;
                }
                if(tag==330){
                    if(sub || type!=4 || number!=1 || !value)return false;
                    sub=value;
                }
                continue;
            }
            unsigned bit=0, expected=0;
            switch(tag){
                case 256:bit=1; expected=width; break;
                case 257:bit=2; expected=height; break;
                case 258:bit=4; expected=14; break;
                case 259:bit=8; expected=7; break;
                case 262:bit=16;expected=32803;break;
                case 277:bit=32;expected=1;break;
                case 284:bit=64;expected=1;break;
                case 322:bit=128;expected=512;break;
                case 323:bit=256;expected=512;break;
                case 324:case 325:
                    if(type!=4 || number!=n || !value)return false;
                    if(tag==324){if(offsets)return false;offsets=value;}
                    else {if(lengths)return false;lengths=value;}
                    continue;
                default:continue;
            }
            if((seen&bit) || (type!=3 && type!=4) || number!=1 || value!=expected)return false;
            seen|=bit;
        }
        if(!depth){
            if(!sub || !make || !get(make,buf,5) || std::memcmp(buf,"SONY",5))return false;
            ifd=sub;
        } else if(seen!=511)return false;
    }
    if(!offsets || !lengths || offsets!=expectedTable)return false;
    std::vector<uint8_t> tables(8*n);
    if(!get(offsets,tables.data(),4*n)||!get(lengths,tables.data()+4*n,4*n))return false;
    tiles.resize(n);
    for(unsigned i=0;i<n;i++)
        tiles[i]={le32(&tables[i*4]),le32(&tables[(n+i)*4]),i};
    std::sort(tiles.begin(),tiles.end(),[](const Tile &a,const Tile &b){return a.offset<b.offset;});
    uint64_t end=uint64_t(std::max(offsets,lengths))+4*n;
    for(const auto& t:tiles){
        if(t.offset<end || t.length<32768 || t.length>2*1024*1024)return false;
        end=uint64_t(t.offset)+t.length;
        if(end>size)return false;
    }
    return true;
}

enum class Result { unsupported, cancelled, complete };
inline bool unpack(const Tile *first,const Tile *end,const uint8_t *slab,
                   unsigned short *dst,unsigned width) {
    const unsigned columns=width/512;
    // Each job contains one or two contiguous compressed tiles.
    // The final jobs remain single-tile to balance slower cores.
    const unsigned n=unsigned(end-first);
    const uint8_t *data[2];
    unsigned short *out[2];
    size_t size[2];
    for(unsigned i=0;i<n;i++){
        const auto& t=first[i];
        data[i]=slab+(t.offset-first->offset);
        size[i]=t.length;
        out[i]=dst+size_t(t.index/columns)*512*width+(t.index%columns)*512;
    }
    // All lengths exceed the DHT range. Changes in compression tables
    // within a pair require two independent decoders.
    if(n==2 && !std::memcmp(data[0]+29,data[1]+29,31))
        return detail::decodeLanes<2>(data,size,out,width);
    return decodeTile(data[0],size[0],out[0],width) &&
           (n==1 || decodeTile(data[1],size[1],out[1],width));
}

// Opt in only for a thread-safe, position-independent reader and a
// thread-safe stop check. A stream cursor uses the ordered producer.
template<bool concurrent=false,typename Read,typename Stop>
Result decode(Read read, Stop stop, uint64_t size, uint64_t table,
              unsigned short *dst, unsigned width, unsigned height) {
    std::vector<Tile> tiles;
    if(!dst || !directory(read,size,width,height,table,tiles))return Result::unsupported;
    constexpr unsigned window=10, batch=2;
    constexpr size_t limit=16*1024*1024;
    size_t largest=0;
    for(auto &t:tiles)largest=std::max(largest,size_t(t.length));
    const size_t capacity=std::min(largest*batch,size_t(2*1024*1024));
    const unsigned count=std::min({window,unsigned(limit/capacity),unsigned(tiles.size())});
    auto storage=decodeBuffers::Encoded::take(count*capacity);
    if constexpr(concurrent) {
        // A worker owns its input slab until the worker group joins.
        // Pull another range after each decode instead of waiting for
        // a producer to refill it. Keep smaller jobs at the tail.
        struct Range{const Tile *first,*end;};
        std::vector<Range> ranges;
        ranges.reserve(tiles.size());
        for(auto t=tiles.data(),end=t+tiles.size();t<end;){
            auto first=t++;
            if(size_t(end-first)>count && t->offset==first->offset+first->length &&
               first->length+t->length<=capacity)++t;
            ranges.push_back({first,t});
        }
        std::atomic<size_t> next{0};
        std::atomic<bool> failed{false},cancelled{false};
        auto worker=[&](size_t i) noexcept {
            auto data=storage.get()+i*capacity;
            try {
                while(!failed.load(std::memory_order_relaxed)){
                    auto j=next.fetch_add(1,std::memory_order_relaxed);
                    if(j>=ranges.size())break;
                    auto range=ranges[j];
                    auto last=range.end-1;
                    if(stop(range.first-tiles.data(),tiles.size())){
                        failed.store(true);
                        cancelled.store(true);
                        break;
                    }
                    if(!read(range.first->offset,data,last->offset-range.first->offset+last->length)){
                        failed.store(true);
                        break;
                    }
                    // A card read may have outlived the selection. Recheck
                    // cancellation before spending CPU on up to two tiles,
                    // including the last range where there is no next job.
                    if(failed.load(std::memory_order_relaxed))break;
                    if(stop(range.first-tiles.data(),tiles.size())){
                        cancelled.store(true);
                        failed.store(true);
                        break;
                    }
                    if(!unpack(range.first,range.end,data,dst,width)){
                        failed.store(true);
                        break;
                    }
                }
            }catch(...){failed.store(true);}
        };
        banyan::port::parallel(count,worker);
        if(cancelled)return Result::cancelled;
        return failed.load()?Result::unsupported:Result::complete;
    }
    // A stream-style caller has no position-independent read primitive.
    // Keep reads ordered and leave paired-tile decoding enabled.
    for(auto t=tiles.data(),end=t+tiles.size();t<end;){
        const auto first=t++;
        if(t<end && t->offset==first->offset+first->length &&
            first->length+t->length<=capacity)++t;
        if(stop(first-tiles.data(),tiles.size()))return Result::cancelled;
        if(!read(first->offset,storage.get(),t[-1].offset-first->offset+t[-1].length))
            return Result::unsupported;
        if(stop(first-tiles.data(),tiles.size()))return Result::cancelled;
        if(!unpack(first,t,storage.get(),dst,width))return Result::unsupported;
    }
    return Result::complete;
}
}
