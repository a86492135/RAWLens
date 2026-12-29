// RawLens for Windows, adapted from macOS • GPL-3.0-only
#pragma once
#include <cstdint>
#include <memory>
#include <mutex>
#include <utility>

// Uninitialised, exclusively checked-out CPU storage. Keep at most one
// sensor, one HE work plane, and four compressed bands between shots. A
// lease never returns to the pool until the decoder and GPU have finished.
// The idle timer can also invalidate a pending return after cancellation.
namespace decodeBuffers {
template<class T, unsigned slotCount, size_t limit> struct Storage {
    struct Bucket {
        std::mutex lock;
        struct Entry { std::unique_ptr<T[]> data; size_t size=0; } free[slotCount];
        uint64_t epoch=0;
    };
    static Bucket& pool() {static Bucket b;return b;}
    struct Return {
        size_t size=0;
        uint64_t epoch=0;
        void operator()(T *ptr)const noexcept{
            std::unique_ptr<T[]> owned(ptr);
            if(!size || size>limit/sizeof(T))return;
            auto &b=pool();std::lock_guard<std::mutex> guard(b.lock);
            if(epoch!=b.epoch)return;
            auto smallest=&b.free[0];
            for(auto &item:b.free)if(item.size<smallest->size)smallest=&item;
            if(smallest->size<size){
                smallest->data.swap(owned);
                smallest->size=size;
            }
        }
    };
    using Lease=std::unique_ptr<T[],Return>;
    static Lease take(size_t n){
        auto &b=pool();
        uint64_t epoch;
        {
            std::lock_guard<std::mutex> guard(b.lock);
            epoch=b.epoch;
            for(auto &item:b.free)if(item.size>=n && item.data){
                auto available=std::exchange(item.size,0);
                return Lease(item.data.release(),Return{available,epoch});
            }
        }
        return Lease(new T[n],Return{n,epoch});
    }
    static void clear(){
        auto &b=pool();std::lock_guard<std::mutex> guard(b.lock);
        ++b.epoch;
        for(auto &item:b.free){item.data.reset();item.size=0;}
    }
};
using Mosaic=Storage<uint16_t,1,128u<<20>;
using Stripes=Storage<int32_t,1,80u<<20>;
using Encoded=Storage<uint8_t,4,16u<<20>;
inline void clear(){Mosaic::clear();Stripes::clear();Encoded::clear();}
}
