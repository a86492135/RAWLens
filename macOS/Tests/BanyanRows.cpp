// RawLens macOS, GPL-3.0-only. All payloads are synthesized in memory.
// Enable the vendor loader declarations in this test translation unit only.
#ifndef LIBRAW_LIBRARY_BUILD
#define LIBRAW_LIBRARY_BUILD
#endif
#include "../ParallelRaw.h"
#include <cstdio>
#include <vector>

namespace {
using banyan::Decoder;
using banyan::rows::Layout;
using Bytes=std::vector<uint8_t>;
using Pixels=std::vector<uint16_t>;
constexpr unsigned offset=37, height=144;
struct Case {
    Layout layout;
    Decoder decoder;
    unsigned bits, width, order=0x4949, shift=0;
};
struct Fixture {
    Bytes input;
    Pixels expected;
    unsigned stride;
};

// Bypass container identification only. Install an actual vendor loader,
// preserving LibRaw's allocation, hooks, stream position and postprocessing.
struct Select : LibRaw {
    static void loader(LibRaw &raw, Layout layout) {
        auto &load=raw.*(&Select::load_raw);
        auto &maker=raw.imgdata.idata.maker_index;
        switch(layout) {
        case Layout::fuji14:
            maker=LIBRAW_CAMERAMAKER_Fujifilm; load=&Select::fuji_14bit_load_raw; break;
        case Layout::nikon14:
            maker=LIBRAW_CAMERAMAKER_Nikon; load=&Select::nikon_14bit_load_raw; break;
        case Layout::nikon12:
            maker=LIBRAW_CAMERAMAKER_Nikon; load=&Select::nikon_load_padded_packed_raw; break;
        case Layout::pana14: case Layout::pana12:
            maker=LIBRAW_CAMERAMAKER_Panasonic; load=&Select::panasonicC7_load_raw; break;
        case Layout::sonyDelta:
            maker=LIBRAW_CAMERAMAKER_Sony; load=&Select::sony_arw2_load_raw; break;
        case Layout::packed12: case Layout::packed14: load=&Select::packed_load_raw; break;
        case Layout::words: load=&Select::unpacked_load_raw; break;
        default: std::abort();
        }
    }
};

void require(bool ok, const char *what) {
    if (!ok) {
        std::fprintf(stderr,"FAIL Banyan rows: %s\n",what);
        std::abort();
    }
}

// Deliberately write a bit at a time, independent of the packed kernels.
void put(uint8_t *row,unsigned &pos,unsigned value,unsigned n,bool msb=false) {
    for (unsigned i=0;i<n;++i,++pos) {
        unsigned bit=(value>>(msb ? n-1-i : i))&1;
        row[pos/8] |= bit<<(msb ? 7-pos%8 : pos%8);
    }
}
uint16_t curve(unsigned i) { return uint16_t((i*i/2048+3*i+11)&65535); }

void sonyBlock(uint8_t *dst,uint16_t *samples,unsigned seed) {
    constexpr unsigned spans[]{0,127,128,255,256,511,512,1023,1024,2047};
    unsigned span=spans[seed%10], lo=span==2047 ? 0 : 493, hi=lo+span;
    unsigned peak=seed%16, trough=(peak+7)%16, pos=0, scale=1;
    while (span/scale>=128) scale*=2;
    put(dst,pos,hi,11); put(dst,pos,lo,11);
    put(dst,pos,peak,4); put(dst,pos,trough,4);
    for (unsigned i=0;i<16;++i) {
        unsigned v=i==peak ? hi : lo;
        if (i!=peak && i!=trough) {
            const unsigned delta=(i*31+seed*67)%128;
            put(dst,pos,delta,7);
            v=std::min(2047u,lo+delta*scale);
        }
        samples[i*2]=curve(2*v);
    }
    require(pos==128,"ARW2 fixture length");
}

Fixture encode(const Case &c) {
    const unsigned w=c.width;
    unsigned stride=w*c.bits/8;
    if (c.layout==Layout::sonyDelta) stride=w;
    if (c.layout==Layout::words) stride=2*w;
    if (c.layout==Layout::nikon12 || c.layout==Layout::nikon14) stride=(stride+15)&~15u;
    if (c.layout==Layout::pana14) stride=w/9*16;
    if (c.layout==Layout::pana12) stride=w/10*16;
    Fixture f{Bytes(offset+stride*height),Pixels(w*height),stride};
    std::fill_n(f.input.begin(),offset,0x97);
    unsigned seed=0x12345678;
    for (unsigned y=0;y<height;++y) {
        auto row=f.input.data()+offset+y*stride;
        auto values=f.expected.data()+y*w;
        if (c.layout==Layout::sonyDelta) {
            for (unsigned x=0;x<w;x+=32) {
                sonyBlock(row+x,values+x,y+x/16);
                sonyBlock(row+x+16,values+x+1,y+x/16+1);
            }
            continue;
        }
        const bool msb=c.layout==Layout::packed12 || c.layout==Layout::packed14 ||
                       c.layout==Layout::fuji14 || c.order==0x4d4d;
        unsigned pos=0;
        for (unsigned x=0;x<w;++x) {
            seed=1664525u*seed+1013904223u;
            values[x]=x==0 ? 0 : x==1 ? (1u<<c.bits)-1 : seed>>(32-c.bits);
            put(row,pos,(values[x]<<c.shift)|((1u<<c.shift)-1),
                c.layout==Layout::words ? 16 : c.bits,msb);
            if (c.layout==Layout::pana14 && x%9==8) put(row,pos,3,2);
            if (c.layout==Layout::pana12 && x%10==9) put(row,pos,0xcd,8);
        }
        require(pos%8==0 && pos/8<=stride,"packed fixture length");
        std::fill(row+pos/8,row+stride,0xbe);
        if (c.layout==Layout::fuji14)
            for (unsigned i=0;i<stride;i+=4) std::reverse(row+i,row+i+4);
    }
    return f;
}

enum class Mode { baseline, fast, cancel, shortRead, wrongSize, opticalBlack };
void check(const Case &c, const Fixture &f, Mode mode) {
    const bool compat=mode==Mode::baseline;
    if (compat) setenv("RAWLENS_BANYAN_COMPAT","1",1);
    else unsetenv("RAWLENS_BANYAN_COMPAT");
    LibRaw_buffer_datastream input(f.input.data(),f.input.size()-(mode==Mode::shortRead));
    auto raw=std::make_unique<ParallelRaw>();
    Select::loader(*raw,c.layout);
    auto &d=raw->imgdata;
    auto &s=d.sizes;
    auto &state=*raw->get_internal_data_pointer();
    d.progress_flags=LIBRAW_PROGRESS_IDENTIFY|LIBRAW_PROGRESS_OPEN;
    d.idata.colors=3;
    d.idata.raw_count=1;
    d.idata.filters=0x94949494;
    s.raw_width=s.width=c.width;
    s.raw_height=s.height=height;
    s.raw_pitch=c.width*2;
    if (mode==Mode::opticalBlack) { s.left_margin=1; --s.width; }
    d.color.maximum=(1u<<c.bits)-1;
    if (c.layout==Layout::sonyDelta)
        for (unsigned i=0;i<4096;++i) d.color.curve[i]=curve(i);
    state.internal_data.input=&input;
    state.internal_data.input_internal=0;
    auto &u=state.unpacker_data;
    u.order=c.order;
    u.tiff_bps=c.bits;
    u.load_flags=c.shift;
    u.data_offset=offset;
    u.data_size=f.stride*height+(mode==Mode::wrongSize);
    if (c.layout==Layout::pana12 || c.layout==Layout::pana14) {
        u.pana_encoding=7; u.pana_bpp=c.bits;
    }
    if (mode==Mode::cancel) {
        raw->set_progress_handler([](void *,LibRaw_progress stage,int i,int total) -> int {
            return stage==LIBRAW_PROGRESS_LOAD_RAW && total==height && i>0;
        },nullptr);
    }
    const int status=raw->unpack();
    if (mode==Mode::cancel || mode==Mode::shortRead) {
        require(status==(mode==Mode::cancel ? LIBRAW_CANCELLED_BY_CALLBACK : LIBRAW_IO_ERROR),
                "wrong cancellation or truncation status");
        require(raw->decoder()==Decoder::compatibility,"partial decode labelled successful");
        return;
    }
    require(status==LIBRAW_SUCCESS && d.rawdata.raw_image,"unpack");
    require(raw->decoder()==(mode==Mode::fast ? c.decoder : Decoder::compatibility),
            "unexpected decoder path");
    require(input.tell()==INT64(f.input.size()-(c.layout==Layout::words ? 2 : 0)),
            "stream cursor differs from compatibility loader");
    for (unsigned i=0;i<f.expected.size();++i)
        if (d.rawdata.raw_image[i]!=f.expected[i]) {
            std::fprintf(stderr,"%s pixel %u expected %u got %u\n",raw->unpack_function_name(),i,
                         f.expected[i],d.rawdata.raw_image[i]);
            std::abort();
        }
    if (mode==Mode::fast) {
        auto identify=[&] { return banyan::rows::identify(raw->unpack_function_name(),d,state); };
        require(identify().layout==c.layout && identify().rowBytes==f.stride,"layout or stride");
        s.raw_pitch+=2;
        require(identify().layout==Layout::none,"incompatible pitch");
        s.raw_pitch-=2;
        d.idata.dng_version=1;
        require(identify().layout==Layout::none,"DNG misclassified");
        d.idata.dng_version=0;
        if (c.layout==Layout::sonyDelta) {
            // Coincident anchors leave the residual field ambiguous.
            uint8_t damaged[16]{};
            uint16_t scratch[32]{};
            require(!banyan::rows::sony16(damaged,scratch,d.color.curve),"ambiguous ARW2 anchors");
            d.rawparams.specials=LIBRAW_RAWSPECIAL_SONYARW2_BASEONLY;
            require(identify().layout==Layout::none,"ARW2 diagnostic mode");
            d.rawparams.specials=0;
        }
        d.idata.raw_count=2;
        require(identify().layout==Layout::none,"multi-frame misclassified");
    }
}
} // namespace

int main() {
    const Case cases[]{
        {Layout::fuji14,Decoder::fuji14,14,528},
        {Layout::nikon14,Decoder::nikonPacked,14,524},
        {Layout::nikon12,Decoder::nikonPacked,12,1350},
        {Layout::pana14,Decoder::panasonicC7,14,540},
        {Layout::pana12,Decoder::panasonicC7,12,530},
        {Layout::sonyDelta,Decoder::sonyDelta,11,544},
        {Layout::packed12,Decoder::packed,12,526},
        {Layout::packed14,Decoder::packed,14,524},
        {Layout::words,Decoder::words,16,519},
        {Layout::words,Decoder::words,16,519,0x4d4d},
        {Layout::words,Decoder::words,12,519,0x4d4d,4},
    };
    for (auto c:cases) {
        auto f=encode(c);
        for (auto mode:{Mode::baseline,Mode::fast,Mode::wrongSize,Mode::cancel,Mode::shortRead})
            check(c,f,mode);
        std::printf("PASS %s %u-bit order=%04x shift=%u\n",banyan::name(c.decoder),c.bits,c.order,c.shift);
    }
    // Force a fallback *after* the fast path has written the first slab.
    // LibRaw accepts a value outside the active area above white level.
    Case words{Layout::words,Decoder::words,14,519};
    auto f=encode(words);
    f.input[offset+1]=0xff;
    f.expected[0]=0xff00;
    check(words,f,Mode::opticalBlack);
    puts("PASS real vendor loaders, independent pixel values, cancellation, truncation and rewind");
}
