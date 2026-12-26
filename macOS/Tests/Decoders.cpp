// Keep checks and decoder calls enabled even when built with release flags.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../ParallelRaw.h"
#include <cstdio>
#include <cstdlib>
#include <cassert>
#include <cstring>
#include <memory>
#include <vector>

namespace {
void checkCameraTable() {
    const unsigned need=LIBRAW_CAPS_X3FTOOLS | LIBRAW_CAPS_JPEG | LIBRAW_CAPS_ZLIB;
    const unsigned caps=LibRaw::capabilities();
    assert((caps & need)==need);
    assert(LibRaw::abi_version()==LIBRAW_ABI_VERSION);
    assert(LibRaw::versionNumber()==LIBRAW_VERSION);
    const auto list=LibRaw::cameraList();
    const int count=LibRaw::cameraCount();
    assert(list && count>0 && !list[count]);
    std::printf("PASS %s, %d camera list entries, X3F + JPEG + zlib, DNG SDK %s, GPR SDK %s\n",
        LibRaw::version(),count,caps&LIBRAW_CAPS_DNGSDK ? "on":"off",
        caps&LIBRAW_CAPS_GPRSDK ? "on":"off");
    // Use the linked library, including its compile-time feature switches.
    // Entries are catalog checks, never evidence of physical sample tests.
    static const struct { const char *make,*example; } brands[]{
        {"Canon","EOS R6 Mark II"}, {"Nikon","Z 8"}, {"Sony","ILCE-1M2 (A1 II)"},
        {"FujiFilm","X-T5"}, {"Panasonic","DC-S5"}, {"Olympus","E-M1 Mark III"},
        {"OM Digital Solutions","OM-1"}, {"Pentax","K-1 Mark II"}, {"Ricoh","GR III"},
        {"Leica","M11"}, {"Hasselblad","X2D 100C"}, {"PhaseOne","IQ4 150MP"},
        {"Sigma","SD1"}, {"Samsung","NX1"}, {"DJI","Mavic 3"}, {"Apple","iPhone 15 Pro"},
        {"Leaf","AFi 5"}, {"Mamiya","ZD"}, {"Minolta","DiMAGE A2"},
        {"Kodak","DCS200"}, {"Epson","R-D1"}
    };
    for (auto brand:brands) {
        const size_t length=std::strlen(brand.make);
        int entries=0;
        bool found=false;
        for (int i=0;i<count;i++) {
            const char *name=list[i];
            if (!std::strncmp(name,brand.make,length) && name[length]==' ') {
                entries++;
                if (!std::strcmp(name+length+1,brand.example)) found=true;
            }
        }
        std::printf("CATALOG %s: %d entries, example %s\n",brand.make,entries,brand.example);
        assert(found);
    }
}

template<class T>
void compareRows(const T *a,const T *b,const libraw_image_sizes_t &s,const libraw_image_sizes_t &t) {
    const size_t bytes=size_t(s.raw_width)*sizeof(T);
    assert(a && b && bytes && s.raw_height && s.raw_pitch>=bytes && t.raw_pitch>=bytes);
    for (unsigned y=0;y<s.raw_height;y++)
        assert(!std::memcmp(reinterpret_cast<const unsigned char*>(a)+size_t(y)*s.raw_pitch,
                           reinterpret_cast<const unsigned char*>(b)+size_t(y)*t.raw_pitch,bytes));
}
} // namespace

int main(int argc,char**argv){
    checkCameraTable();
    for(int i=1;i<argc;i++){
        auto reference=std::make_unique<LibRaw>();
        auto parallel=std::make_unique<ParallelRaw>();
        assert(!reference->open_file(argv[i]) && !parallel->open_file(argv[i]));
        // Force the independent serial reader to catch tile placement errors.
        const char *loader=parallel->unpack_function_name();
        assert(loader && reference->unpack_function_name() && !strcmp(loader,reference->unpack_function_name()));
        const bool sony=!strcmp(loader,"sony_ljpeg_load_raw()");
        if(sony) setenv("RAWLENS_SONY_SERIAL","1",1);
        setenv("RAWLENS_BANYAN_COMPAT","1",1);
        assert(!reference->unpack());
        unsetenv("RAWLENS_BANYAN_COMPAT");
        if(sony) unsetenv("RAWLENS_SONY_SERIAL");
        assert(!parallel->unpack());
        if(std::getenv("RAWLENS_REQUIRE_NATIVE_ARW") && sony)assert(parallel->usedSonyDecoder());
        const auto& a=reference->imgdata;
        const auto& b=parallel->imgdata;
        assert(a.idata.maker_index==b.idata.maker_index &&
               !strcmp(a.idata.normalized_make,b.idata.normalized_make) &&
               !strcmp(a.idata.normalized_model,b.idata.normalized_model));
        // Only enforce maker identities for vendor-specific loaders. DNG
        // can come from many cameras, and the extension is not authoritative.
        if(sony || !strcmp(loader,"sony_arw2_load_raw()") || !strcmp(loader,"sony_arq_load_raw()"))
            assert(b.idata.maker_index==LIBRAW_CAMERAMAKER_Sony);
        if(!strcmp(loader,"crxLoadRaw()"))assert(b.idata.maker_index==LIBRAW_CAMERAMAKER_Canon);
        if(!strcmp(loader,"nikon_he_load_raw()"))assert(b.idata.maker_index==LIBRAW_CAMERAMAKER_Nikon);
        assert(a.sizes.raw_width==b.sizes.raw_width && a.sizes.raw_height==b.sizes.raw_height);
        const auto &p=a.rawdata, &q=b.rawdata;
        if(p.raw_image)compareRows(p.raw_image,q.raw_image,a.sizes,b.sizes);
        else if(p.color4_image)compareRows(p.color4_image,q.color4_image,a.sizes,b.sizes);
        else if(p.color3_image)compareRows(p.color3_image,q.color3_image,a.sizes,b.sizes);
        else if(p.float_image)compareRows(p.float_image,q.float_image,a.sizes,b.sizes);
        else if(p.float3_image)compareRows(p.float3_image,q.float3_image,a.sizes,b.sizes);
        else if(p.float4_image)compareRows(p.float4_image,q.float4_image,a.sizes,b.sizes);
        else return 3;
        std::printf("PASS %s %s, %s via %s, %ux%u samples identical\n",
            b.idata.normalized_make[0] ? b.idata.normalized_make : b.idata.make,
            b.idata.normalized_model[0] ? b.idata.normalized_model : b.idata.model,
            loader,banyan::name(parallel->decoder()),b.sizes.raw_width,b.sizes.raw_height);
        if(sony && a.sizes.raw_width%512==0 && a.sizes.raw_height%512==0 &&
           a.sizes.raw_width*a.sizes.raw_height>12*512*512) {
            auto interrupted=std::make_unique<ParallelRaw>();
            assert(!interrupted->open_file(argv[i]));
            bool invoked=false;
            interrupted->set_progress_handler([](void* context,LibRaw_progress phase,int step,int count) -> int {
                if(phase==LIBRAW_PROGRESS_LOAD_RAW && step>0 && count>2) {
                    *static_cast<bool*>(context)=true;
                    return 1;
                }
                return 0;
            },&invoked);
            int status=interrupted->unpack();
            if(invoked)assert(status==LIBRAW_CANCELLED_BY_CALLBACK);
            else assert(status==LIBRAW_SUCCESS); // Unsupported layouts keep the serial reader.
            if(invoked)puts("PASS stopped queued Sony tile reads during unpack");
        }
    }
}
