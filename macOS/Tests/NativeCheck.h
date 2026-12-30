// RawLens for macOS • GPL-3.0-only
#pragma once
#include "../CanonPlane.h"
#include "../PlainSensor.h"
#include <strings.h>
#include <cstring>

inline bool decodePlane(const char *file, NativePlane &frame, const std::atomic<int>* cancel=nullptr) {
    auto ext = std::strrchr(file,'.');
    if (ext && !strcasecmp(ext,".cr3")) return canonPlane(file,frame,cancel);
    if (ext && !strcasecmp(ext,".dng")) return plainDNG(file,frame,cancel);
    return readNativePlane(file,frame,cancel);
}
