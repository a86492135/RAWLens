// RawLens for Windows, adapted from macOS • GPL-3.0-only
#pragma once

#include "NativePlane.h"

bool plainDNG(const char* path, NativePlane& out, const std::atomic<int>* cancel);
bool plainDNGPreview(const char* path,NativePlane& out);
bool plainARQ(const char* path, LinearRaw& out, const std::atomic<int>* cancel);
