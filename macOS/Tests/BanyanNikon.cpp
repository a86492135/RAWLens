// RawLens for macOS • GPL-3.0-only
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../BanyanNikon.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace banyan::nikon;

// Independent encoder for Nikon F0 14-bit lossless. Includes repeated
// values, both residual signs and every magnitude from zero through 14.
struct Fixture {
    static constexpr unsigned start=64;
    std::vector<uint8_t> file=std::vector<uint8_t>(start);
    std::vector<uint16_t> reference,output;
    unsigned width,height;
    size_t encodedBytes=0;
    int64_t predictors=2;
    unsigned used=0;

    void put(unsigned value,unsigned count){
        for(unsigned i=count;i;i--){
            if(!used)file.push_back(0);
            file.back()|=((value>>(i-1))&1)<<(7-used);
            used=(used+1)&7;
        }
    }
    void emit(int delta){
        static constexpr unsigned prefixes[]={62,126,61,28,12,4,2,0,3,5,13,29,60,254,255};
        static constexpr unsigned lengths[]={6,7,6,5,4,3,3,2,3,3,4,5,6,8,8};
        unsigned width=0;
        for(int m=std::abs(delta);m;m>>=1)++width;
        put(prefixes[width],lengths[width]);
        put(delta<0 ? unsigned(delta)+(1u<<width)-1 : unsigned(delta),width);
    }
    Fixture(unsigned w,unsigned h):reference(w*h),output(w*h),width(w),height(h){
        file[2]=0x46;file[3]=0x30;
        uint16_t seeds[]={2048,1111,4242,5678};
        for(unsigned i=0;i<4;i++){
            file[4+2*i]=uint8_t(seeds[i]);file[5+2*i]=uint8_t(seeds[i]>>8);
        }
        uint32_t randState=1;
        for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++){
            const unsigned i=y*w+x;
            const int pred=x>1 ? reference[i-2] : y>1 ? reference[i-2*w] : seeds[2*y+x];
            randState=randState*1664525u+1013904223u;
            int v=int(randState>>18);
            if(i%31==0)v=pred;
            if(i==0)v=0;
            if(i==2)v=16383;
            reference[i]=uint16_t(v);
            emit(v-pred);
        }
        encodedBytes=file.size()-start;
    }

    Result run(int cancelAt=-1,bool shortRead=false){
        auto read=[&](uint64_t pos,void* dst,size_t n){
            if(pos>file.size() || n>file.size()-pos || (shortRead && pos>=start))return false;
            std::memcpy(dst,file.data()+pos,n);
            return true;
        };
        size_t prev=0;
        auto cancel=[&](size_t i,size_t n){
            assert(prev<=i && i<n);
            prev=i;
            return cancelAt>=0 && i>=unsigned(cancelAt);
        };
        return banyan::nikon::decode(read,cancel,file.size(),start,encodedBytes,predictors,output.data(),width,height);
    }
};

int main(){
    // Cover odd numbers of chunks, partial 4-lane groups, scalar tails,
    // repeated slabs and a row that crosses the slab boundary.
    for(auto w:{2u,10u,126u,862u,2046u}){
        Fixture f(w,607);
        assert(f.run()==Result::complete && f.reference==f.output);
        assert(f.run(0)==Result::cancelled);
        assert(f.run(607)==Result::cancelled);
        assert(f.run(-1,true)==Result::truncated);
        f.predictors=Fixture::start-1;
        assert(f.run()==Result::unsupported);
        f.predictors=2;
        --f.width;
        assert(f.run()==Result::unsupported);
        ++f.width;
        f.file[2]=0x44;
        assert(f.run()==Result::unsupported);
        f.file[2]=0x46;
        assert(f.run()==Result::complete && f.reference==f.output);
        f.file.pop_back();
        assert(f.run()==Result::truncated);
        --f.encodedBytes;
        assert(f.run()==Result::truncated);
    }
    // A constant run may never synchronize. Refuse to guess a boundary.
    std::vector<uint8_t> zeros(lookahead+4,0);
    assert(boundary(zeros.data())==0);
    Fixture f(16,3);
    f.file[4]=0;f.file[5]=0; // The first sample would be negative.
    assert(f.run()==Result::unsupported);
    std::puts("PASS Nikon 14-bit lossless F0, parallel seams, fallback, truncation, cancellation");
}
