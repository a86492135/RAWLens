// RawLens for macOS • GPL-3.0-only
#include "raw_engine.h"
static inline double SrgbEncode01(double y) {
    if (y <= 0.0) return 0.0;
    if (y >= 1.0) return 1.0;
    return (y <= 0.0031308) ? 12.92 * y : 1.055 * std::pow(y, 1.0 / 2.4) - 0.055;
}

// Alder 1.4. Scene-linear Rec.2020 in, display-linear channels out.
// Shape-preserving Hermite segments: finite black slope, a contrast peak
// around metered grey, then a C1 rational shoulder with no finite hard white.
// Preview metering precedes the user EV offset.
void BuildAlderYLut(float sceneGain, std::vector<float> &out, double ev, bool extended) {
    constexpr double x[]={0,.003,.012,.025,.05,.10,.18,.32,.60,1,2};
    constexpr double y[]={0,.00023,.0046,.017,.052,.159,.342,.572,.774,.871,.934};
    constexpr int n=sizeof(x)/sizeof(*x);
    double h[n-1], slope[n-1], d[n];
    for(int j=0;j<n-1;j++){
        h[j]=x[j+1]-x[j];
        slope[j]=(y[j+1]-y[j])/h[j];
    }
    d[0]=.055;
    d[n-1]=.041;
    for(int j=1;j<n-1;j++){
        const double a=2*h[j]+h[j-1], b=h[j]+2*h[j-1];
        d[j]=(a+b)/(a/slope[j-1]+b/slope[j]);
    }
    if(!std::isfinite(sceneGain) || sceneGain<=0) sceneGain=1;
    if(!std::isfinite(ev))ev=0;
    const double scale=sceneGain*std::exp2(std::clamp(ev,-1.,1.))/65535.;
    const int count=extended?131071:65536;
    out.resize(count);
    int i=0;
    for(int j=0;j<n-1 && i<count;j++){
        const double inv=1/h[j];
        const double a=h[j]*(d[j]+d[j+1]-2*slope[j]);
        const double b=h[j]*(3*slope[j]-2*d[j]-d[j+1]);
        const double c=h[j]*d[j];
        const int end=int(std::min(double(count),std::ceil(x[j+1]/scale)));
        for(;i<end;i++){
            const double t=(i*scale-x[j])*inv;
            out[i]=float(y[j]+t*(c+t*(b+t*a)));
        }
    }
    constexpr double room=1-y[n-1];
    const double rate=d[n-1]/room;
    for(;i<count;i++) out[i]=float(1-room/(1+rate*(i*scale-x[n-1])));
}

const std::vector<uint16_t> &DisplayOetf() {
    static const std::vector<uint16_t> oetf = [] {
        std::vector<uint16_t> t(65536);
        for (int i = 0; i < 65536; ++i) {
            const double v = (double)i / 65535.0;
            // oetf：线性 sRGB -> 8bit 定点（g*255*64）
            int q = (int)(SrgbEncode01(v) * 255.0 * 64.0 + 0.5);
            if (q < 0) q = 0;
            if (q > 65535) q = 65535;
            t[i] = (uint16_t)q;
        }
        return t;
    }();
    return oetf;
}

float SceneGainFromHistogram(const uint32_t hist[256], uint64_t count,
                             int *p50Bin) {
    if (!hist || count == 0) {
        if (p50Bin) *p50Bin = -1;
        return 1.0f;
    }
    const uint64_t target = (count + 1) / 2;
    uint64_t acc = 0;
    int bin = 255;
    for (int i = 0; i < 256; ++i) {
        acc += hist[i];
        if (acc >= target) {
            bin = i;
            break;
        }
    }
    if (p50Bin) *p50Bin = bin;
    // Interpolate the quantile within its bin. Dark bursts otherwise jump
    // in exposure when the median crosses one of the lowest bin boundaries.
    const double fraction = hist[bin] && acc >= target
        ? (double(target) - double(acc - hist[bin])) / hist[bin] : 0.5;
    const double p50 = std::max(0.5, bin + fraction) / 256.0;
    // 高光保护测光：中灰目标给出基础增益，再用 99.9 百分位限制逆光场景的
    // 抬升幅度。两者取较小值，既不会把逆光树叶推成灰雾，也不会让平均亮度
    // 正常的高调画面被压暗。
    double p999 = 1.0;
    const uint64_t target999 = (uint64_t)std::ceil((double)count * 0.999);
    uint64_t acc999 = 0;
    for (int i = 0; i < 256; ++i) {
        acc999 += hist[i];
        if (acc999 >= target999) {
            const double sub = double(target999 - (acc999 - hist[i])) / hist[i];
            p999 = std::max(0.5, i + sub) / 256.0;
            break;
        }
    }
    const double exposure = std::exp2(0.7);
    double gainMid = 0.10 / p50;
    double gainHigh = 1.30 / (p999 * exposure);
    double gain = std::min(gainMid, gainHigh);
    return float(std::round(std::clamp(gain,1.,8.)*1024)/1024);
}
