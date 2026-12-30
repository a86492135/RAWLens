// RawLens for Windows, adapted from macOS • GPL-3.0-only
#pragma once
#include <atomic>
#include "DecodeBuffers.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct NativeTags {
    int flip=0;
    std::vector<uint8_t> xmp, af;
    bool little=true;
    // Nikon AF coordinates can refer to the full-frame sensor for DX images.
    unsigned sensorCrop[7]{}, inset[4]{};
};

struct NativePlane {
    decodeBuffers::Mosaic::Lease pixels;
    unsigned rawWidth=0, rawHeight=0, width=0, height=0, left=0, top=0;
    unsigned flip=0, iso=0, white=0, black[4]{}, phases[4]{};
    float wb[4]{}, matrix[3][3]{};
    bool fixedWhite=false;
    unsigned bits=0;
    std::string encoding;
    std::string make, model, codec, lens, date, software, artist;
    float focal=0,aperture=0,shutter=0;
    unsigned focal35=0;
    double openMs=0, unpackMs=0;
    NativeTags tags;
};

bool readNativePlane(const char *path, NativePlane &out, const std::atomic<int>* cancel=nullptr);
bool nativePreview(const char *path,uint64_t &offset,size_t &length,int &flip,int edge);
bool nativeTags(const char *path, NativeTags &out);

// Four interleaved 16-bit linear Rec.2020 channels; the fourth is opaque.
using LinearPixel = uint16_t[4];
struct LinearRaw {
    std::unique_ptr<LinearPixel[]> pixels;
    int width=0, height=0;
};
