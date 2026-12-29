// RawLens Windows • GPL-3.0-only
#pragma once
#include "Alder.h"
#include "AlderKernels.h"
#include <cstddef>

namespace alder::impl {
struct Input {
    pixel::Frame f{};
    const uint16_t* samples=nullptr;
    size_t words=0;
    bool linear=false;
    bool wide=false;
    const NativePlane* camera=nullptr;
};

inline bool cancelled(const Options& opt) {
    return opt.cancel && opt.cancel->load(std::memory_order_relaxed)!=0;
}
inline bool needsGuide(const pixel::Frame& f) {
    return (f.ns>=320 || f.chromaISO) && (f.chromaISO || f.nh || (f.sharp&255));
}
// These functions run on the host for both backends. Transfer only the
// 256-bin metering result to choose gain, then upload the exposure curve.
float sceneCurve(const Input&, const Options&, const uint32_t* bins, std::vector<float>& curve);
const std::vector<uint16_t>& displayOetf();
#if RAWLENS_CUDA
bool runCuda(const Input&, const Options&, Result&);
bool detectCuda(std::string* device);
#endif
} // namespace alder::impl
