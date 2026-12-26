// RawLens macOS, GPL-3.0-only.
// Build with the same flags as Tests/Focus.cpp. Pass BanyanFixtures.py
// outputs and optionally the valid make_fixture.py / quality-fixtures.py DNGs.
#include "../ParallelRaw.h"
#include "../BanyanDNG.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <memory>

// Exercise guards at the real hook, then leave all actual pixel reads to
// LibRaw for an independent compatibility reference.
class Reference final: public LibRaw {
    bool decode_banyan_dng() override {
        using namespace banyan::dng;
        visited=true;
        auto *input=libraw_internal_data.internal_data.input;
        auto start=input->tell(), size=input->size();
        auto &t=tiff_ifd[(libraw_internal_data.unpacker_data.dng_frames[0]>>8)&255];
        unsigned calls=0;
        auto noRead=[&](uint64_t,void*,size_t){++calls;return false;};
        auto proceed=[](size_t,size_t){return false;};
        auto attempt=[&](INT64 end){
            return banyan::dng::decode(noRead,proceed,end,start,imgdata,libraw_internal_data,tiff_ifd);
        };
        assert(attempt(start+1)==Result::unsupported && !calls);
        const auto predictor=t.predictor;
        t.predictor=2;
        assert(attempt(size)==Result::unsupported && !calls);
        t.predictor=predictor;
        if(t.strip_offsets_count>1){
            ++t.strip_offsets[1];
            assert(attempt(size)==Result::unsupported && !calls);
            --t.strip_offsets[1];
            --t.strip_byte_counts[1];
            assert(attempt(size)==Result::unsupported && !calls);
            ++t.strip_byte_counts[1];
        }
        assert(attempt(size)==Result::unsupported);
        if(calls){
            assert(calls==1);
            auto mock=[&](uint64_t pos,void *dst,size_t bytes){
                assert(pos==uint64_t(start));
                ++calls;std::memset(dst,0,bytes);return true;
            };
            auto stop=[](size_t row,size_t){return row>0;};
            if(imgdata.sizes.raw_height>64){
                assert(banyan::dng::decode(mock,stop,size,start,imgdata,libraw_internal_data,tiff_ifd)==Result::cancelled);
                assert(calls==2);
            }
        }
        assert(input->tell()==start);
        return false;
    }
public:
    bool visited=false;
};

int main(int argc,char **argv) {
    if(argc<2)return 2;
    for(int i=1;i<argc;i++){
        auto native=std::make_unique<ParallelRaw>();
        auto stock=std::make_unique<Reference>();
        auto *name=std::strrchr(argv[i],'/');
        name=name?name+1:argv[i];
        const bool expected=std::strcmp(name,"Banyan-fallback.dng")!=0;
        assert(!stock->open_file(argv[i]) && !native->open_file(argv[i]));
        assert(!stock->unpack() && !native->unpack());
        assert(stock->visited && native->usedDNGDecoder()==expected);
        const auto &a=stock->imgdata,&b=native->imgdata;
        const unsigned w=a.sizes.raw_width,h=a.sizes.raw_height;
        assert(w==b.sizes.raw_width && h==b.sizes.raw_height);
        assert(a.sizes.raw_pitch==w*2 && b.sizes.raw_pitch==w*2);
        assert(a.color.maximum==b.color.maximum && a.color.black==b.color.black);
        assert(a.rawdata.raw_image && b.rawdata.raw_image);
        assert(!std::memcmp(a.rawdata.raw_image,b.rawdata.raw_image,size_t(w)*h*2));
        // The fixture generator supplies an oracle independent of both decoders.
        if(!std::strncmp(name,"Banyan-",7)){
            const bool curve=std::strstr(name,"-curve")!=nullptr;
            const unsigned max=(1u<<a.color.raw_bps)-1;
            for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x) {
                unsigned v=(x*3821+y*419+x*y*31)&max;
                if(curve)v=v*v/max;
                assert(b.rawdata.raw_image[size_t(y)*w+x]==v);
            }
        }
        std::printf("PASS %s %ux%u %u bits %s\n",name,w,h,a.color.raw_bps,expected?"native":"fallback");
    }
}
