// RawLens for macOS • GPL-3.0-only
// Bounded little-endian Bayer DNG and four-channel ARQ. Unknown processing
// instructions, auxiliary image directories and unsupported calibrations must
// fall back to the system decoder rather than approximating the RAW image.
#include "PlainSensor.h"
#include "DNGLossless.h"
#include <dispatch/dispatch.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

namespace {
using U=uint32_t;
using B=uint8_t;
using Clock=std::chrono::steady_clock;
U le16(const B* b) {return unsigned(b[0])+256u*b[1];}
U le32(const B* b) {return le16(b)+(le16(b+2)<<16);}

struct Item {
    U type=0,count=0;
    const B* p=nullptr;
};
struct Strip {
    int file;
    const std::atomic<int>* stop;
    std::vector<B> meta;
    std::map<U,Item> fields;
    U width=0,height=0,offset=0,bytes=0;
    U precision=0,compression=0,predictor=1;
    bool deflate()const{return compression==8 || compression==32946;}
    struct Block { U start,size,x,y,w,h; };
    std::vector<Block> blocks;

    Strip(const char* path,const std::atomic<int>* cancel):
        file(path ? open(path,O_RDONLY|O_CLOEXEC|O_NONBLOCK):-1),stop(cancel) {}
    ~Strip(){ if(file>=0)close(file); }
    Strip(const Strip&)=delete;
    bool cancelled()const {return stop && stop->load(std::memory_order_relaxed);}
    bool read(U pos,void* dst,size_t n) const {
        auto *p=static_cast<B*>(dst);
        while(n){
            if(cancelled())return false;
            ssize_t k=pread(file,p,std::min<size_t>(n,1u<<20),pos);
            if(k<0 && errno==EINTR)continue;
            if(k<=0)return false;
            p+=k; pos+=U(k); n-=size_t(k);
        }
        return !cancelled();
    }
    Item get(U tag) const {
        auto i=fields.find(tag);
        return i==fields.end() ? Item{} : i->second;
    }
    U number(U tag) const {
        auto t=get(tag);
        if(t.count!=1)return 0;
        if(t.type==3)return le16(t.p);
        return t.type==4 ? le32(t.p) : 0;
    }
    bool optional(U tag,U value)const {
        return !get(tag).p || number(tag)==value;
    }
    static bool integer(Item v,U i,U& result){
        if(i>=v.count)return false;
        if(v.type==3)result=le16(v.p+2*i);
        else if(v.type==4)result=le32(v.p+4*i);
        else if(v.type==5){
            U a=le32(v.p+8*i),b=le32(v.p+8*i+4);
            if(!b || a%b)return false;
            result=a/b;
        }else return false;
        return true;
    }
    bool layout(U end,U fileBytes){
        precision=number(258);
        compression=number(259);
        predictor=get(317).p?number(317):1;
        if((precision!=10 && precision!=12 && precision!=14 && precision!=16) ||
           (compression!=1 && compression!=7 && !deflate()) || number(262)!=32803 ||
           !optional(277,1) || !optional(284,1) || !optional(266,1) || !optional(339,1) ||
           (predictor!=1 && !(deflate() && predictor==2)) || (get(254).p && (get(254).type!=4 ||
           get(254).count!=1 || number(254)!=0)))return false;
        const bool tiled=get(322).p || get(323).p || get(324).p || get(325).p;
        if(tiled && (get(273).p || get(278).p || get(279).p))return false;
        U w=tiled?number(322):width;
        U h=tiled?number(323):(get(278).p?std::min(number(278),height):height);
        if(!w || !h || w>16384 || h>16384 || (tiled && ((w|h)&15)))return false;
        const unsigned columns=(width+w-1)/w,rows=(height+h-1)/h;
        const unsigned n=columns*rows;
        Item positions=get(tiled?324:273),counts=get(tiled?325:279);
        if(n>8192 || positions.count!=n || counts.count!=n ||
           (positions.type!=3 && positions.type!=4) || (counts.type!=3 && counts.type!=4) ||
           uint64_t(columns)*w*(tiled?rows*h:height)>128000000)return false;
        std::vector<std::pair<U,U>> ranges;
        for(U i=0;i<n;i++){
            U start=0,len=0;
            if(!integer(positions,i,start) || !integer(counts,i,len) || start<end ||
               start>=fileBytes || !len || len>fileBytes-start)return false;
            U x=i%columns*w,y=i/columns*h;
            U lines=tiled?h:std::min(h,height-y);
            if(compression==1){
                if(len!=((w*precision+7)/8)*lines)return false;
            }else if(len<(deflate()?8u:32u) || len>256u*1024*1024 || len>uint64_t(w)*lines*8+65536)return false;
            ranges.emplace_back(start,start+len);
            blocks.push_back({start,len,x,y,w,lines});
        }
        // An out-of-order tile directory is legal. Aliased payloads are not
        // accepted. Keep all blocks disjoint from tags and declared values.
        std::sort(ranges.begin(),ranges.end());
        for(U i=1;i<n;i++)if(ranges[i-1].second>ranges[i].first)return false;
        offset=ranges.front().first;
        return true;
    }

    std::string text(U tag)const {
        auto t=get(tag);
        if(t.type!=2 || !t.count || t.count>128 || t.p[t.count-1])return {};
        for(unsigned i=0;i+1<t.count;i++)if(t.p[i]<32 || t.p[i]>126)return {};
        return std::string(reinterpret_cast<const char*>(t.p),t.count-1);
    }
    bool exact(U tag,U type,std::initializer_list<U> values) const {
        auto t=get(tag);
        if(t.type!=type || t.count!=values.size())return false;
        auto p=t.p;
        for(U v:values){
            if((type==1 ? *p : le16(p))!=v)return false;
            p+=type==1 ? 1 : 2;
        }
        return true;
    }
    bool parse(bool dng) {
        struct stat st{};
        if(file<0 || fstat(file,&st) || !S_ISREG(st.st_mode) || st.st_size<14 ||
           st.st_size>1024LL*1024*1024)return false;
        meta.resize(size_t(std::min<off_t>(st.st_size,65536)));
        auto b=meta.data();
        if(!read(0,b,meta.size()) || le32(b)!=0x002a4949 || le32(b+4)!=8)return false;
        U count=le16(b+8),last=14+12*count;
        if(!count || count>64 || last>meta.size() || le32(b+last-4))return false;
        U end=last;
        for(unsigned i=0;i<count;i++){
            auto e=b+10+12*i;
            U tag=le16(e),kind=le16(e+2),n=le32(e+4);
            switch(tag){
                case 256:case 257:case 258:case 259:case 262:case 271:case 272:
                case 273:case 274:case 277:case 278:case 279:case 284:break;
                case 254:case 266:case 282:case 283:case 296:case 305:case 306:case 315:
                case 317:case 322:case 323:case 324:case 325:case 339:case 700:case 33432:
                case 50713:case 33421:case 33422:case 34665:case 34855:case 50706:case 50707:
                case 50708:case 50710:case 50711:case 50714:case 50717:case 50721:
                case 50728:case 50778:if(!dng)return false;break;
                default:return false;
            }
            U size=kind==1 || kind==2 ? 1 : kind==3 ? 2 : kind==4 ? 4 :
                   kind==5 || kind==10 ? 8 : 0;
            U maximum=(tag==273 || tag==279 || tag==324 || tag==325)?8192:tag==700?65536:256;
            if(!size || !n || n>maximum)return false;
            U length=size*n,pos=10+12*i+8;
            if(length>4){
                pos=le32(e+8);
                if(pos<last || pos>meta.size() || length>meta.size()-pos)return false;
                end=std::max(end,pos+length);
            }
            if(!fields.emplace(tag,Item{kind,n,b+pos}).second)return false;
        }
        width=number(256);height=number(257);offset=number(273);bytes=number(279);
        if(width<32 || height<32 || width>16384 || height>16384 ||
           uint64_t(width)*height>100000000)return false;
        if(dng)return layout(end,U(st.st_size));
        return offset>=end && uint64_t(offset)+bytes==uint64_t(st.st_size) &&
               bytes==width*height*8 && number(259)==1 && number(278)==height &&
               number(284)==1 && number(277)==4 && number(262)==32892;
    }
    U iso() const {
        U tag=number(34665);
        if(!tag)return number(34855);
        if(tag>meta.size() || 18>meta.size()-tag || tag+18>offset)return 0;
        auto p=meta.data()+tag;
        U count=le16(p);
        if(!count || count>128 || tag+6+12*count>std::min<size_t>(offset,meta.size()))return 0;
        for(U j=0;j<count;j++){
            auto entry=p+2+12*j;
            if(le16(entry)==34855 && le16(entry+2)==3 && le32(entry+4)==1)return le16(entry+8);
        }
        return 0;
    }
};

// ColorMatrix1 maps XYZ to camera coordinates for the D65 illuminant.
// Compose with sRGB → XYZ, normalize each neutral and invert the 3×3.
bool calibrate(Item color,Item neutral,NativePlane& plane) {
    if(color.type!=10 || color.count!=9 || neutral.type!=5 || neutral.count!=3)return false;
    constexpr double xyz[3][3]={{.4124564,.3575761,.1804375},
                                {.2126729,.7151522,.0721750},
                                {.0193339,.1191920,.9503041}};
    double m[3][3]{};
    for(int i=0;i<3;i++){
        auto n=neutral.p+8*i;
        if(!le32(n) || !le32(n+4))return false;
        plane.wb[i]=float(le32(n+4))/float(le32(n));
        if(plane.wb[i]<.02f || plane.wb[i]>32)return false;
        for(int k=0;k<3;k++){
            auto q=color.p+8*(i*3+k);
            auto den=int32_t(le32(q+4));
            if(den<=0)return false;
            double v=double(int32_t(le32(q)))/den;
            if(std::abs(v)>16)return false;
            for(int j=0;j<3;++j)m[i][j]+=v*xyz[k][j];
        }
        double sum=m[i][0]+m[i][1]+m[i][2];
        if(sum<.01)return false;
        for(double& v:m[i])v/=sum;
    }
    plane.wb[3]=plane.wb[1];
    auto cofactor=[&](int i,int j){
        const auto& a=m[(i+1)%3]; const auto& b=m[(i+2)%3];
        int x=(j+1)%3,y=(j+2)%3;
        return a[x]*b[y]-a[y]*b[x];
    };
    double det=0;
    for(int i=0;i<3;i++)det+=m[0][i]*cofactor(0,i);
    if(std::abs(det)<.0001)return false;
    for(int i=0;i<3;i++)for(int j=0;j<3;j++){
        double v=cofactor(j,i)/det;
        if(std::abs(v)>16)return false;
        plane.matrix[i][j]=float(v);
    }
    return true;
}

// Non-byte-aligned TIFF samples are packed MSB-first and every row
// starts on a byte boundary. The directory has verified the exact size.
void unpack(const B* src,uint16_t* dst,U width,U bits){
    U reservoir=0,left=0,mask=(1u<<bits)-1;
    for(U x=0;x<width;x++){
        while(left<bits){reservoir=(reservoir<<8)|*src++;left+=8;}
        left-=bits;
        dst[x]=uint16_t((reservoir>>left)&mask);
    }
}

// One zlib stream per TIFF strip or tile. Keep the input and output
// windows bounded even for a single compressed full-frame strip. Validate
// the checksum, exact decoded length and absence of trailing streams.
template<class Row,class Stop>
bool inflateBlock(const Strip& s,const Strip::Block& block,std::vector<B>& input,
                  std::vector<B>& output,Row&& row,Stop&& stop){
    struct Inflate {
        z_stream stream{};
        ~Inflate(){if(stream.state)inflateEnd(&stream);}
    } inflater;
    auto& z=inflater.stream;
    if(inflateInit(&z)!=Z_OK)return false;
    const U pitch=(block.w*s.precision+7)/8;
    const U group=std::min(block.h,65536u/pitch);
    input.resize(std::min(block.size,65536u));
    output.resize(group*pitch+1);
    U loaded=0;
    for(U y=0;y<block.h;y+=group){
        const U lines=std::min(group,block.h-y),expected=pitch*lines;
        const bool last=y+lines==block.h;
        z.next_out=output.data();
        // Reserve one extra byte on the final row to detect excess output
        // while permitting inflate to consume the trailer and checksum.
        z.avail_out=expected+unsigned(last);
        while(z.avail_out){
            if(stop())return false;
            if(!z.avail_in && loaded<block.size){
                U amount=std::min(65536u,block.size-loaded);
                if(!s.read(block.start+loaded,input.data(),amount))return false;
                loaded+=amount;
                z.next_in=input.data();
                z.avail_in=amount;
            }
            int result=inflate(&z,Z_NO_FLUSH);
            if(result==Z_STREAM_END){
                if(!last || z.avail_out!=1 || z.avail_in || loaded!=block.size)return false;
                break;
            }
            if(result!=Z_OK || (last && !z.avail_out))return false;
        }
        for(U j=0;j<lines;j++)row(y+j,output.data()+j*pitch);
    }
    return true;
}

bool decodeDNG(const Strip& s,NativePlane& p,U stride){
    const U step=2*stride;
    std::atomic<bool> failed{false};
    auto stop=[&](){return s.cancelled() || failed.load(std::memory_order_relaxed);};
    auto decode=[&](const Strip::Block& b,std::vector<B>& bytes,std::vector<B>& inflated,
                    std::vector<uint16_t>& line){
        const U active=std::min(b.w,s.width-b.x);
        auto store=[&](U row,const uint16_t* data){
            const U y=b.y+row;
            if(y>=s.height)return;
            if(stride==1){
                std::copy_n(data,active,p.pixels.get()+size_t(y)*p.width+b.x);
                return;
            }
            // Select whole 2x2 CFA cells, aligned to the image even when a
            // strip boundary crosses a cell or a tile has padded edge rows.
            if(y%step>1 || y/step>=p.height/2)return;
            auto out=p.pixels.get()+size_t(2*(y/step)+(y&1))*p.width;
            for(U cell=(b.x+step-1)/step;cell<p.width/2 && cell*step+1<b.x+active;cell++){
                U x=cell*step-b.x;
                out[2*cell]=data[x];out[2*cell+1]=data[x+1];
            }
        };
        if(s.compression==7){
            bytes.resize(b.size);
            if(!s.read(b.start,bytes.data(),b.size))return false;
            return dngLossless::decode(bytes,b.w,b.h,s.precision,store,stop);
        }
        if(s.compression==1 && stride==1 && s.precision==16 && b.w==s.width && b.h<=s.height-b.y)
            return s.read(b.start,p.pixels.get()+size_t(b.y)*s.width,b.size);

        const U pitch=(b.w*s.precision+7)/8;
        const U lines=std::min(b.h,s.height-b.y);
        line.resize(b.w);
        auto consume=[&](U row,const B* src){
            if(s.precision==16)std::memcpy(line.data(),src,pitch);
            else unpack(src,line.data(),b.w,s.precision);
            if(s.predictor==2){
                // Single-channel integer TIFF horizontal differencing resets
                // at each row (and each tile), modulo sample precision.
                const U mask=(1u<<s.precision)-1;
                for(U x=1;x<b.w;x++)line[x]=uint16_t((line[x-1]+line[x])&mask);
            }
            store(row,line.data());
        };
        if(s.deflate())return inflateBlock(s,b,bytes,inflated,consume,stop);
        for(U row=0;row<lines;){
            if(stop())return false;
            if(stride>1 && (b.y+row)%step>1){++row;continue;}
            U n=stride==1?std::min(lines-row,64u):std::min(lines-row,2-(b.y+row)%step);
            bytes.resize(size_t(pitch)*n);
            if(!s.read(b.start+row*pitch,bytes.data(),bytes.size()))return false;
            for(U j=0;j<n;j++)consume(row+j,bytes.data()+j*pitch);
            row+=n;
        }
        return true;
    };
    std::atomic<size_t> next{0};
    auto worker=[&]() noexcept {
        try{
            std::vector<B> bytes,inflated;
            std::vector<uint16_t> line;
            while(!stop()){
                auto i=next.fetch_add(1,std::memory_order_relaxed);
                if(i>=s.blocks.size())break;
                if(!decode(s.blocks[i],bytes,inflated,line)){failed.store(true);break;}
            }
        }catch(...){failed.store(true);}
    };
    auto largest=std::max_element(s.blocks.begin(),s.blocks.end(),[](auto a,auto b){return a.size<b.size;});
    const size_t workers=std::min<size_t>(s.blocks.size(),4);
    if(workers>1 && (s.deflate() || (s.compression==7 && largest->size<=8u*1024*1024)) &&
       uint64_t(s.width)*s.height>=512u*512)
        dispatch_apply_f(workers,DISPATCH_APPLY_AUTO,&worker,[](void* ctx,size_t){
            (*static_cast<decltype(worker)*>(ctx))();
        });
    else worker();
    return !stop();
}
}

static bool readDNG(const char* path,NativePlane& out,const std::atomic<int>* cancel,bool reduced) try {
    auto a=Clock::now();
    Strip s(path,cancel);
    if(!s.parse(true) || !s.optional(50711,1) || !s.exact(33421,3,{2,2}) ||
       (s.get(50710).p && !s.exact(50710,1,{0,1,2})) || s.number(50778)!=21)return false;
    auto version=s.get(50706);
    if(version.type!=1 || version.count!=4 || version.p[0]!=1 ||
       version.p[1]<1 || version.p[1]>7 || version.p[2] || version.p[3])return false;
    auto pattern=s.get(33422);
    if(!s.exact(33422,1,{0,1,1,2}) && !s.exact(33422,1,{2,1,1,0}) &&
       !s.exact(33422,1,{1,0,2,1}) && !s.exact(33422,1,{1,2,0,1}))return false;
    NativePlane p;
    if(!calibrate(s.get(50721),s.get(50728),p))return false;
    constexpr U flips[]={0,0,1,3,2,4,6,7,5};
    U orient=s.get(274).p?s.number(274):1;
    if(!orient || orient>8)return false;
    p.tags.flip=int(p.flip=flips[orient]);
    p.width=p.rawWidth=s.width;p.height=p.rawHeight=s.height;
    p.make=s.text(271);p.model=s.text(272);p.codec="DNG";p.bits=s.precision;
    p.encoding=s.deflate()?"无损 Deflate":s.compression==7?"无损 JPEG":s.precision==16?"未压缩":"位打包";
    const U ceiling=(1u<<s.precision)-1;
    p.white=s.get(50717).p?s.number(50717):ceiling;p.fixedWhite=true;
    if(!p.white || p.white>ceiling)return false;
    // Preserve unknown ISO for the EXIF fallback. The renderer applies
    // its own noise-model floor independently of the displayed metadata.
    p.iso=s.iso();
    auto levels=s.get(50714);
    const bool four=s.exact(50713,3,{2,2});
    if(!four && s.get(50713).p && !s.exact(50713,3,{1,1}))return false;
    if((four || levels.p) && levels.count!=(four?4u:1u))return false;
    for(unsigned i=0,green=1;i<4;i++){
        unsigned channel=pattern.p[i];
        if(channel==1){channel=green;green=3;}
        p.phases[i]=channel;
        if(levels.p && !Strip::integer(levels,four?i:0,p.black[channel]))return false;
        if(p.black[channel]>=p.white)return false;
    }
    auto b=Clock::now();
    const U stride=reduced?std::max(1u,std::max(s.width,s.height)/928u):1u;
    if(stride>1){
        p.width=p.rawWidth=s.width/(stride*2)*2;
        p.height=p.rawHeight=s.height/(stride*2)*2;
        if(p.width<32||p.height<32)return false;
    }
    p.pixels=decodeBuffers::Mosaic::take(size_t(p.width)*p.height);
    if(!decodeDNG(s,p,stride))return false;
    p.openMs=std::chrono::duration<double,std::milli>(b-a).count();
    p.unpackMs=std::chrono::duration<double,std::milli>(Clock::now()-b).count();
    out=std::move(p);
    return true;
}catch(...){return false;}

bool plainDNG(const char* path,NativePlane& out,const std::atomic<int>* cancel){
    return readDNG(path,out,cancel,false);
}
bool plainDNGPreview(const char* path,NativePlane& out){
    return readDNG(path,out,nullptr,true);
}

bool plainARQ(const char* path,LinearRaw& out,const std::atomic<int>* cancel) try {
    Strip s(path,cancel);
    if(!s.parse(false) || !s.exact(258,3,{16,16,16,16}) || s.number(274)!=1 ||
       s.text(271)!="SONY" || s.text(272).rfind("ILCE-",0)!=0)return false;
    LinearRaw frame;
    frame.width=int(s.width);frame.height=int(s.height);
    frame.pixels.reset(new LinearPixel[size_t(s.width)*s.height]);
    if(!s.read(s.offset,frame.pixels.get(),s.bytes))return false;
    // A bare four-component ARQ carries R,G1,G2,B and no camera profile.
    // Use a neutral linear RGB approximation only for this minimal layout.
    // Profiled, offset or multi-shot containers never reach this path.
    for(U y=0;y<s.height;y++){
        if(s.cancelled())return false;
        auto row=frame.pixels.get()+size_t(y)*s.width;
        for(U x=0;x<s.width;x++){
            auto& v=row[x];
            float red=v[0],green=.5f*(int(v[1])+v[2]),blue=v[3];
            v[0]=uint16_t(.627404f*red+.329283f*green+.043313f*blue+.5f);
            v[1]=uint16_t(.069097f*red+.919540f*green+.011363f*blue+.5f);
            v[2]=uint16_t(.016391f*red+.088013f*green+.895596f*blue+.5f);
            v[3]=65535;
        }
    }
    out=std::move(frame);
    return true;
}catch(...){return false;}
