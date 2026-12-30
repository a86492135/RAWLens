// RawLens for macOS • GPL-3.0-only
// Independent classic TIFF container reader. Never decode a JPEG as sensor data.
#include "NativePlane.h"
#include "SonyARW.h"
#include "BanyanNikon.h"
#include "HEPlane.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
using Clock=std::chrono::steady_clock;
using Bytes=std::vector<uint8_t>;
using U=uint32_t;

struct File {
    int fd;
    uint64_t size=0;
    Bytes head;
    explicit File(const char* path):fd(path?open(path,O_RDONLY|O_CLOEXEC|O_NONBLOCK):-1){}
    File(const File&)=delete;
    ~File(){if(fd>=0)close(fd);}
    bool start(size_t needed){
        struct stat s{};
        if(fd<0 || fstat(fd,&s) || !S_ISREG(s.st_mode) || s.st_size<8 || s.st_size>UINT32_MAX)return false;
        size=uint64_t(s.st_size);
        Bytes init(std::min<uint64_t>(needed,size));
        if(!read(0,init.data(),init.size()))return false;
        head.swap(init);
        return true;
    }
    bool valid(uint64_t pos,size_t n) const {return pos<=size && n<=size-pos;}
    bool read(uint64_t pos,void *dst,size_t n) const {
        if(!valid(pos,n))return false;
        if(pos+n<=head.size()){std::memcpy(dst,head.data()+pos,n);return true;}
        size_t done=0;
        while(done<n){
            auto got=pread(fd,static_cast<uint8_t*>(dst)+done,n-done,pos+done);
            if(got<0 && errno==EINTR)continue;
            if(got<=0)return false;
            done+=size_t(got);
        }
        return true;
    }
};

struct TIFF {
    const File &f;
    uint64_t base,limit;
    bool little=true;
    U first=0;
    explicit TIFF(const File &file):f(file),base(0),limit(file.size){}
    U word(const uint8_t *b)const {return little?b[0]+256u*b[1]:b[1]+256u*b[0];}
    U wide(const uint8_t *b)const {return little?word(b)+(word(b+2)<<16):word(b+2)+(word(b)<<16);}
    bool read(uint64_t pos,void *dst,size_t n) const {
        return pos>=base && pos<=limit && n<=limit-pos && f.read(pos,dst,n);
    }
    bool open(){
        uint8_t sig[8];
        if(!read(base,sig,8) || sig[0]!=sig[1] || (sig[0]!='I' && sig[0]!='M'))return false;
        little=sig[0]=='I';first=wide(sig+4);
        return first>=8 && word(sig+2)==42;
    }
};
struct Field {
    U type=0,count=0;
    uint64_t pos=0,bytes=0;
    const uint8_t *inlineData=nullptr;
};
struct Dir {
    const TIFF &t;
    Bytes entries;
    uint64_t offset=0;
    U next=0;
    explicit Dir(const TIFF &in):t(in){}
    bool load(U relative){
        offset=t.base+relative;
        uint8_t data[2];
        if(relative<8 || !t.read(offset,data,2))return false;
        U n=t.word(data);
        if(!n || n>1024)return false;
        entries.resize(n*12+4);
        if(!t.read(offset+2,entries.data(),entries.size()))return false;
        next=t.wide(entries.data()+12*n);
        return true;
    }
    Field get(U id)const{
        Field out{};
        constexpr unsigned units[]={0,1,1,2,4,8,1,1,2,4,8,4,8,4};
        for(size_t j=0;j+12<=entries.size();j+=12){
            auto *e=entries.data()+j;
            if(t.word(e)!=id)continue;
            if(out.type)return {}; // ambiguous directory
            U ty=t.word(e+2),count=t.wide(e+4);
            if(!ty || ty>=std::size(units) || !count)return {};
            uint64_t bytes=uint64_t(count)*units[ty];
            uint64_t pos=bytes>4?t.base+t.wide(e+8):offset+2+j+8;
            if(pos<t.base || pos>t.limit || bytes>t.limit-pos)return {};
            out={ty,count,pos,bytes,bytes<=4 ? e+8:nullptr};
        }
        return out;
    }
    U num(U tag,U i=0)const{
        Field x=get(tag);
        if(i>=x.count || !(x.type==1 || x.type==3 || x.type==4 || x.type==8 || x.type==13))return 0;
        uint8_t b[4];size_t w=x.bytes/x.count;
        const uint8_t *src=b;
        if(x.inlineData)src=x.inlineData+i*w;
        else if(!t.read(x.pos+i*w,b,w))return 0;
        return w==4?t.wide(src):w==2?t.word(src):src[0];
    }
    U one(U tag)const {return get(tag).count==1?num(tag):0;}
    float ratio(U tag,U i)const{
        Field x=get(tag);
        uint8_t b[8];
        if(x.type!=5 || i>=x.count || !t.read(x.pos+8*i,b,8) || !t.wide(b+4))return 0;
        return float(t.wide(b))/t.wide(b+4);
    }
    Bytes data(U tag,unsigned max)const {
        Field x=get(tag); if(x.bytes>max || !x.bytes)return {};
        if(x.inlineData)return Bytes(x.inlineData,x.inlineData+x.bytes);
        Bytes b(x.bytes);
        if(!t.read(x.pos,b.data(),b.size()))return {};
        return b;
    }
    std::string text(U tag)const{
        if(get(tag).type!=2)return {};
        auto b=data(tag,128);
        auto last=std::find(b.begin(),b.end(),uint8_t(0));
        while(last!=b.begin() && last[-1]==' ')--last;
        return std::string(b.begin(),last);
    }
    int flip()const{
        constexpr int orient[]={0,0,1,3,2,4,6,7,5};
        U v=one(274);return v<9?orient[v]:0;
    }
};

using NikonMode=banyan_he_detail::Mode;
bool info(const Dir &root,NativeTags &tags,NativePlane *plane,U &predictors,NikonMode* mode=nullptr){
    tags.flip=root.flip();
    tags.xmp=root.data(700,1024*1024);
    Dir exif(root.t);
    if(!exif.load(root.one(34665)))return plane==nullptr;
    U iso=exif.one(34855);
    if(!iso || iso>=65535)iso=exif.one(34866);
    if(plane){
        plane->iso=iso;
        plane->lens=exif.text(42036);plane->date=exif.text(36867);
        plane->software=root.text(305);plane->artist=root.text(315);
        plane->focal=exif.ratio(37386,0);plane->aperture=exif.ratio(33437,0);
        plane->shutter=exif.ratio(33434,0);plane->focal35=exif.one(41989);
    }
    auto note=exif.get(37500);
    if(note.type!=7 || note.bytes<18)return plane==nullptr;
    TIFF maker=root.t;
    Dir mn(maker);
    uint8_t b[12];
    if(!root.t.read(note.pos,b,12))return false;
    auto make=root.text(271);
    maker.limit=note.pos+note.bytes;
    if(make=="SONY"){
        U prefix=!std::memcmp(b,"SONY DSC ",9)?12:0;
        if(note.pos+prefix>UINT32_MAX || !mn.load(U(note.pos+prefix)))return plane==nullptr;
        auto focus=mn.get(0x2027);
        if(focus.type==3 && focus.count==4 && focus.pos>=note.pos)tags.af=mn.data(0x2027,8);
    }else if(make=="NIKON CORPORATION" && !std::memcmp(b,"Nikon\0\2",7)){
        maker.base=note.pos+10;
        if(!maker.open() || !mn.load(maker.first))return false;
        if(mn.get(0xb7).bytes>=54)tags.af=mn.data(0xb7,4096);
        if(mn.get(0x1b).count==7)for(U i=0;i<7;i++)tags.sensorCrop[i]=mn.num(0x1b,i);
        if(mn.get(0x45).count==4)for(U i=0;i<4;i++)tags.inset[i]=mn.num(0x45,i);
        if(plane){
            if(!maker.little || mn.get(12).count!=4 || mn.get(0x3d).count!=4 ||
               mn.get(0x3d).type!=3)return false;
            // MakerNote 0x000c records R, B, G1, G2. Black levels in
            // 0x003d follow the physical rows (R, G1, G2, B).
            constexpr int wbOrder[]={0,2,1,3},blackOrder[]={0,1,3,2};
            for(U k=0;k<4;k++){
                plane->wb[k]=mn.ratio(12,wbOrder[k]);
                plane->black[k]=mn.num(0x3d,blackOrder[k]);
            }
            if(mode){
                const auto record=mn.get(0x51);
                uint8_t data[24];
                if(record.type==7 && record.bytes==sizeof data && maker.read(record.pos,data,sizeof data))
                    *mode=banyan_he_detail::recordingMode(data,sizeof data);
            }
            auto seeds=mn.get(0x96);
            if(seeds.type==7 && seeds.bytes>=10)predictors=U(seeds.pos);
        }
    }
    tags.little=maker.little;
    return true;
}

bool layout(const Dir &root,Dir &raw){
    auto children=root.get(330);
    if(children.count>16 || root.get(0xc612).type)return false;
    U target=0;
    for(U i=0;i<children.count;i++){
        Dir sub(root.t);
        U off=root.num(330,i);
        if(!sub.load(off))return false;
        if(sub.one(262)==32803 && sub.one(254)==0){
            if(target)return false;
            target=off;
        }
    }
    return target && raw.load(target) && raw.one(258)==14 && raw.one(277)==1 &&
        raw.one(284)==1 && raw.get(0x828d).count==2 && raw.num(0x828d)==2 &&
        raw.num(0x828d,1)==2 && raw.data(0x828e,4)==Bytes{0,1,1,2};
}

// Camera-to-linear-sRGB response of the three camera profiles, measured
// from the 3.5 test frames. Keep the same neutral axis and colour reference
// across the decoder change. Uncalibrated models go to the system decoder.
bool profile(NativePlane &p, const Dir &root, const Dir &raw, bool sony, bool he){
    constexpr float rgb[][3][3]={
        {{1.39538944f,-.19328411f,-.20210527f},{-.14077504f,1.51919413f,-.37841910f},{-.00481748f,-.37460110f,1.37941861f}},
        {{1.39310086f,-.21568689f,-.17741396f},{-.13636345f,1.47863579f,-.34227228f},{-.02561213f,-.32102650f,1.34663868f}},
        {{1.22789288f,-.06097640f,-.16691650f},{-.13027762f,1.44291890f,-.31264120f},{-.03516128f,-.26508099f,1.30024230f}}
    };
    U i=0;
    auto model=root.text(272);
    p.flip=unsigned(p.tags.flip);
    p.width=p.rawWidth;p.height=p.rawHeight;
    if(sony){
        if(model!="ILCE-1M2" || raw.get(0x7310).count!=4 || raw.get(0x7313).count!=4 ||
           raw.get(0x7310).type!=3 || raw.get(0x7313).type!=8 ||
           raw.get(0x7038).count!=2 || raw.num(0x7038)!=8664 || raw.num(0x7038,1)!=5784 ||
           p.rawWidth!=8704 || p.rawHeight!=6144)return false;
        p.make="SONY";p.model=model;p.codec="ARW";
        // Ignore the four masked right-edge columns in the active region.
        p.width=raw.num(0x7038)-4;p.height=raw.num(0x7038,1);
        p.white=raw.one(0xc61d);
        constexpr int order[]={0,1,3,2};
        for(U k=0;k<4;k++){
            p.black[k]=raw.num(0x7310,order[k]);
            p.wb[k]=float(raw.num(0x7313,order[k]));
        }
    }else{
        if(model!="NIKON Z 8" && model!="NIKON Z 9")return false;
        i=model=="NIKON Z 8"?1:2;
        p.make="Nikon";p.model=model.substr(6);p.codec=he?"NEF HE":"NEF 无损";
        p.white=16383;
        if(he){
            auto c=p.tags.inset;
            if(c[2]<32 || c[3]<32 || c[2]>p.rawWidth || c[3]>p.rawHeight ||
               p.rawWidth-c[2]>128 || p.rawHeight-c[3]>128 || c[0]>p.rawWidth-c[2] ||
               c[1]>p.rawHeight-c[3] || ((c[0]|c[1]|c[2]|c[3]) & 1))return false;
            p.left=c[0];p.top=c[1];p.width=c[2];p.height=c[3];
        }
    }
    if(p.white>16383 || !p.iso || p.iso>4096000)return false;
    for(U k=0;k<4;k++)
        if(p.black[k]>=p.white || !(p.wb[k]>.02f && p.wb[k]<32768.f))return false;
    p.phases[0]=0;p.phases[1]=1;p.phases[2]=3;p.phases[3]=2;
    std::memcpy(p.matrix,rgb[i],sizeof p.matrix);
    return true;
}

// Locate the JPEG start-of-frame marker without decoding pixels or scanning
// the entropy stream. Metadata-heavy previews may have multiple APP segments.
unsigned jpegEdge(const File &f,uint64_t start,U length){
    if(length<16 || length>(48u<<20) || !f.valid(start,length))return 0;
    uint8_t b[10];
    if(!f.read(start,b,2) || b[0]!=0xff || b[1]!=0xd8)return 0;
    U pos=2;
    for(unsigned i=0;i<96 && pos+10<=length;++i){
        if(!f.read(start+pos,b,10) || b[0]!=0xff)return 0;
        if(b[1]==0xff){++pos;continue;}
        if(b[1]==0xda || b[1]==0xd9)return 0;
        U n=256u*b[2]+b[3];
        if(n<2 || pos+2+n>length)return 0;
        if(b[1]==0xc0 || b[1]==0xc1 || b[1]==0xc2){
            U h=256u*b[5]+b[6],w=256u*b[7]+b[8];
            if(n<8 || b[4]!=8 || std::min(w,h)<32 || uint64_t(w)*h>140000000)return 0;
            return std::max(w,h);
        }
        pos+=2+n;
    }
    return 0;
}
} // namespace

bool nativeTags(const char *path, NativeTags &out) try {
    File f(path);
    if(!f.start(8192))return false;
    TIFF t(f);Dir root(t);
    NativeTags tags;U offset=0;
    if(!t.open() || !root.load(t.first) || !info(root,tags,nullptr,offset))return false;
    out=std::move(tags);return true;
}catch(...){return false;}

bool nativePreview(const char *path,uint64_t &offset,size_t &length,int &flip,int edge) try {
    File f(path);
    if(!f.start(4096))return false;
    TIFF t(f);Dir root(t);
    if(!t.open() || !root.load(t.first))return false;
    U best=0,start=0,bytes=0;
    U target=(edge>0 && edge<=1900)?U(std::min(edge,1500)):UINT32_MAX;
    auto candidate=[&](const Dir &d){
        U relative=d.one(513),size=d.one(514);
        uint64_t pos=d.t.base+relative;
        if(!relative || !size || pos>=d.t.limit || size>d.t.limit-pos)return;
        U n=jpegEdge(f,pos,size); if(!n)return;
        if((best<target && n>best) || (best>=target && n>=target && n<best)){
            best=n;start=U(pos);bytes=size;
        }
    };
    candidate(root);
    // A NEF stores its 640 px JPEG inside the Nikon MakerNote. Prefer
    // that level on the filmstrip to avoid fetching the full-size JPEG.
    if(target>best && target<=640 && root.text(271)=="NIKON CORPORATION"){
        Dir exif(t);
        if(exif.load(root.one(34665))){
            auto note=exif.get(37500);
            uint8_t sig[7];
            if(note.type==7 && note.bytes>=18 && t.read(note.pos,sig,7) &&
               !std::memcmp(sig,"Nikon\0\2",7)){
                TIFF maker=t;
                maker.base=note.pos+10;maker.limit=note.pos+note.bytes;
                Dir mn(maker),thumb(maker);
                if(maker.open() && mn.load(maker.first) && thumb.load(mn.one(17)))candidate(thumb);
            }
        }
    }
    auto enough=[&](){return best>=target && best<=std::max(target*2u,640u);};
    for(U next=root.next,i=0;next && i<4 && !enough();i++){
        Dir sub(t);
        if(!sub.load(next))break;
        candidate(sub);next=sub.next;
    }
    U n=root.get(330).count;
    if(n<=16)for(U i=0;i<n && !enough();i++){
        Dir sub(t);
        if(sub.load(root.num(330,i)))candidate(sub);
    }
    if(!best)return false;
    offset=start;length=bytes;flip=root.flip();return true;
}catch(...){return false;}

bool readNativePlane(const char *path,NativePlane &out,const std::atomic<int>* cancel) try {
    auto start=Clock::now();
    auto stop=[&](size_t=0,size_t=0){return cancel && cancel->load(std::memory_order_relaxed);};
    if(stop())return false;
    File f(path);
    if(!f.start(8192))return false;
    TIFF t(f);Dir root(t),raw(t);
    if(!t.open() || !t.little || !root.load(t.first))return false;
    const auto make=root.text(271);
    const bool sony=make=="SONY";
    if(!sony && make!="NIKON CORPORATION")return false;
    if(!layout(root,raw) || stop())return false;
    NativePlane p;
    p.rawWidth=raw.one(256);p.rawHeight=raw.one(257);
    const unsigned w=p.rawWidth,h=p.rawHeight;
    if(w<32 || h<32 || w>16384 || h>16384 || ((w|h)&1) || uint64_t(w)*h>64000000)return false;
    U predictors=0;
    NikonMode mode=NikonMode::unspecified;
    if(!info(root,p.tags,&p,predictors,&mode))return false;
    U strip=raw.one(273),len=raw.one(279);
    auto tile=raw.get(324);
    bool he=false;
    if(sony){
        if(raw.one(259)!=7 || tile.type!=4 || tile.count<4)return false;
    }else{
        uint8_t sig[4];
        if(raw.one(259)!=34713 || raw.one(278)!=h || strip<8 || len<256 ||
           len>uint64_t(w)*h*4 || !f.valid(strip,len) || !f.read(strip,sig,4))return false;
        he=!std::memcmp(sig,"\xff\x10\xff\x50",4);
        // Only the packet header selects the decoder. Do not reinterpret
        // contradictory metadata as a different Nikon compression family.
        if(!banyan_he_detail::consistent(mode,he) || (!he && !predictors))return false;
        p.bits=14;
        if(he)p.encoding=mode==NikonMode::heStar ? "HE*" :
                         mode==NikonMode::he ? "HE" : "高效率（模式未标注）";
    }
    if(!profile(p,root,raw,sony,he) || stop())return false;
    auto opened=Clock::now();
    p.openMs=std::chrono::duration<double,std::milli>(opened-start).count();
    p.pixels=decodeBuffers::Mosaic::take(size_t(w)*h);
    auto read=[&](uint64_t o,void *b,size_t n){return f.read(o,b,n);};
    if(sony){
        if(rlsony::decode<true>(read,stop,f.size,tile.pos,p.pixels.get(),w,h)!=rlsony::Result::complete)return false;
    }else if(he){
        auto data=decodeBuffers::Encoded::take(size_t(len)+16);
        std::memset(data.get()+len,0,16);
        // Both modes have a single, large strip. The file descriptor is
        // shared but pread is positional. Issue disjoint bounded reads and
        // join them before even looking at packet lengths or reconstruction.
        constexpr size_t chunk=1u<<20;
        const size_t n=(size_t(len)+chunk-1)/chunk;
        if(!banyan_he_detail::parallel(n,cancel,[&](size_t i){
            size_t o=i*chunk;
            return read(strip+o,data.get()+o,std::min(chunk,size_t(len)-o));
        }) || stop() || !banyanHE(data.get(),len,p.pixels.get(),w,h,cancel))return false;
    }else{
        if(banyan::nikon::decode(read,stop,f.size,strip,len,predictors,p.pixels.get(),w,h)
           !=banyan::nikon::Result::complete)return false;
    }
    if(stop())return false;
    p.unpackMs=std::chrono::duration<double,std::milli>(Clock::now()-opened).count();
    out=std::move(p);
    return true;
}catch(...){return false;}
