// RawLens for macOS • GPL-3.0-only
// Sony lossless ARW reader. Independent TIFF and JPEG decoding.
// Callers supply readAt(offset,pointer,count) and a synchronous progress check.
#pragma once
#include "SonyLossless.h"
#include "DecodeBuffers.h"
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <dispatch/dispatch.h>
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
        // A worker owns its input slab until dispatch_apply completes.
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
        dispatch_apply_f(count,DISPATCH_APPLY_AUTO,&worker,[](void *p,size_t i) {
            (*static_cast<decltype(worker)*>(p))(i);
        });
        if(cancelled)return Result::cancelled;
        return failed.load()?Result::unsupported:Result::complete;
    }
    // Only the producer touches the stream. It can keep reading while earlier
    // slabs are being decompressed. Reuse whichever slab becomes free first:
    // an occasional slower core must not hold up unrelated reads.
    struct Job {
        const Tile *first,*end;
        uint8_t *data;
        unsigned short *dst;
        unsigned width,mask;
        std::atomic<bool> *failed;
        std::atomic<unsigned> *available;
        dispatch_semaphore_t ready;
    };
    // Balance a permit even on a short read, an exception or a failure
    // reported by a worker while the producer was blocked. After submission
    // the worker owns the permit and signals only after its last slab access.
    struct Permit {
        dispatch_semaphore_t semaphore;
        ~Permit(){if(semaphore)dispatch_semaphore_signal(semaphore);}
    };
    Job jobs[window]{};
    std::atomic<unsigned> available{(1u<<count)-1};
    std::atomic<bool> failed{false};
    auto ready=dispatch_semaphore_create(count);
    auto group=dispatch_group_create();
    auto queue=dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0);
    bool cancelled=false;
    size_t next=0;
    try {
        while(next<tiles.size()){
            if(failed.load(std::memory_order_relaxed))break;
            if(stop(next,tiles.size())) {cancelled=true;break;}
            dispatch_semaphore_wait(ready,DISPATCH_TIME_FOREVER);
            Permit pending{ready};
            if(failed.load(std::memory_order_relaxed))break;
            // One consumer of the bitset, multiple independent publishers.
            const unsigned slot=__builtin_ctz(available.load(std::memory_order_acquire));
            const unsigned mask=1u<<slot;
            available.fetch_and(~mask,std::memory_order_acquire);
            const size_t first=next++;
            uint64_t start=tiles[first].offset,end=start+tiles[first].length;
            const size_t quota=(tiles.size()-first<=count)?1:batch;
            while(next<tiles.size() && next-first<quota && tiles[next].offset==end &&
                  end-start+tiles[next].length<=capacity)end+=tiles[next++].length;
            auto data=storage.get()+slot*capacity;
            if(!read(start,data,end-start)){failed.store(true);break;}
            auto& j=jobs[slot];
            j={tiles.data()+first,tiles.data()+next,data,dst,width,mask,&failed,&available,ready};
            dispatch_group_async_f(group,queue,&j,[](void* ctx) noexcept {
                const auto job=*static_cast<Job*>(ctx);
                if(!job.failed->load(std::memory_order_relaxed) &&
                   !unpack(job.first,job.end,job.data,job.dst,job.width))job.failed->store(true);
                job.available->fetch_or(job.mask,std::memory_order_release);
                dispatch_semaphore_signal(job.ready);
            });
            pending.semaphore=nullptr;
        }
    }catch(...){failed.store(true);}
    if(cancelled)failed.store(true);
    dispatch_group_wait(group,DISPATCH_TIME_FOREVER);
#if !OS_OBJECT_USE_OBJC
    dispatch_release(ready);
    dispatch_release(group);
#endif
    if(cancelled)return Result::cancelled;
    return failed.load() ? Result::unsupported : Result::complete;
}
}
