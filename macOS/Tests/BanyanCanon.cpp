// RawLens macOS • GPL-3.0-only
// Build this test on its own to exercise the private CRX bit cursor.
#include "../CanonPlane.cpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>

// The first eight bits of the mixed row lie in the old chunk. The next
// five are fetched on demand. Keep the descriptor valid after unlink so
// a short final read can also be simulated without touching a real photo.
static void stagedInput(){
    constexpr size_t chunk=1u<<20,offset=23;
    const char* dir=std::getenv("TMPDIR");
    std::string name=std::string(dir?dir:"/tmp")+"/banyan-crx-XXXXXX";
    int fd=mkstemp(name.data());
    assert(fd>=0);
    const uint8_t mixed[]={0x17,0x78};
    auto written=pwrite(fd,mixed,2,offset+chunk-1);
    File file(name.c_str());
    auto removed=unlink(name.c_str());
    assert(removed==0 && written==2);
    Bytes bytes(chunk+1+8,0);
    auto decode=[&](bool cancel){
        std::fill(bytes.begin(),bytes.begin()+chunk+1,0xff);
        BandInput input{file,bytes.data(),offset,chunk+1};
        assert(input.prepare(0,4)==(chunk-8)*8);
        assert(input.loaded==chunk && bytes[chunk]==0xff);
        Reader cursor{bytes.data(),8*(chunk+1)};
        cursor.input=&input;
        cursor.pos=8*(chunk-1);
        uint16_t pixels[32]{};
        std::atomic<int> stop{cancel?1:0};
        try{cursor.fill(pixels+1,4,2,&stop);}
        catch(...){assert(input.loaded==chunk && !pixels[1]);return false;}
        assert(input.loaded==chunk+1 && cursor.pos==8*(chunk-1)+13);
        for(unsigned i=0;i<32;++i)
            assert(pixels[i]==(i%16<8 && i%2 ? (i==1 ? 8193:8192):0));
        return true;
    };
    assert(decode(false) && !decode(true));
    assert(ftruncate(fd,offset+chunk)==0);
    assert(!decode(false));
    close(fd);
    puts("PASS CRX chunk crossing, cancelled refill and short final read");
}

int main(){
    stagedInput();
    // Flat two-column groups produce an exact zero residual run.
    // Only the two bits '11' are needed to reach the end of each line.
    uint8_t stream[16]={0xff,0xff};
    uint16_t pixels[64]{};
    Reader flat{stream,16};
    flat.fill(pixels,2,8,nullptr);
    for(unsigned y=0;y<8;y++)
        for(unsigned x=0;x<8;x++)
            assert(pixels[y*8+x]==((x==0 || x==2) ? 8192:0));
    for(unsigned bits=0;bits<16;++bits){
        bool rejected=false;
        try{Reader cut{stream,bits};cut.fill(pixels,2,8,nullptr);}catch(...){rejected=true;}
        assert(rejected);
    }
    std::atomic<int> stop{1};
    bool aborted=false;
    try{Reader job{stream,16};job.fill(pixels,2,8,&stop);}catch(...){aborted=true;}
    assert(aborted);
    std::atomic<bool> failed{true};
    aborted=false;
    try{Reader job{stream,16};job.fill(pixels,2,8,nullptr,&failed);}catch(...){aborted=true;}
    assert(aborted);
    // Row 0 has +1, -1 followed by a 2-pixel run. Row 1 starts at the
    // previous row's +1, then emits -1 and a 3-pixel run. Check the odd
    // component in isolation with nonzero sentinels for its neighbours.
    uint8_t mixed[10]={0x17,0x78};
    std::fill_n(pixels,64,65535);
    Reader row{mixed,13};
    row.fill(pixels+1,4,2,nullptr);
    assert(row.pos==13);
    for(unsigned i=0;i<64;i++){
        bool written=i<32 && i%16<8 && i%2;
        assert(pixels[i]==(written ? (i==1 ? 8193 : 8192) : 65535));
    }
    for(unsigned n=0;n<13;++n){
        bool rejected=false;
        try{Reader cut{mixed,n};cut.fill(pixels+1,4,2,nullptr);}catch(...){rejected=true;}
        assert(rejected);
    }
    // Independently encode Rice symbols at a range of bit offsets.
    for(unsigned k=0;k<16;++k)for(unsigned zeros=0;zeros<=40;++zeros){
        uint8_t b[24]{};
        unsigned prefix=(k+zeros)%8;
        unsigned value=(1u<<k)-1;
        for(unsigned j=prefix+zeros;j<=prefix+zeros+k;++j)b[j/8]|=128>>(j%8);
        Reader r{b,prefix+zeros+1+k};r.k=k;r.pos=prefix;
        assert(r.residual()==(zeros<<k)+value && r.pos==r.limit);
    }
    // Each crossing of the adaptation thresholds adds one to k. Include
    // both sides of each transition and the clamped endpoints, 0 and 15.
    for(unsigned k=0;k<16;++k){
        unsigned step=1u<<k;
        for(unsigned e:{0u,step/2,3*step,6*step})for(unsigned error:{e?e-1:0,e,e+1}){
            Reader r{stream,16};r.k=k;r.adapt(error);
            unsigned expected=error<step/2?k-1:error<3*step?k:error<6*step?k+1:k+2;
            assert(r.k==std::min(15u,expected));
        }
    }
    // The escape is 41 zero bits, one delimiter, then 21 literal bits.
    // At every alignment, reject missing payload bits even if lookahead
    // includes the complete symbol. Reject a delimiter one bit too late.
    for(unsigned prefix=0;prefix<8;++prefix){
        uint8_t b[17]{};
        for(unsigned j=prefix+41;j<prefix+63;++j)b[j/8]|=128>>(j%8);
        Reader r{b,prefix+63};r.pos=prefix;
        assert(r.residual()==0x1fffff && r.pos==r.limit);
        for(unsigned n=0;n<63;++n){
            bool rejected=false;
            try{Reader cut{b,prefix+n};cut.pos=prefix;cut.residual();}catch(...){rejected=true;}
            assert(rejected);
        }
        b[(prefix+41)/8]&=~(128>>((prefix+41)%8));
        bool rejected=false;
        try{Reader bad{b,prefix+64};bad.pos=prefix;bad.residual();}catch(...){rejected=true;}
        assert(rejected);
    }
    // Consecutive symbols can reuse a previous word only where the
    // full code fits. Exercise aligned and misaligned boundaries, short
    // codes, escapes, 36-bit lookahead and larger gaps from flat runs.
    for(unsigned gap:{1u,7u,18u,31u,36u,37u,63u,64u,97u})
    for(unsigned zeros:{0u,1u,11u,12u,40u,41u})for(unsigned k=0;k<16;k++){
        uint8_t words[40]={0x80};
        const unsigned len=zeros==41?21:k;
        for(unsigned j=gap+zeros;j<=gap+zeros+len;j++)words[j/8]|=128>>(j%8);
        Reader r{words,gap+zeros+1+len};
        assert(r.residual()==0);
        r.pos=gap;r.k=k;
        assert(r.residual()==(zeros==41?0x1fffffu:((zeros+1)<<k)-1));
        assert(r.pos==r.limit);
        Reader cut{words,r.limit-1};
        assert(cut.residual()==0);
        cut.pos=gap;cut.k=k;
        bool stop=false;
        try{cut.residual();}catch(...){stop=true;}
        assert(stop);
    }
    // Two independently predicted tiles share one mosaic. Exercise
    // both the horizontal tile offset and the full-image row pitch.
    uint16_t tiled[128]{};
    for(unsigned tile=0;tile<2;++tile)for(unsigned c=0;c<4;++c){
        Reader r{tile?mixed:stream,tile?13u:16u};
        r.fill(tiled+8*tile+16*(c/2)+c%2,4,2,nullptr,nullptr,32);
    }
    for(unsigned i=0;i<64;++i){
        const bool topRight=i<32 && (i%16==8||i%16==9);
        assert(tiled[i]==(topRight?8193:8192));
    }
    for(unsigned i=64;i<128;++i)assert(!tiled[i]);
    // This synthetic directory has the same structure as the tested
    // wavelet captures. It is never sufficient to identify the file by
    // extension, by the camera model or by CMP1 alone.
    uint8_t fmt[36]{},head[waveHeader]{};
    auto set=[](uint8_t* q,unsigned n){
        q[0]=n>>24;q[1]=n>>16;q[2]=n>>8;q[3]=n;
    };
    memcpy(fmt,"CMP1",4);set(fmt+4,0xff100030);set(fmt+8,0x02000000);
    set(fmt+12,6188);set(fmt+16,4120);set(fmt+20,6188);set(fmt+24,4120);
    set(fmt+28,0x0e400300);set(fmt+32,waveHeader);
    set(head,0xff110010);set(head+4,328);set(head+8,0x4000);set(head+12,8);
    for(unsigned c=0;c<4;c++){
        auto q=head+20+212*c;
        set(q,0xff120008);set(q+4,80);set(q+8,(c<<28)|0x08000000);
        for(unsigned j=0;j<10;j++){
            auto d=q+12+20*j;
            set(d,0xff130010);set(d+4,8);set(d+8,j<<28);
        }
    }
    auto valid=[&]{return waveletLayout({fmt,sizeof fmt},{head,sizeof head},waveHeader+328);};
    assert(valid() && !canonIsCRaw(nullptr));
    for(unsigned n=0;n<waveHeader;n++)assert(!waveletLayout({fmt,sizeof fmt},{head,n},waveHeader+328));
    for(unsigned n=0;n<sizeof fmt;n++)assert(!waveletLayout({fmt,n},{head,sizeof head},waveHeader+328));
    for(unsigned i:{0,7,9,15,20,27,28,32,39,40,48,836,851}){
        head[i]^=0x80;
        assert(!valid());
        head[i]^=0x80;
    }
    fmt[30]=0;assert(!valid());
    puts("PASS dual-tile Canon pitch, C-RAW v2 recognition and malformed headers");
    puts("PASS CR3 Rice codes and escapes, adaptation, Bayer runs, truncation and cancellation");
}
