// RawLens for Windows · GPL-3.0-only
#pragma once
#include "Banyan.h"
#include "NativePlane.h"
#include "CanonPlane.h"
#include "PlainSensor.h"
#include "AFFrame.h"
#include <cstring>

namespace banyan {
// The public path is UTF-8 on every platform. Route by suffix, then require
// the complete container and sensor layout to pass each reader's checks.
inline bool suffix(const char* path,const char* lower) noexcept {
    const char* ext=path?std::strrchr(path,'.'):nullptr;
    if(!ext)return false;
    while(*++ext) {
        auto ch=(*ext>='A'&&*ext<='Z') ? *ext+('a'-'A') : *ext;
        if(ch!=*lower++)return false;
    }
    return *lower==0;
}
inline bool read(const char* path, NativePlane& out, const std::atomic<int>* cancel=nullptr){
    if(!path || (cancel && cancel->load(std::memory_order_relaxed)))return false;
    if(suffix(path,"cr3"))return canonPlane(path,out,cancel);
    if(suffix(path,"dng"))return plainDNG(path,out,cancel);
    return readNativePlane(path,out,cancel);
}
inline bool preview(const char* path,uint64_t& offset,size_t& length,int& flip,int edge){
    if(!path)return false;
    if(!suffix(path,"cr3"))return nativePreview(path,offset,length,flip,edge);
    NativeTags tags;
    if(!canonTags(path,tags,&offset,&length,edge))return false;
    flip=tags.flip;
    return true;
}
inline bool tags(const char* path,NativeTags& out){
    if(!path)return false;
    return suffix(path,"cr3") ? canonTags(path,out) : nativeTags(path,out);
}
inline Decoder identify(const NativePlane& p) noexcept {
    if(p.codec=="ARW")return Decoder::sonyLossless;
    if(p.codec=="CR3")return Decoder::canonCRX;
    if(p.codec=="DNG")return Decoder::dng;
    if(p.codec=="NEF 无损")return Decoder::nikonLossless;
    if(p.codec=="NEF HE")return p.encoding=="HE*"?Decoder::nikonHEStar:
                               p.encoding=="HE"?Decoder::nikonHighEfficiency:Decoder::nikonHE;
    return Decoder::system;
}
}
