// RawLens macOS • GPL-3.0-only
// Pass one known native lossless Sony ARW. All mutations are in memory.
#include "../SonyARW.h"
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

// Fixture intentionally locates the tile table independently of the reader.
size_t field(const Bytes &bytes,size_t pos,uint16_t tag){
    require(pos<=bytes.size()-2,"missing IFD");
    const unsigned n=rlsony::le16(bytes.data()+pos);
    pos+=2;
    require(n && n<512 && n<=(bytes.size()-pos)/12,"invalid IFD");
    for(unsigned i=0;i<n;i++,pos+=12){
        const auto *entry=bytes.data()+pos;
        if(rlsony::le16(entry)==tag)return rlsony::le32(entry+8);
    }
    require(false,"missing tag");
    return 0;
}
}

int main(int argc, char **argv) {
    require(argc == 2, "provide one native-compatible lossless ARW path");
    std::ifstream file(argv[1], std::ios::binary | std::ios::ate);
    const std::streamoff length = file.tellg();
    require(length >= 8 && length <= 512*1024*1024, "invalid file size");
    Bytes bytes(static_cast<size_t>(length));
    file.seekg(0);
    require(bool(file.read(reinterpret_cast<char*>(bytes.data()), length)), "read sample");
    file.close();

    require(rlsony::le32(bytes.data())==0x002a4949,"expected little-endian ARW");
    const auto sub=field(bytes,rlsony::le32(bytes.data()+4),330);
    const auto table=field(bytes,sub,324);
    const unsigned w=field(bytes,sub,256),h=field(bytes,sub,257);
    auto direct=[&](uint64_t pos,void *ptr,size_t n){
        if(pos>bytes.size() || n>bytes.size()-pos)return false;
        std::memcpy(ptr,bytes.data()+pos,n);
        return true;
    };
    std::vector<rlsony::Tile> tiles;
    require(rlsony::directory(direct,bytes.size(),w,h,table,tiles),"invalid layout");
    auto image=std::make_unique<uint16_t[]>(size_t(w)*h);
    auto reject=[&]{
        auto go=[](size_t,size_t){return false;};
        auto result=rlsony::decode(direct,go,bytes.size(),table,image.get(),w,h);
        require(result==rlsony::Result::unsupported,"invalid image was accepted");
        require(rlsony::decode<true>(direct,go,bytes.size(),table,image.get(),w,h)==result,
                "invalid image was accepted by parallel reader");
    };
    size_t last=tiles.back().offset;
    {
        // Force every tile through the single-lane reader as reference.
        auto serial=std::make_unique<uint16_t[]>(size_t(w)*h);
        for(auto t:tiles){
            size_t p=size_t(t.index/(w/512))*512*w+(t.index%(w/512))*512;
            require(rlsony::decodeTile(bytes.data()+t.offset,t.length,serial.get()+p,w),"serial tile failed");
        }

        // Drive the producer directly. Only the calling thread may advance
        // the stream; a completed return is a barrier on all pending writes.
        const auto caller=std::this_thread::get_id();
        auto dst=image.get();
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
                require(result==Status::complete && !std::memcmp(serial.get(),dst,bytesOut),
                        "streamed and serial pixels differ");
            } else if(transfers>=17) {
                require(transfers==17 && result==(mode==2?Status::cancelled:Status::unsupported),
                        "early read failure or cancellation did not stop producer");
            }
        }
        puts("PASS streamed ARW ordered input, complete output, interrupted reads and cancellation");

        // Match the positional reader used in the app, including
        // cancellation and a read failure with other tasks in flight.
        for(int mode=0;mode<4;++mode){
            std::atomic<unsigned> attempts{0};
            auto read=[&](uint64_t pos,void *ptr,size_t n){
                require(n<=2*1024*1024,"excessive positional read");
                if(n>=32768 && attempts.fetch_add(1)==0){
                    if(mode==1)return false;
                    if(mode==3)throw std::bad_alloc();
                }
                return direct(pos,ptr,n);
            };
            auto stop=[&](size_t start,size_t n){
                require(start<n,"invalid tile range");
                return mode==2 && start==0;
            };
            std::memset(dst,0xff,bytesOut);
            auto result=rlsony::decode<true>(read,stop,bytes.size(),table,dst,w,h);
            if(mode==0)require(result==Status::complete && !std::memcmp(serial.get(),dst,bytesOut),
                               "positional and serial pixels differ");
            else require(result==(mode==2?Status::cancelled:Status::unsupported),
                         "incorrect positional reader error status");
        }
        // Cancel while reading the last range. No further worker may
        // acquire a job, so checking only the start of the next range
        // would miss this cancellation. The last tile must remain unwritten.
        std::atomic<bool> late{false};
        auto stopAfterRead=[&](size_t,size_t){return late.load();};
        auto get=[&](uint64_t pos,void *ptr,size_t n){
            if(!direct(pos,ptr,n))return false;
            if(pos<=last && n>last-pos)late.store(true);
            return true;
        };
        std::memset(dst,0xff,bytesOut);
        const auto finalStatus=rlsony::decode<true>(get,stopAfterRead,bytes.size(),table,dst,w,h);
        auto i=tiles.back().index;
        size_t start=size_t(i/(w/512))*512*w+(i%(w/512))*512;
        require(finalStatus==Status::cancelled && dst[start]==65535,
                "post-read cancellation lost at the last tile");
        puts("PASS positional ARW exact pixels, interrupted reads and late cancellation");

        // Damage the last physical tile so pending tasks must finish
        // before the caller is allowed to reuse or release its storage.
        require(last+9 <= bytes.size() && bytes[last] == 255 && bytes[last+1] == 216 &&
                bytes[last+7] == 1 && !bytes[last+8], "unexpected final tile header");
    }

    bytes[last+1] = 0; // Missing SOI.
    reject();
    bytes[last+1] = 216;
    bytes[last+7] = 0;
    bytes[last+8] = 255; // Valid SOF3 marker but only 255 of 256 row pairs.
    reject();
    bytes.resize(last);
    reject();
    puts("PASS serial and parallel Sony ARW, damaged final tile and truncation rejection");
}
