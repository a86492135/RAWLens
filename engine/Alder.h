// RawLens · Alder 1.7 Windows port. GPL-3.0-only.
#pragma once
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

struct NativePlane;
struct LinearRaw;

namespace alder {
struct Options {
    double exposureEV = 0.0;
    float lockedGain = 0;   // Positive locks the pre-EV scene gain.
    int sharpenAmount = 65;  // 0 disables capture sharpening, range 0..120.
    bool luma = true;
    bool chroma = true;
    bool cuda = true;        // Try CUDA, then the same pipeline on CPU.
    const std::atomic<int>* cancel = nullptr; // Nonzero cancels the operation.
};
struct Result {
    int w = 0, h = 0;       // Display orientation, tightly packed BGRA8.
    bool cuda = false;
    std::string device, diagnostic;  // UTF-8; diagnostic also reports fallback.
    std::vector<uint8_t> bgra;
    uint32_t hist[4][256]{}; // R, G, B, luminance. Each sums to w*h.
    float gain = 1.0f;       // Metered scene gain before user EV.
};

bool develop(const NativePlane& raw, const Options& options, Result& out);
// ARQ data is already in linear Rec.2020.
bool develop(const LinearRaw& raw, const Options& options, Result& out);
// Contiguous normalized linear sRGB RGBA16. Alpha ignored, already oriented.
bool developLinear(const uint16_t* rgba, int w, int h, int iso,
                   const Options& options, Result& out);
bool cudaAvailable(std::string* device = nullptr);
} // namespace alder
