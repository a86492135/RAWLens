// RawLens macOS • GPL-3.0-only
// Pass one known native lossless Sony ARW. All mutations are in memory.
#include "../ParallelRaw.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <thread>
#include <vector>

namespace {
using Bytes = std::vector<unsigned char>;
void require(bool ok, const char *why) {
    if (!ok) {
        std::fprintf(stderr, "FAIL Sony fallback: %s\n", why);
        std::exit(1);
    }
}

std::unique_ptr<ParallelRaw> openSample(const Bytes& bytes, bool compat) {
    if (compat) require(!setenv("RAWLENS_SONY_COMPAT", "1", 1), "set compatibility mode");
    else require(!unsetenv("RAWLENS_SONY_COMPAT"), "clear compatibility mode");
    auto raw = std::make_unique<ParallelRaw>();
    require(raw->open_buffer(bytes.data(), bytes.size()) == LIBRAW_SUCCESS, "open in-memory ARW");
    require(!std::strcmp(raw->unpack_function_name(), "sony_ljpeg_load_raw()"), "expected Sony lossless ARW");
    return raw;
}

void reject(const Bytes& bytes) {
    for (bool compat : {false,true}) {
        auto raw = openSample(bytes, compat);
        require(raw->unpack() == LIBRAW_IO_ERROR, "damaged tile did not return an I/O error");
        require(!raw->usedSonyDecoder() && !raw->imgdata.rawdata.raw_image, "partial image published");
    }
}
}

int main(int argc, char **argv) {
    require(argc == 2, "provide one native-compatible lossless ARW path");
    require(!unsetenv("RAWLENS_SONY_SERIAL") && !unsetenv("RAWLENS_SONY_LEGACY"), "clear decoder overrides");
    std::ifstream file(argv[1], std::ios::binary | std::ios::ate);
    const std::streamoff length = file.tellg();
    require(length > 0 && length <= UINT32_MAX, "invalid file size");
    Bytes bytes(static_cast<size_t>(length));
    file.seekg(0);
    require(bool(file.read(reinterpret_cast<char*>(bytes.data()), length)), "read sample");
    file.close();

    size_t last;
    {
        auto native = openSample(bytes, false);
        const auto table = native->get_internal_data_pointer()->unpacker_data.data_offset;
        require(!native->unpack() && native->usedSonyDecoder(), "native control");
        auto compat = openSample(bytes, true);
        require(!compat->unpack() && !compat->usedSonyDecoder(), "compatibility control");
        const auto& a = native->imgdata;
        const auto& b = compat->imgdata;
        const auto w = a.sizes.raw_width, h = a.sizes.raw_height;
        require(w == b.sizes.raw_width && h == b.sizes.raw_height &&
                a.sizes.raw_pitch == 2u*w && b.sizes.raw_pitch == 2u*w &&
                a.rawdata.raw_image && b.rawdata.raw_image &&
                !std::memcmp(a.rawdata.raw_image, b.rawdata.raw_image, size_t(2)*w*h),
                "valid controls disagree");

        // Drive the producer directly. Only the calling thread may advance
        // the stream; a completed return is a barrier on all pending writes.
        const auto caller=std::this_thread::get_id();
        auto dst=b.rawdata.raw_image;
        const auto bytesOut=size_t(w)*h*sizeof(*dst);
        using Status=rlsony::Result;
        for(int mode=0;mode<4;mode++){
            int transfers=0;
            uint64_t lastEnd=0;
            auto read=[&](uint64_t pos,void *ptr,size_t n){
                require(caller==std::this_thread::get_id(),"concurrent input cursor");
                require(pos<=bytes.size() && n<=bytes.size()-pos,"out-of-bounds read");
                if(n>=32768){
                    require(pos>=lastEnd && n<=2*1024*1024,"out-of-order or excessive read");
                    lastEnd=pos+n;
                    ++transfers;
                    if(transfers==17 && mode==1)return false;
                    if(transfers==17 && mode==3)throw std::bad_alloc();
                }
                std::memcpy(ptr,bytes.data()+pos,n);
                return true;
            };
            auto stop=[&](size_t cursor,size_t n){
                require(caller==std::this_thread::get_id() && cursor<n,"invalid progress");
                return mode==2 && transfers>=17;
            };
            std::memset(dst,0xff,bytesOut);
            const auto result=rlsony::decode(read,stop,bytes.size(),table,dst,w,h);
            if(mode==0){
                require(result==Status::complete && !std::memcmp(a.rawdata.raw_image,dst,bytesOut),
                        "streamed and serial pixels differ");
            } else if(transfers>=17) {
                require(transfers==17 && result==(mode==2?Status::cancelled:Status::unsupported),
                        "early read failure or cancellation did not stop producer");
            }
        }
        puts("PASS streamed ARW ordered input, complete output, interrupted reads and cancellation");

        // Read the last *logical* offset directly from the TIFF table, so
        // the serial retry has to process the preceding tiles successfully.
        const size_t count = (w/512u)*(h/512u);
        require(count >= 4 && table > 0 && uint64_t(table)+4*count <= bytes.size(), "invalid tile table");
        const auto *p = bytes.data()+table+4*(count-1);
        last = size_t(p[0]) | size_t(p[1])<<8 | size_t(p[2])<<16 | size_t(p[3])<<24;
        require(last+9 <= bytes.size() && bytes[last] == 255 && bytes[last+1] == 216 &&
                bytes[last+7] == 1 && !bytes[last+8], "unexpected final tile header");
    }

    bytes[last+1] = 0; // Missing SOI, ljpeg_start must fail.
    reject(bytes);
    bytes[last+1] = 216;
    bytes[last+7] = 0;
    bytes[last+8] = 255; // Valid SOF3 marker but only 255 of 256 row pairs.
    reject(bytes);
    puts("PASS native/compatibility Sony ARW controls and damaged final tile rejection");
}
