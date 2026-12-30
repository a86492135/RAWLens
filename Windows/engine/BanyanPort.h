// RawLens for Windows · GPL-3.0-only
#pragma once
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <iterator>
#include <mutex>
#include <thread>
#include <vector>
#if defined(_MSC_VER)
#include <intrin.h>
#define BANYAN_INLINE __forceinline
#define BANYAN_EXPECT(test, value) (test)
#else
#define BANYAN_INLINE inline __attribute__((always_inline))
#define BANYAN_EXPECT(test, value) __builtin_expect((test), (value))
#endif
#if defined(_WIN32) || (defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
#define BANYAN_LE 1
#else
#define BANYAN_LE 0
#endif

namespace banyan::port {
inline uint32_t swap32(uint32_t v) noexcept {
#if defined(_MSC_VER)
    return _byteswap_ulong(v);
#else
    return __builtin_bswap32(v);
#endif
}
inline uint64_t swap64(uint64_t v) noexcept {
#if defined(_MSC_VER)
    return _byteswap_uint64(v);
#else
    return __builtin_bswap64(v);
#endif
}
// The Sony and Nikon cursors validate nonzero input before calling these.
inline unsigned trailing(uint64_t v) noexcept {
#if defined(_MSC_VER)
    unsigned long i;
    return _BitScanForward64(&i,v) ? unsigned(i) : 64u;
#else
    return v ? unsigned(__builtin_ctzll(v)) : 64u;
#endif
}
inline unsigned leading(uint64_t v) noexcept {
#if defined(_MSC_VER)
    unsigned long i;
    return _BitScanReverse64(&i,v) ? 63u-unsigned(i) : 64u;
#else
    return v ? unsigned(__builtin_clzll(v)) : 64u;
#endif
}
// No compulsory x86 POPCNT or AVX instructions on the fallback CPU path.
inline unsigned population(uint64_t v) noexcept {
#if defined(_MSC_VER)
    v-=(v>>1)&0x5555555555555555ull;
    v=(v&0x3333333333333333ull)+((v>>2)&0x3333333333333333ull);
    v=(v+(v>>4))&0x0f0f0f0f0f0f0f0full;
    return unsigned((v*0x0101010101010101ull)>>56);
#else
    return unsigned(__builtin_popcountll(v));
#endif
}
inline const uint8_t *findBytes(const uint8_t* start,size_t n,const char* text,size_t len) {
    if(n<len)return nullptr;
    const auto bytes=reinterpret_cast<const uint8_t*>(text);
    auto result=std::search(start,start+n,bytes,bytes+len);
    return result==start+n ? nullptr : result;
}

// The decoding thread also consumes work, so a machine with one core or
// a temporary thread-creation failure can always finish a valid image.
// Each index owns its output rows or scratch slab until all threads join.
template<typename Fn>
inline void parallel(size_t count,Fn&& task){
    if(!count)return;
    const size_t lanes=std::min<size_t>(count,
        std::clamp(std::thread::hardware_concurrency(),1u,12u));
    if(lanes==1){for(size_t i=0;i<count;++i)task(i);return;}
    std::atomic<size_t> next{0};
    std::mutex lock;
    std::exception_ptr failure;
    auto consume=[&]{
        try{
            for(;;){
                size_t i=next.fetch_add(1,std::memory_order_relaxed);
                if(i>=count)break;
                task(i);
            }
        }catch(...){
            next.store(count,std::memory_order_relaxed);
            std::lock_guard<std::mutex> guard(lock);
            if(!failure)failure=std::current_exception();
        }
    };
    std::vector<std::thread> threads;
    threads.reserve(lanes-1);
    for(size_t i=1;i<lanes && next.load(std::memory_order_relaxed)<count;++i){
        try{threads.emplace_back(consume);}catch(...){break;}
    }
    consume();
    for(auto& worker:threads)worker.join();
    if(failure)std::rethrow_exception(failure);
}
}
