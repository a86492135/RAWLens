// RawLens macOS, 2026-12-23. GPL-3.0-only.
#pragma once
#include <atomic>
#include <dispatch/dispatch.h>
#include "libraw/libraw.h"
#include "SonyARW.h"
#include "Banyan.h"
#include "BanyanRows.h"
#include <cstdlib>

// Each apply is a synchronous barrier,
// in particular between coefficient decoding and the two inverse transforms.
// Never let a C++ exception escape through the libdispatch callback.
class ParallelRaw final : public LibRaw {
    const std::atomic<int>* cancel;
    using Decoder=banyan::Decoder;
    Decoder path=Decoder::compatibility;

    // All input transactions share one set of cancellation, bounds and
    // rewind rules. Only an entire, validated plane can change the label.
    template<class Decode>
    bool attempt(Decoder candidate,Decode decode) {
        auto stream=libraw_internal_data.internal_data.input;
        const char* compat=std::getenv("RAWLENS_BANYAN_COMPAT");
        if(!stream || (compat && !std::strcmp(compat,"1")))return false;
        const auto start=stream->tell(), size=stream->size();
        if(start<0 || size<0)return false;
        if(start>=size)throw LIBRAW_EXCEPTION_IO_EOF;
        checkCancel();
        auto read=[&](uint64_t pos,void* bytes,size_t count){
            if(pos>uint64_t(size) || count>uint64_t(size)-pos || count>INT_MAX)return false;
            if(uint64_t(stream->tell())!=pos && stream->seek(pos,SEEK_SET))return false;
            return stream->read(bytes,1,count)==int(count);
        };
        auto stop=[&](size_t index,size_t count){
            return (cancel && cancel->load(std::memory_order_relaxed)) ||
                (callbacks.progress_cb && callbacks.progress_cb(callbacks.progresscb_data,
                       LIBRAW_PROGRESS_LOAD_RAW,int(index),int(count)));
        };
        bool done=false;
        try {
            auto result=decode(read,stop,size,start);
            using Status=decltype(result);
            if(result==Status::cancelled)throw LIBRAW_EXCEPTION_CANCELLED_BY_CALLBACK;
            done=result==Status::complete;
        }catch(const std::bad_alloc&) {}
        if(cancel && cancel->load(std::memory_order_relaxed))throw LIBRAW_EXCEPTION_CANCELLED_BY_CALLBACK;
        checkCancel();
        if(done){path=candidate;return true;}
        if(stream->seek(start,SEEK_SET))throw LIBRAW_EXCEPTION_IO_CORRUPT;
        return false;
    }
    bool decode_sony_tiles() override {
        auto& s=imgdata.sizes;
        if(!imgdata.rawdata.raw_image || s.raw_pitch!=s.raw_width*2u ||
           imgdata.idata.dng_version || std::getenv("RAWLENS_SONY_SERIAL") ||
           std::getenv("RAWLENS_SONY_LEGACY") || std::getenv("RAWLENS_SONY_COMPAT"))return false;
        return attempt(Decoder::sonyLossless,[&](auto read,auto stop,auto size,auto start){
            auto result=rlsony::decode(read,stop,size,start,imgdata.rawdata.raw_image,s.raw_width,s.raw_height);
            if(result==rlsony::Result::complete){
                const auto tiles=(s.raw_width/512)*(s.raw_height/512);
                if(libraw_internal_data.internal_data.input->seek(start+4*tiles,SEEK_SET))
                    throw LIBRAW_EXCEPTION_IO_CORRUPT;
            }
            return result;
        });
    }
    bool decode_banyan_dng() override {
        return attempt(Decoder::dng,[&](auto read,auto stop,auto size,auto start){
            return banyan::dng::decode(read,stop,size,start,imgdata,libraw_internal_data,tiff_ifd);
        });
    }
    bool decode_banyan_unpacked() override {
        path=Decoder::compatibility;
        using namespace banyan::rows;
        auto format=banyan::rows::identify(unpack_function_name(),imgdata,libraw_internal_data);
        Decoder kind;
        switch(format.layout){
            case Layout::sonyDelta:kind=Decoder::sonyDelta;break;
            case Layout::fuji14:kind=Decoder::fuji14;break;
            case Layout::nikon14:case Layout::nikon12:kind=Decoder::nikonPacked;break;
            case Layout::pana12:case Layout::pana14:kind=Decoder::panasonicC7;break;
            case Layout::packed12:case Layout::packed14:kind=Decoder::packed;break;
            case Layout::words:kind=Decoder::words;break;
            default:return false;
        }
        return attempt(kind,[&](auto read,auto stop,auto size,auto start){
            auto result=banyan::rows::decode(format,read,stop,size,start,imgdata,libraw_internal_data);
            if(result==Result::truncated)throw LIBRAW_EXCEPTION_IO_EOF;
            if(result==Result::complete && format.layout==Layout::words &&
               libraw_internal_data.internal_data.input->seek(-2,SEEK_CUR))
                throw LIBRAW_EXCEPTION_IO_CORRUPT;
            return result;
        });
    }
    template<class F> int workers(int count, F work) {
        if (count < 1) return -1;
        std::atomic<bool> failed{false};
        auto run = [&](size_t i) noexcept {
            if (failed.load(std::memory_order_relaxed)) return;
            try {
                if ((cancel && cancel->load(std::memory_order_relaxed)) || work(int(i)) != 0)
                    failed.store(true);
            } catch (...) { failed.store(true); }
        };
        if (count == 1) run(0);
        else dispatch_apply_f(count, DISPATCH_APPLY_AUTO, &run, [](void *ctx, size_t i) {
            (*static_cast<decltype(run)*>(ctx))(i);
        });
        return failed.load() ? -1 : 0;
    }
    int nikonhe_decode_loop1(int n,int h,const void* tiles,void* dec) override {
        return workers(n,[&](int i){return nikonhe_decode_loop1_body(i,n,h,tiles,dec);});
    }
    int nikonhe_decode_loop2(int n,int h,void* dec) override {
        return workers(n,[&](int i){return nikonhe_decode_loop2_body(i,n,h,dec);});
    }
    int nikonhe_decode_loop3(int n,int h,void* dec) override {
        return workers(n,[&](int i){return nikonhe_decode_loop3_body(i,n,h,dec);});
    }
    void crxLoadFinalizeLoopE3(void* data,int rows) override {
        if (workers(rows,[&](int i){crxConvertPlaneLineDf(data,i);return 0;}))
            throw LIBRAW_EXCEPTION_DECODE_RAW;
    }
    void fuji_decode_loop(struct fuji_compressed_params* info,int n,INT64* offsets,
                           unsigned* sizes,uchar* bases) override {
        const int step = (get_internal_data_pointer()->unpacker_data.fuji_total_lines+15)&~15;
        if (workers(n,[&](int i){
            fuji_decode_strip(info,i,offsets[i],sizes[i],bases ? bases + i*step : nullptr);
            return 0;
        })) throw LIBRAW_EXCEPTION_DECODE_RAW;
    }
    void pana8_decode_loop(void* data) override {
        const auto& t = get_internal_data_pointer()->unpacker_data.pana8;
        const int n = t.tile_c*t.tile_r;
        if (n<1 || n>12) throw LIBRAW_EXCEPTION_IO_CORRUPT;
        // Reject overlapping destinations before writing from multiple workers.
        for (int i=0;i<n;i++) for (int j=0;j<i;j++) {
            if (t.tile_left[i] < t.tile_left[j]+t.tile_wi[j] &&
                t.tile_left[j] < t.tile_left[i]+t.tile_wi[i] &&
                t.tile_top[i] < t.tile_top[j]+t.tile_he[j] &&
                t.tile_top[j] < t.tile_top[i]+t.tile_he[i])
                throw LIBRAW_EXCEPTION_IO_CORRUPT;
        }
        if (workers(n,[&](int i){return pana8_decode_strip(data,i);}))
            throw LIBRAW_EXCEPTION_DECODE_RAW;
    }
public:
    Decoder decoder() const {
        if(!imgdata.rawdata.raw_image)return Decoder::compatibility;
        return banyanCanon?Decoder::canonCRX:(banyanNikon?Decoder::nikonHE:path);
    }
    bool usedSonyDecoder() const {return decoder()==Decoder::sonyLossless;}
    bool usedDNGDecoder() const {return decoder()==Decoder::dng;}
    explicit ParallelRaw(const std::atomic<int>* stop=nullptr):cancel(stop){}
};
