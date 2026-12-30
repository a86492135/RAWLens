// RawLens Desktop • GPL-3.0-only
#pragma once
// The platform header supplies NativeTags and NativePlane.
bool canonPlane(const char*,NativePlane&,const std::atomic<int>*);
bool canonTags(const char*,NativeTags&,uint64_t* preview=nullptr,size_t* size=nullptr,int edge=0);
// Identifies the validated three-level Canon CRX v2 header. Does not
// decode pixels or imply that the system supports this camera model.
bool canonIsCRaw(const char* path) noexcept;
