// RawLens macOS port, adapted from src/ for Apple platforms, 2026-12-22. GPL-3.0-only.
#pragma once
#include "common.h"
#include "Banyan.h"
#include <algorithm>
#include <cmath>
#include <functional>

struct DecodeOptions {
    bool demosaic = true;
    int quality = 11;
    bool chroma = true;
    bool noiseReduction = false;
    int nrThreshold = 100;
    bool sharpen = true;
    int sharpenAmount = 65;
    double exposureEV = 0.00;
    bool luma = true;
    int colorMode = 0;
    int tone = 2;
    const std::atomic<int> *cancel=nullptr;
    bool cancelled() const {return cancel && cancel->load(std::memory_order_relaxed)!=0;}
    std::function<void()> unpacked;
    bool metal = true;
    bool engine3 = true;
    bool preferSystem = false;
    int lockedGain = 0; // 1/1024, zero = automatic
    bool dcp = false;
    bool xtrans = false; // experimental
};

namespace af {
// Normalized coordinates with top-left origin in the *displayed* image.
// Point-only records have zero extents. Never substitute the image center.
struct Region { double x,y,w,h; };
using Regions = std::vector<Region>;

}
struct ExifInfo {
    af::Regions focus;
    std::wstring camera;
    std::wstring lens;
    std::wstring date;
    std::wstring fileName;
    std::wstring ext;
    std::wstring format;
    std::wstring compression;
    std::wstring focal;
    std::wstring aperture;
    std::wstring shutter;
    std::wstring iso;
    std::wstring focal35;
    std::wstring folder;
    int width = 0;
    int height = 0;
    int rawWidth = 0;
    int rawHeight = 0;
    int bits = 0;
    bool compressed = false;
    std::vector<std::pair<std::wstring, std::wstring>> rows;
};

struct ExposureSource;
struct ImageData {
    int tone = 2;
    std::shared_ptr<ExposureSource> exposureSource;
    size_t sceneBytes = 0;
    double adjustmentMs = 0;
    int w = 0;
    int h = 0;
    std::vector<uint8_t> bgra;
    // Retain the output MTLBuffer until the last Core Graphics provider releases it.
    std::shared_ptr<void> sharedPixels;
    std::shared_ptr<void> fitPixels;
    const void *pixels() const {return sharedPixels ? sharedPixels.get() : bgra.data();}
    std::vector<uint8_t> preview; // 面积平均缩小代理，供适应窗口/低倍率显示
    int previewW = 0;
    int previewH = 0;
    bool previewReady = false;
    uint32_t histR[256] = {};
    uint32_t histG[256] = {};
    uint32_t histB[256] = {};
    uint32_t histL[256] = {};
    ExifInfo exif;
    bool externalDcp=false;
    bool dualProfile = false;
    bool cfa = false;
    bool metal=false;
    bool engine3=false, sonyNoise=false;
    banyan::Decoder decoder=banyan::Decoder::system;
    bool systemRaw=false;
    int quality = -1;      // 实际生效的去马赛克算法（RCD 在 CPU 上回退为 AAHD）
    float sceneGain = 1.0f; // 色调映射前的场景线性曝光增益
    int sceneP50Bin = -1;   // 线性亮度中位数所在 bin（0..255）
    double openMs = 0, unpackMs = 0, processMs = 0, convertMs = 0, totalMs = 0;

};

bool MetalAvailable();
bool MetalPrepareExposure(const ImageData &data);
bool MetalReExpose(ImageData &data, const DecodeOptions &opt);

// System demosaicing produces four interleaved linear Rec.2020 components.
using LinearPixel = uint16_t[4];
struct LinearRaw {
    std::unique_ptr<LinearPixel[]> pixels;
    int width=0, height=0;
};
bool AppleRawLinear(const std::wstring &path,const DecodeOptions &opt,LinearRaw &out);
bool DecodeFullRaw(const std::wstring &path, const DecodeOptions &opt,
                   const std::atomic<int> *cancelGen, int myGen,
                   std::shared_ptr<ImageData> &out, std::wstring &err,
                   bool lowPriority = false);


struct NativePlane;
bool MetalDevelop(NativePlane &,const DecodeOptions &,ImageData &);
bool MetalDevelopLinear(const LinearRaw &,int iso,const DecodeOptions &,ImageData &);
void BuildAlderYLut(float gain,std::vector<float>&out,double ev,bool extended);
const std::vector<uint16_t>& DisplayOetf();
float SceneGainFromHistogram(const uint32_t hist[256],uint64_t count,int *bin);
inline int SharpenThreshold(float iso){
    return iso>=400.f?int(std::min(32.f,0.46f*std::sqrt(iso))):3;
}
