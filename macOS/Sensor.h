// RawLens macOS port, adapted from src/ for Apple platforms, 2026-12-22. GPL-3.0-only.
#include <cstring>
using UINT = unsigned;
struct Params{
    UINT w,h,flip,tone;
    UINT black[4];
    float wb[4],rows[3][4];
    UINT nh,ns,sharp,xt,phases[36];
    float white,clipValue;UINT fixedWhite;float floorG;UINT crop[4];
    UINT engine3;
    float noiseRead2,noiseShot,headroom;
};
static_assert(sizeof(Params)==304 && offsetof(Params,engine3)==288);

inline bool fieldProfile(const NativePlane &r){
    return r.model=="ILCE-1M2" && r.width==8660 && r.height==5784 &&
           r.black[0]==512 && r.white==16383 && r.iso>=320 && r.iso<=3200;
}
inline void configure(const DecodeOptions&opt,Params&p,unsigned iso,bool field){
    p.engine3=1; p.tone=2; p.nh=opt.luma;
    p.sharp=opt.sharpen?ClampI(opt.sharpenAmount,0,120):0;
    p.ns=std::clamp(iso,100u,12800u);
    p.crop[3]=opt.chroma?p.ns:0;
    p.sharp|=UINT(SharpenThreshold(iso))<<8;
    p.floorG=iso>=400?std::min(1050.f,5.f*std::sqrt(float(iso)))/65535.f:0.f;
    p.noiseShot=(field?3.03e-7f:3.8e-7f)*p.ns;
    float read=std::max(1.25f/p.white,1.8f*p.noiseShot);
    p.noiseRead2=read*read;
    p.headroom=std::clamp(1.f-2.f*std::sqrt(p.noiseShot+p.noiseRead2),.88f,.98f);
}
inline bool prepare(const NativePlane&r,const DecodeOptions&opt,Params&p){
    if(!r.pixels||r.width<32||r.height<32||r.rawWidth>16384||r.rawHeight>16384||
       r.width>r.rawWidth||r.height>r.rawHeight||r.left>r.rawWidth-r.width||
       r.top>r.rawHeight-r.height||r.flip>7||!r.white||r.white>65535)return false;
    p.w=r.width;p.h=r.height;p.flip=r.flip;p.fixedWhite=r.fixedWhite;
    float largest=0;
    for(int j=0;j<4;j++){
        if(r.phases[j]>3||r.black[j]>=r.white||!std::isfinite(r.wb[j])||r.wb[j]<=0)return false;
        p.phases[j]=r.phases[j];p.black[j]=r.black[j];largest=std::max(largest,r.wb[j]);
    }
    p.white=r.white-*std::min_element(r.black,r.black+4);
    for(int k=0;k<4;k++)p.wb[k]=r.wb[k]/largest;
    p.clipValue=std::min({p.wb[0],p.wb[1],p.wb[2]});
    configure(opt,p,r.iso,fieldProfile(r));
    constexpr double wide[3][3]={{.627452,.329249,.043299},{.069109,.919531,.011360},{.016398,.088030,.895572}};
    for(int a=0;a<3;a++)for(int b=0;b<3;b++){
        for(int k=0;k<3;k++)p.rows[a][b]+=float(wide[a][k]*r.matrix[k][b]);
        if(!std::isfinite(p.rows[a][b]))return false;
    }
    return true;
}
