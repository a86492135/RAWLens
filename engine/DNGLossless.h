// RawLens for Windows, adapted from macOS • GPL-3.0-only
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

// DNG compression 7, lossless sequential SOF3. One complete Huffman-coded
// scan per strip/tile. A split Bayer stream may pack adjacent samples into
// separate components. No resampling, DRI, point transform or shared tables.
namespace dngLossless {
using Byte = uint8_t;
inline unsigned word(const Byte* p) { return unsigned(p[0])*256 + p[1]; }

// Byte stuffing is consumed only in the entropy segment. Once a marker
// appears, any unread bits must already be present in the reservoir.
struct Bits {
    const Byte *p, *end;
    unsigned data=0, left=0;
    bool fill(unsigned count) {
        while(left<count){
            if(p==end)return false;
            const unsigned v=*p;
            if(v==255){
                if(end-p<2 || p[1]!=0)return false;
                ++p;
            }
            ++p;
            data=(data<<8)|v;
            left+=8;
        }
        return true;
    }
    unsigned pop(unsigned n){
        left-=n;
        return (data>>left)&((1u<<n)-1);
    }
    bool complete() const {
        if(left>=8 || (data&((1u<<left)-1))!=((1u<<left)-1))return false;
        return end-p==2 && p[0]==255 && p[1]==217;
    }
};

struct Table {
    const Byte* values=nullptr;
    unsigned first[17]{},count[17]{},base[17]{};
    uint16_t prefix[256]{};
    bool build(const Byte*& p,const Byte* end){
        if(values || end-p<16)return false;
        unsigned n=0,code=0;
        for(unsigned k=1;k<=16;k++){
            first[k]=code;
            count[k]=*p++;
            base[k]=n;
            code+=count[k];
            // No oversubscribed table or all-ones code (scan padding).
            if(code>=(1u<<k))return false;
            code*=2;
            n+=count[k];
        }
        if(!n || n>17 || size_t(end-p)<n)return false;
        values=p;
        unsigned seen=0;
        for(unsigned i=0;i<n;i++){
            const unsigned v=*p++;
            if(v>16 || (seen&(1u<<v)))return false;
            seen|=1u<<v;
        }
        for(unsigned k=1;k<=8;k++)for(unsigned i=0;i<count[k];i++){
            const unsigned at=(first[k]+i)<<(8-k);
            std::fill_n(prefix+at,1u<<(8-k),uint16_t(k*256+values[base[k]+i]));
        }
        return true;
    }
    bool category(Bits& bits,unsigned& result)const{
        if(bits.fill(8)){
            unsigned hit=prefix[(bits.data>>(bits.left-8))&255];
            if(hit){ bits.left-=hit>>8;result=hit&255;return true; }
        }
        unsigned code=0;
        for(unsigned k=1;k<=16;k++){
            if(!bits.fill(1))return false;
            code=2*code+bits.pop(1);
            if(code-first[k]<count[k]){
                result=values[base[k]+code-first[k]];
                return true;
            }
        }
        return false;
    }
};

// For negative odd values JPEG's arithmetic right shift rounds toward
// negative infinity, independent of the host compiler's signed shift.
inline int halfDown(int a){ return a>=0?a/2:-((1-a)/2); }
inline int predict(unsigned method,int a,int b,int c){
    switch(method){
        case 1:return a;
        case 2:return b;
        case 3:return c;
        case 4:return a+b-c;
        case 5:return a+halfDown(b-c);
        case 6:return b+halfDown(a-c);
        default:return (a+b)/2;
    }
}

template<class Store, class Stop>
bool decode(const std::vector<Byte>& input,unsigned width,unsigned height,unsigned precision,
            Store&& store,Stop&& stop){
    if(input.size()<32 || precision<2 || precision>16 || !width || !height)return false;
    const auto end=input.data()+input.size();
    auto p=input.data();
    if(word(p)!=0xffd8)return false;
    p+=2;
    Table tables[4];
    unsigned components=0,method=0;
    Byte id[4]{},selector[4]{};
    for(unsigned i=0;i<48 && end-p>=4;i++){
        if(*p++!=255)return false;
        while(p<end && *p==255)++p;
        if(end-p<3)return false;
        const unsigned type=*p++;
        const unsigned length=word(p);
        if(length<2 || size_t(end-p)<length)return false;
        auto next=p+length;p+=2;
        if(type==0xc3){
            if(components || length<11 || p[0]!=precision || word(p+1)!=height)return false;
            components=p[5];
            if(!components || components>4 || word(p+3)*components!=width ||
                length!=8+3*components)return false;
            for(unsigned j=0;j<components;j++){
                id[j]=p[6+3*j];
                if(p[7+3*j]!=0x11 || p[8+3*j]!=0)return false;
                for(unsigned k=0;k<j;k++)if(id[j]==id[k])return false;
            }
        }else if(type==0xc4){
            if(p==next)return false;
            while(p<next){
                const unsigned key=*p++;
                if(key>3 || !tables[key].build(p,next))return false;
            }
        }else if(type==0xda){
            if(!components || length!=6+2*components || *p++!=components)return false;
            for(unsigned j=0;j<components;j++){
                if(*p++!=id[j])return false;
                const unsigned key=*p++;
                selector[j]=key>>4;
                if((key&15) || selector[j]>3 || !tables[selector[j]].values)return false;
            }
            method=p[0];
            if(method<1 || method>7 || p[1] || p[2])return false;
            p=next;
            break;
        }else if((type<0xe0 || type>0xef) && type!=0xfe)return false;
        p=next;
    }
    if(!method)return false;
    Bits bits{p,end};
    std::vector<uint16_t> rows(size_t(width)*2);
    auto prev=rows.data(),curr=prev+width;
    for(unsigned y=0;y<height;y++){
        if(stop())return false;
        for(unsigned x=0;x<width;x+=components)for(unsigned j=0;j<components;j++){
            unsigned s=0;
            // Interior predictors 4–6 can extrapolate beyond the sample
            // range. Only those differences may need an extra bit. The
            // Huffman table already limits categories to 0 through 16.
            const bool extra=x && y && method>=4 && method<=6;
            if(!tables[selector[j]].category(bits,s) || s>precision+unsigned(extra))return false;
            int delta=0;
            // DNG 1.1+ encodes the most negative 16-bit difference
            // directly as category 16, with no magnitude bits.
            if(s==16)delta=-32768;
            else if(s){
                if(!bits.fill(s))return false;
                delta=int(bits.pop(s));
                if(delta<(1<<(s-1)))delta-=int((1u<<s)-1);
            }
            const unsigned k=x+j;
            int prediction;
            if(!x)prediction=y ? int(prev[k]):1<<(precision-1);
            else if(!y)prediction=curr[k-components];
            else prediction=predict(method,curr[k-components],prev[k],prev[k-components]);
            // JPEG lossless reconstructs modulo 2^16. Do not mask to
            // the sample depth, which could hide an invalid difference.
            const uint16_t sample=uint16_t(prediction+delta);
            if(sample>=(1u<<precision))return false;
            curr[k]=sample;
        }
        store(y,curr);
        std::swap(prev,curr);
    }
    return bits.complete();
}
} // namespace dngLossless
