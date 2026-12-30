// RawLens for macOS • GPL-3.0-only
// One- and two-tile 14-bit lossless CRX. Every track, component and metadata read is
// bounded by the corresponding container. Other layouts go to the system.
#include "CanonPlane.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
namespace {
using u8=uint8_t;
using Clock=std::chrono::steady_clock;
using Bytes=std::vector<u8>;
unsigned be(const u8*p){uint32_t a;memcpy(&a,p,4);return __builtin_bswap32(a);}
unsigned le(const u8*p){return unsigned(p[0])+(p[1]<<8);}
unsigned little(const u8*p){return le(p)|(le(p+2)<<16);}
struct File{
    int fd;
    uint64_t length=0;
    explicit File(const char *path):fd(open(path,O_RDONLY|O_CLOEXEC)){
        struct stat s{};
        if(fd>=0&&!fstat(fd,&s)&&S_ISREG(s.st_mode)&&s.st_size>0)length=s.st_size;
    }
    ~File(){if(fd>=0)close(fd);}
    bool read(uint64_t at,u8*out,size_t n)const{
        if(at>length||n>length-at)return false;
        while(n){
            ssize_t m=pread(fd,out,n,at);
            if(m<0&&errno==EINTR)continue;
            if(m<=0)return false;
            out+=m;n-=m;at+=m;
        }
        return true;
    }
};
struct Span{
    const u8*p=nullptr;size_t n=0;
    explicit operator bool()const{return n!=0;}
    Span sub(size_t at,size_t len)const{
        return at>n||len>n-at?Span{}:Span{p+at,len};
    }
    size_t locate(const char*name,size_t from=0)const{
        if(from>=n)return n;
        const auto *x=static_cast<const u8*>(memmem(p+from,n-from,name,4));
        return x?size_t(x-p):n;
    }
    Span box(const char*name)const{
        auto i=locate(name);
        if(i<4||i>=n)return {};
        auto bytes=be(p+i-4);
        return bytes<8?Span{}:sub(i+4,bytes-8);
    }
    Span tag(unsigned id)const{
        if(n<10||little(p)!=0x2a4949)return {};
        auto start=little(p+4);
        if(start>n-2)return {};
        auto count=le(p+start);
        if(count>2048||n-start-2<count*12)return {};
        for(unsigned i=0;i<count;i++){
            auto e=p+start+2+i*12;
            if(le(e)!=id)continue;
            unsigned unit=le(e+2)==3?2:le(e+2)==4?4:le(e+2)==5?8:1;
            size_t size=size_t(little(e+4))*unit;
            return size<=4?Span{e+8,size}:sub(little(e+8),size);
        }
        return {};
    }
};
struct Header {
    Bytes header;
    Span boxes,settings;
    bool parse(const File&file,NativeTags&tags){
        header.resize(std::min<uint64_t>(file.length,128*1024));
        if(header.size()<64||!file.read(0,header.data(),header.size())||memcmp(header.data()+4,"ftypcrx ",8))return false;
        boxes={header.data(),header.size()};
        settings=boxes.box("CMT3");
        auto angle=boxes.box("CMT1").tag(274);
        if(angle.n==2&&le(angle.p)<=8)tags.flip="001324675"[le(angle.p)]-'0';
        auto focus=settings.tag(38);
        if(focus&&focus.n<=65535)tags.af.assign(focus.p,focus.p+focus.n);
        auto packet=boxes.box("CMT1").tag(700);
        if(packet)tags.xmp.assign(packet.p,packet.p+packet.n);
        else {
            // The Canon XMP UUID box normally follows the movie metadata.
            constexpr char open[]="<x:xmpmeta",close[]="</x:xmpmeta>";
            auto first=static_cast<const u8*>(memmem(boxes.p,boxes.n,open,sizeof(open)-1));
            if(first){
                auto end=static_cast<const u8*>(memmem(first,boxes.n-(first-boxes.p),close,sizeof(close)-1));
                if(end)tags.xmp.assign(first,end+sizeof(close)-1);
            }
        }
        return true;
    }
    bool track(size_t at,uint64_t&offset,size_t&size)const{
        auto a=boxes.locate("stsz",at),b=boxes.locate("co64",a);
        if(a>=boxes.n||b>=boxes.n||b-a>256||!boxes.sub(b,20)||!boxes.sub(a,20))return false;
        auto l=boxes.p+a,q=boxes.p+b;
        if(be(l+12)!=1||be(q+8)!=1)return false;
        size=be(l+8)?be(l+8):be(l+16);
        offset=uint64_t(be(q+12))<<32|be(q+16);
        return size>0;
    }
};
// Start decoding after one chunk. Ask the filesystem to warm just the
// next chunk while the CPU consumes this one. Do not read ahead past the
// validated component, or force a full band read when scrubbing.
// Each row needs at most 80 bits per column: 63 for the longest escape,
// plus at most 17 for run control (one flag per repeated pixel, a stop
// bit and up to 15 low bits). Also reserve the 8-byte cursor lookahead.
struct BandInput {
    const File& file;
    u8* data;
    uint64_t offset;
    size_t bytes,loaded=0;
    size_t prepare(size_t pos,unsigned width){
        if(loaded<bytes && (pos>>3)+10*width+8>loaded){
            constexpr size_t chunk=1u<<20; // width <= 6000
            size_t amount=std::min(bytes-loaded,chunk);
            if(!file.read(offset+loaded,data+loaded,amount))throw false;
            loaded+=amount;
            if(loaded<bytes){
                // Best effort. File::read always checks the real byte count.
                radvisory next{off_t(offset+loaded),int(std::min(bytes-loaded,chunk))};
                (void)fcntl(file.fd,F_RDADVISE,&next);
            }
        }
        // Partial bands have no padding. Fence off their last eight bytes.
        return (loaded==bytes ? bytes : loaded-8)*8;
    }
};
// MSB-first cursor. Eight padding bytes are locally owned; not a single
// padding bit may finish a symbol. Each component has an independent cursor.
struct Reader{
    const u8 *start;
    size_t limit,pos=0;
    unsigned k=0,rank=0;
    uint64_t head()const{
        uint64_t x;memcpy(&x,start+(pos>>3),8);
        return __builtin_bswap64(x)<<(pos&7);
    }
    unsigned take(unsigned n){
        if(pos+n>limit)throw false;
        unsigned v=unsigned(head()>>(64-n));pos+=n;return v;
    }
    static unsigned power(unsigned r){return r<16?r/4:r<24?r/2-4:r-16;}
    unsigned repeat(unsigned room){
        if(!take(1))return 0;
        unsigned total=1;
        while(take(1)){
            total+=1u<<power(rank);
            if(total>room)return room;
            rank=std::min(31u,rank+1);
            if(total==room)return room;
        }
        unsigned extra=power(rank);
        if(extra)total+=take(extra);
        if(rank)--rank;
        if(total>room)throw false;
        return total;
    }
    // Keep the previous byte-aligned window while fetching the next.
    // Ordinary symbols can start before the new load finishes. At most
    // 36 consumed bits leave 28; a delimiter in the first 12 followed
    // by k <= 15 low bits always fits. Refresh for runs and escapes.
    uint64_t previous=0;
    size_t first=0;
    BandInput *input=nullptr;
    unsigned residual(){
        const size_t shift=pos-first;
        uint64_t bits=previous<<(shift&63u);
        memcpy(&previous,start+(pos>>3),8);
        previous=__builtin_bswap64(previous);
        first=pos&~size_t(7);
        if(__builtin_expect(shift>36 || bits<(uint64_t{1}<<52),0))
            bits=previous<<(pos&7u);
        // A delimiter must occur in the first 42 bits. This also excludes
        // a zero word before counting leading zeros.
        if(bits<(uint64_t{1}<<22))throw false;
        unsigned zeros=__builtin_clzll(bits);
        if(__builtin_expect(zeros==41,0)){
            pos+=42;
            return take(21);
        }
        // The guarded 64-bit window has at least 57 usable bits, including
        // the longest ordinary symbol (40 zeros + delimiter + 15 low bits).
        pos+=size_t(zeros)+(k+1u);
        if(__builtin_expect(pos>limit,0))throw false;
        // Extract the leading one together with the remainder. Its 2^k
        // contribution cancels the unsigned quotient bias even at zeros=0.
        return ((zeros-1u)<<k)+unsigned((bits<<zeros)>>(63-k));
    }
    void adapt(unsigned error){
        // Compute both candidates independently, then select at 3*step.
        // The down-step condition is false at k=0. Clamp the result once.
        unsigned step=1u<<k;
        unsigned lo=k+(error>=(step>>1))-1;
        unsigned hi=k+1+(error>=6*step);
        k=(error>=3*step)?hi:lo;
        if(__builtin_expect(k>15,0))k=15;
    }
    void fill(uint16_t *out,unsigned w,unsigned h,const std::atomic<int>*cancel,
              const std::atomic<bool>*failed=nullptr,unsigned pitch=0){
        if(!pitch)pitch=w*4;
        // The predictor translates by a constant and its gradients are
        // invariant. Keep both rows in sensor units so each sample can go
        // directly to its Bayer position without retraversing the row.
        std::vector<int> row(w*2,8192);
        int *north=row.data(),*here=north+w;
        for(unsigned y=0;y<h;y++){
            if(cancel && cancel->load(std::memory_order_relaxed))throw false;
            if(failed && failed->load(std::memory_order_relaxed))throw false;
            if(input)limit=input->prepare(pos,w);
            int west=north[0];
            unsigned x=0;
            while(x<w){
                int predict=west;
                if(x+1<w && north[x]==north[x+1] && west==north[x]){
                    unsigned count=repeat(w-x);
                    for(unsigned i=x;i<x+count;++i){
                        here[i]=west;
                        out[i*2]=uint16_t(west);
                    }
                    x+=count;if(x==w)break;
                    predict=north[x];
                } else if(y&&x){
                    int up=north[x];
                    predict=std::clamp(west+up-north[x-1],std::min(west,up),std::max(west,up));
                }
                unsigned code=residual();
                int delta=(code&1)?-1-int(code>>1):int(code>>1);
                west=predict+delta;
                if(__builtin_expect(unsigned(west)>16383,0))throw false;
                here[x]=west;
                out[x*2]=uint16_t(west);
                adapt(y&&x+1<w?(code>>1)+unsigned(abs(north[x+1]-north[x])):code);
                ++x;
            }
            if(y+1<h)out+=pitch;
            std::swap(north,here);
        }
        if((input && input->loaded!=input->bytes) || limit-pos>64)throw false;
    }
};
bool profile(const File&file,const Header&hdr,NativePlane&f){
    auto camera=hdr.boxes.box("CMT1").tag(272),iso=hdr.boxes.box("CMT2").tag(34855);
    auto region=hdr.settings.tag(224);
    if(!camera||iso.n!=2||region.n<18)return false;
    std::string name((const char*)camera.p,strnlen((const char*)camera.p,camera.n));
    bool r5=name=="Canon EOS R5 C";
    bool rp=name=="Canon EOS RP";
    if(rp&&(f.rawWidth!=6384||f.rawHeight!=4224))return false;
    if(!rp&&!r5&&name!="Canon EOS R6m2"&&name!="Canon EOS R6 Mark II")return false;
    f.make="Canon";f.model=rp?"EOS RP":r5?"EOS R5 C":"EOS R6 Mark II";f.codec="CR3";f.iso=le(iso.p);
    auto metaExif=hdr.boxes.box("CMT2"),metaRoot=hdr.boxes.box("CMT1");
    auto str=[](Span q){
        return q.n?std::string((const char*)q.p,strnlen((const char*)q.p,std::min<size_t>(q.n,128))):std::string{};
    };
    auto ratio=[](Span q){return q.n==8&&little(q.p+4)?float(little(q.p))/little(q.p+4):0.f;};
    f.lens=str(metaExif.tag(42036));f.date=str(metaExif.tag(36867));
    f.software=str(metaRoot.tag(305));f.artist=str(metaRoot.tag(315));
    f.focal=ratio(metaExif.tag(37386));f.shutter=ratio(metaExif.tag(33434));f.aperture=ratio(metaExif.tag(33437));
    auto equiv=metaExif.tag(41989);if(equiv.n==2)f.focal35=le(equiv.p);
    f.left=le(region.p+10);f.top=le(region.p+12);
    f.width=le(region.p+14)+1-f.left;f.height=le(region.p+16)+1-f.top;
    if(f.left%2||f.top%2||f.left>f.rawWidth||f.top>f.rawHeight||f.width<32||f.height<32||
       f.width>f.rawWidth-f.left||f.height>f.rawHeight-f.top)return false;
    f.flip=f.tags.flip;
    // The CTMD track holds the per-exposure white balance and optical black.
    uint64_t offset;size_t bytes;
    size_t cmp=hdr.boxes.locate("CMP1");
    cmp=hdr.boxes.locate("CMP1",cmp+4);
    if(cmp>=hdr.boxes.n||!hdr.track(hdr.boxes.locate("co64",cmp)+20,offset,bytes)||bytes>4*1024*1024)return false;
    Bytes data(bytes);if(!file.read(offset,data.data(),bytes))return false;
    Span meta{data.data(),bytes},colour;
    for(size_t p=0;(p=meta.locate("II*\0",p))<bytes;p+=4){
        colour=meta.sub(p,bytes-p).tag(0x4001);if(colour)break;
    }
    if(colour.n<740||le(colour.p)!=(rp?18:r5?33:48))return false;
    auto base=colour.p+(rp?71:r5?85:105)*2;
    unsigned idx[]={0,1,3,2};
    for(int i=0;i<4;i++){
        f.phases[i]=idx[i];f.wb[i]=le(base+2*idx[i]);f.black[i]=le(base+516+2*idx[i]);
        if(f.wb[i]<1||f.black[i]>4095)return false;
    }
    f.white=16383;f.bits=14;f.encoding="无损压缩";
    // Invert the row-normalised D65 camera response to linear sRGB.
    // RP uses ColourData 18, not the R5 C or R6 II calibration.
    constexpr float matrix[][3][3]={
        {{1.55951989,-.590161443,.030641513},{-.17704397,1.68540382,-.50835985},{-.025031015,-.496350527,1.5213815}},
        {{1.53509629,-.554579437,.01948309},{-.17334126,1.65275681,-.47941557},{-.01373636,-.4534525,1.46718884}},
        {{1.6195442f,-.6860064f,.0664622f},{-.1338952f,1.5752875f,-.4413922f},{.0128487f,-.5350955f,1.5222468f}}};
    memcpy(f.matrix,matrix[rp?2:r5],sizeof(f.matrix));return true;
}

// Only identify the exact v2, single-tile, three-level wavelet layouts
// checked on the Canon R5, R5 II, R6 II and R50. The first CMP1 may be
// a separate low resolution track. Never classify it as the main image.
constexpr unsigned waveHeader=872;
bool waveletLayout(Span format,Span header,size_t length){
    if(format.n<36 || header.n<waveHeader || length<=waveHeader)return false;
    auto f=format.p;
    unsigned w=be(f+12),h=be(f+16);
    if(memcmp(f,"CMP1",4) || be(f+4)!=0xff100030 || be(f+8)!=0x02000000 ||
       w<32 || h<32 || w>16384 || h>16384 || ((w|h)&1) ||
       w!=be(f+20) || h!=be(f+24) || be(f+28)!=0x0e400300 || be(f+32)!=waveHeader)
        return false;
    auto p=header.p;
    if(be(p)!=0xff110010 || be(p+4)!=length-waveHeader || be(p+8)!=0x4000 ||
       be(p+12)==0 || (be(p+16)>>16)>7 || (be(p+16)&65535))return false;
    // Coarser quantisation is encoded separately. Validate all component
    // and subband boundaries before assigning any C-RAW metadata.
    uint64_t payload=uint64_t(be(p+12))+(be(p+16)>>16);
    for(unsigned c=0;c<4;c++){
        auto component=p+20+212*c;
        if(be(component)!=0xff120008 || be(component+8)!=(0x08000000|(c<<28)))return false;
        uint64_t count=0;
        for(unsigned j=0;j<10;j++){
            auto band=component+12+20*j;
            auto bytes=be(band+4),pad=be(band+16)>>16;
            if(be(band)!=0xff130010 || be(band+8)>>28!=j ||
               !bytes || pad>7 || bytes<=pad || (be(band+16)&65535))return false;
            count+=bytes;
        }
        if(count!=be(component+4))return false;
        payload+=count;
    }
    return payload==length-waveHeader;
}
}
bool canonIsCRaw(const char*path)noexcept try{
    if(!path)return false;
    File file(path);Header hdr;NativeTags tags;
    if(!hdr.parse(file,tags))return false;
    auto boxes=hdr.boxes;
    size_t first=boxes.locate("CMP1");
    if(first>=boxes.n)return false;
    size_t second=boxes.locate("CMP1",first+4);
    auto format=boxes.sub(second,36);
    if(!format || be(format.p+4)!=0xff100030)return false;
    uint64_t at;size_t size;
    if(!hdr.track(second,at,size)||size<=waveHeader || at>file.length || size>file.length-at)return false;
    u8 data[waveHeader];
    return file.read(at,data,sizeof data) && waveletLayout(format,{data,sizeof data},size);
}catch(...){return false;}
bool canonTags(const char*path,NativeTags&tags,uint64_t *offset,size_t *bytes,int edge)try{
    File file(path);Header h;
    if(!h.parse(file,tags))return false;
    if(!offset||!bytes)return true;
    // A CR3 can include a display-size PRVW inside the Canon UUID box.
    // Validate both container lengths and JPEG markers before using it.
    // A full-size fallback must always keep using the large JPEG track.
    if(edge>0 && edge<=1900){
        auto at=h.boxes.locate("PRVW");
        if(at>=36 && h.boxes.sub(at,22)){
            static constexpr u8 uuid[]={0xea,0xf4,0x2b,0x5e,0x1c,0x98,0x4b,0x88,
                                        0xb9,0xfb,0xb7,0xdc,0x40,0x6e,0x4d,0x16};
            const auto p=h.boxes.p+at;
            size_t outer=be(p-36),box=be(p-4),length=be(p+16);
            unsigned w=unsigned(p[10])*256+p[11],height=unsigned(p[12])*256+p[13];
            uint64_t start=at+20;
            u8 end[2];
            if(!memcmp(p-32,"uuid",4) && !memcmp(p-28,uuid,16) &&
               outer>=32 && box>=24 && box<=outer-32 && outer<=file.length-(at-36) &&
               length>=4 && length<=box-24 && length<=(8u<<20) &&
               std::max(w,height)>=unsigned(std::min(edge,1500)) && std::max(w,height)<=4096 &&
               std::min(w,height)>=160 && p[20]==0xff && p[21]==0xd8 &&
               file.read(start+length-2,end,2) && end[0]==0xff && end[1]==0xd9){
                *offset=start;*bytes=length;return true;
            }
        }
    }
    return h.track(0,*offset,*bytes)&&*bytes<=24*1024*1024&&*offset<file.length&&*bytes<=file.length-*offset;
}catch(...){return false;}
bool canonPlane(const char*path,NativePlane&out,const std::atomic<int>*cancel)try{
    if(!path || (cancel && cancel->load(std::memory_order_relaxed)))return false;
    NativePlane f;
    auto start=Clock::now();
    File file(path);Header hdr;
    if(!hdr.parse(file,f.tags))return false;
    auto header=hdr.boxes;
    size_t cmp=header.locate("CMP1",header.locate("CMP1")+4);
    if(!header.sub(cmp,36))return false;
    auto fmt=header.p+cmp;
    f.rawWidth=be(fmt+12);f.rawHeight=be(fmt+16);
    const unsigned tileWidth=be(fmt+20),headerBytes=be(fmt+32);
    if(be(fmt+4)!=0xff000030||be(fmt+8)!=0x01000000||be(fmt+28)!=0x0e400000||
       !tileWidth||tileWidth%2||f.rawWidth%tileWidth||f.rawHeight!=be(fmt+24)||f.rawHeight%2||
       f.rawWidth>12000||f.rawHeight>10000)return false;
    const unsigned tiles=f.rawWidth/tileWidth;
    if((tiles!=1&&tiles!=2) || headerBytes!=((108*tiles+7)&~7u) ||
       !profile(file,hdr,f) || (tiles==2)!=(f.model=="EOS RP"))return false;
    uint64_t pos;size_t length;
    if(!hdr.track(cmp,pos,length)||pos>=file.length||length>file.length-pos||length<headerBytes)return false;
    u8 head[216];
    if(!file.read(pos,head,headerBytes))return false;
    struct Band{uint64_t start;size_t n;};
    Band bands[8];size_t end=headerBytes;
    for(unsigned t=0;t<tiles;t++){
        const auto* tile=head+t*108;
        if(be(tile)!=0xff010008||be(tile+8)!=(t<<16)||be(tile+4)>length-end)return false;
        size_t boundary=end+be(tile+4);
        for(unsigned i=0;i<4;i++){
            const u8*b=tile+12+i*24;unsigned n=be(b+4),pad=b[23];
            if(be(b)!=0xff020008||be(b+8)!=(0x08000000|(i<<28))||be(b+12)!=0xff030008||be(b+16)!=n||
                (be(b+20)>>8)!=0x002000||pad>7||n<=pad||n>boundary-end||n>size_t(tileWidth)*f.rawHeight)return false;
            bands[4*t+i]={pos+end,n-pad};end+=n;
        }
        if(end!=boundary)return false;
    }
    if(end!=length)return false;
    auto opened=Clock::now();
    f.pixels=decodeBuffers::Mosaic::take(size_t(f.rawWidth)*f.rawHeight);
    std::atomic<bool>failed{false};
    auto work=[&](unsigned i)noexcept{
        try{
            auto a=bands[i];
            // Each chunk is overwritten by pread before use. Only the
            // lookahead bytes must be cleared before an unaligned word read.
            auto data=decodeBuffers::Encoded::take(a.n+8);
            memset(data.get()+a.n,0,8);
            BandInput input{file,data.get(),a.start,a.n};
            Reader r{data.get(),8*a.n};
            r.input=&input;
            const unsigned origin=(i/4)*tileWidth+((i>>1)&1)*f.rawWidth+(i&1);
            r.fill(f.pixels.get()+origin,tileWidth/2,f.rawHeight/2,cancel,&failed,2*f.rawWidth);
        }catch(...){failed.store(true);}
    };
    dispatch_apply_f(4*tiles,DISPATCH_APPLY_AUTO,&work,[](void*w,size_t i){(*static_cast<decltype(work)*>(w))(unsigned(i));});
    f.openMs=std::chrono::duration<double,std::milli>(opened-start).count();
    f.unpackMs=std::chrono::duration<double,std::milli>(Clock::now()-opened).count();
    if(failed.load() || (cancel && cancel->load(std::memory_order_relaxed)))return false;
    out=std::move(f);
    return true;
}catch(...){return false;}
