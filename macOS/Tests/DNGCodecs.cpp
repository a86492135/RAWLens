// RawLens for macOS • GPL-3.0-only
#include "PlainSensor.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace fs=std::filesystem;

int main(int argc,char** argv) {
    assert(argc==2);
    size_t good=0,rejected=0,samples=0;
    for(auto& file:fs::directory_iterator(argv[1])){
        auto path=file.path();
        if(path.extension()!=".dng")continue;
        NativePlane plane;
        plane.make="unmodified";
        std::atomic<int> stop{1};
        assert(!plainDNG(path.c_str(),plane,&stop));
        assert(plane.make=="unmodified" && !plane.pixels);
        stop.store(0);
        if(path.stem().string().rfind("bad-",0)==0){
            if(plainDNG(path.c_str(),plane,&stop) || plainDNGPreview(path.c_str(),plane)){
                std::cerr<<"Unexpected success: "<<path<<"\n";
                return 1;
            }
            assert(plane.make=="unmodified" && !plane.pixels);
            ++rejected;
            continue;
        }
        auto reference=path;
        std::ifstream stream(reference.replace_extension(".bin"),std::ios::binary);
        uint32_t info[4];
        uint8_t phase[4];
        stream.read(reinterpret_cast<char*>(info),sizeof info);
        stream.read(reinterpret_cast<char*>(phase),sizeof phase);
        assert(stream);
        auto [w,h,depth,compression]=info;
        std::vector<uint16_t> raw(size_t(w)*h);
        stream.read(reinterpret_cast<char*>(raw.data()),2*raw.size());
        assert(stream);
        for(bool preview:{false,true}){
            if(!(preview?plainDNGPreview(path.c_str(),plane):plainDNG(path.c_str(),plane,&stop))){
                std::cerr<<"Unexpected failure: "<<path<<"\n";
                return 1;
            }
            unsigned step=preview?std::max(1u,std::max(w,h)/928):1;
            assert(plane.width==(step==1?w:w/(2*step)*2) && plane.height==(step==1?h:h/(2*step)*2));
            assert(plane.width==plane.rawWidth && plane.height==plane.rawHeight);
            assert(plane.codec=="DNG" && plane.bits==depth && plane.flip==6);
            assert(plane.iso==0); // All of these fixtures omit the sensitivity.
            assert(plane.encoding==(compression==7?"无损 JPEG":compression!=1?"无损 Deflate":depth==16?"未压缩":"位打包"));
            assert(plane.white==(1u<<depth)-1 && plane.fixedWhite);
            for(unsigned i=0,green=1;i<4;++i){
                unsigned channel=phase[i];
                if(channel==1){channel=green;green=3;}
                assert(plane.phases[i]==channel && plane.black[channel]==64+i);
            }
            auto source=[&](unsigned index){return index/2*2*step+index%2;};
            for(unsigned y=0;y<plane.height;y++){
                for(unsigned x=0;x<plane.width;x++){
                    if(raw[size_t(source(y))*w+source(x)]!=plane.pixels.get()[size_t(y)*plane.width+x]){
                        std::cerr<<"Mismatch: "<<path<<" x="<<x<<" y="<<y<<" preview="<<preview<<"\n";
                        return 1;
                    }
                    ++samples;
                }
            }
        }
        ++good;
    }
    std::cout<<"DNG: "<<good<<" valid images, "<<samples<<" samples verified, "
             <<rejected<<" unsupported/damaged images rejected, "<<good+rejected<<" cancellations\n";
    return good>=44 && rejected>=22?0:1;
}
