// SPDX-License-Identifier: GPL-3.0-only
#include "Develop.h"
#include "BanyanReader.h"
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QElapsedTimer>
#include <QImageReader>
#include <QIODevice>
#include <QTransform>
#include <QDateTime>
#include <cmath>
#include <algorithm>
#include <mutex>
#ifdef Q_OS_WIN
#include <windows.h>
#include <wincodec.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <wrl/client.h>
#endif

namespace lens {
bool currentFile(const Photo& photo) {
    QFileInfo file(photo.path);
    return file.isFile() && !file.isSymLink() && file.size()==photo.bytes
        && file.lastModified().toMSecsSinceEpoch()==photo.modified;
}
static QImage oriented(QImage image,int f) {
    if (f & 3) image=image.mirrored(f&1,f&2);
    if (f & 4) image=image.transformed(QTransform(0,1,1,0,0,0));
    return image;
}
static QImage readStandard(QIODevice* io,int edge,bool enableExif=true) {
    QImageReader reader(io);
    reader.setAutoTransform(enableExif);
    reader.setDecideFormatFromContent(true);
    QSize s=reader.size();
    if(s.isValid() && qint64(s.width())*s.height()>150000000) return {};
    if(edge && s.isValid() && qMax(s.width(),s.height())>edge)
        reader.setScaledSize(s.scaled(edge,edge,Qt::KeepAspectRatio));
    QImage im=reader.read();
    if(im.colorSpace().isValid() && im.colorSpace()!=QColorSpace(QColorSpace::SRgb))
        im.convertToColorSpace(QColorSpace::SRgb);
    return im;
}
static QImage bitmap(const QString& path,int edge) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? readStandard(&file,edge) : QImage{};
}
// Read an embedded JPEG as a bounded, seekable stream. This avoids copying
// a multi-megabyte preview into each worker and tolerates card removal.
class PreviewStream final : public QIODevice {
    QFile file;
    qint64 start=0, length=0;
public:
    explicit PreviewStream(const QString& path):file(path){}
    bool openSlice(uint64_t offset,size_t bytes){
        if(!bytes || bytes>64*1024*1024 || !file.open(QIODevice::ReadOnly))return false;
        const qint64 total=file.size();
        if(total<0 || offset>quint64(total) || bytes>quint64(total)-offset)return false;
        start=qint64(offset);length=qint64(bytes);
        return file.seek(start) && open(QIODevice::ReadOnly|QIODevice::Unbuffered);
    }
    qint64 size()const override {return length;}
    bool seek(qint64 p) override {
        return p>=0 && p<=length && file.seek(start+p) && QIODevice::seek(p);
    }
protected:
    qint64 readData(char* data,qint64 n) override {
        const qint64 left=start+length-file.pos();
        return left>0?file.read(data,qMin(n,left)):0;
    }
    qint64 writeData(const char*,qint64) override {return -1;}
};
#ifdef Q_OS_WIN
using Microsoft::WRL::ComPtr;
struct Apartment {
    HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    ~Apartment() { if(SUCCEEDED(hr)) CoUninitialize(); }
};
static QString winPath(const QString& s) { return QDir::toNativeSeparators(QFileInfo(s).absoluteFilePath()); }
static QImage shellImage(const QString& path,int edge) {
    Apartment init;
    ComPtr<IShellItemImageFactory> factory;
    auto w=winPath(path).toStdWString();
    if(FAILED(SHCreateItemFromParsingName(w.c_str(),nullptr,IID_PPV_ARGS(&factory)))) return {};
    HBITMAP h=nullptr;
    if(FAILED(factory->GetImage({edge,edge},SIIGBF_THUMBNAILONLY,&h)) || !h) return {};
    QImage image=QImage::fromHBITMAP(h);
    DeleteObject(h);
    return image;
}
static int property(IWICBitmapFrameDecode* frame, const wchar_t* path) {
    ComPtr<IWICMetadataQueryReader> reader;
    if(FAILED(frame->GetMetadataQueryReader(&reader))) return 0;
    PROPVARIANT value{};
    if(FAILED(reader->GetMetadataByName(path,&value))) return 0;
    int n=value.vt==VT_UI2 ? value.uiVal : value.vt==VT_UI4 ? int(value.ulVal) : 0;
    PropVariantClear(&value);
    return n;
}
// Ask explicitly for a RAW development interface. Shell previews and the
// thumbnail stream must never masquerade as decoded sensor data.
static QImage wic(const QString& path,bool raw,int& iso, const std::atomic<int>* cancel) {
    Apartment init;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    auto w=winPath(path).toStdWString();
    if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))) ||
       FAILED(factory->CreateDecoderFromFilename(w.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,&decoder)) ||
       FAILED(decoder->GetFrame(0,&frame)) || FAILED(factory->CreateFormatConverter(&converter))) return {};
    if(raw) {
#ifdef __IWICDevelopRaw_INTERFACE_DEFINED__
        ComPtr<IWICDevelopRaw> developer;
        if(FAILED(frame.As(&developer))) return {};
#else
        // Earlier MinGW headers omit the interface. Still require the
        // actual IID_IWICDevelopRaw; never substitute a thumbnail decoder.
        static constexpr IID rawIID{0xfbec5e44,0xf7be,0x4b65,{0xb7,0xf8,0xc0,0xc8,0x1f,0xef,0x02,0x6d}};
        ComPtr<IUnknown> developer;
        if(FAILED(frame->QueryInterface(rawIID,reinterpret_cast<void**>(developer.GetAddressOf()))))return {};
#endif
    }
    UINT width=0,height=0;
    const UINT maxSide=raw?16384u:65535u;
    if(FAILED(frame->GetSize(&width,&height)) || !width || !height || width>maxSide || height>maxSide ||
       quint64(width)*height>128000000 || (cancel && cancel->load())) return {};
    iso=property(frame.Get(),L"/ifd/exif/{ushort=34855}");
    int exif=property(frame.Get(),L"/ifd/{ushort=274}");
    if(!exif) exif=property(frame.Get(),L"/app1/ifd/{ushort=274}");
    const auto& fmt=raw ? GUID_WICPixelFormat64bppRGBA : GUID_WICPixelFormat32bppBGRA;
    if(FAILED(converter->Initialize(frame.Get(),fmt,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom))) return {};
    QImage out(int(width),int(height),raw?QImage::Format_RGBA64:QImage::Format_ARGB32);
    if(out.isNull()) return {};
    for(UINT y=0;y<height;y+=64) {
        if(cancel && cancel->load()) return {};
        WICRect strip{0,int(y),int(width),int(std::min(64u,height-y))};
        if(FAILED(converter->CopyPixels(&strip,UINT(out.bytesPerLine()),UINT(strip.Height*out.bytesPerLine()),out.scanLine(y)))) return {};
    }
    static const int flip[]={0,0,1,3,2,4,6,7,5};
    if(raw) {
        // Integer WIC output is display encoded. Convert it to linear sRGB
        // before Alder rather than applying another transfer curve to sRGB.
        out.setColorSpace(QColorSpace::SRgb);
        out.convertToColorSpace(QColorSpace::SRgbLinear,QImage::Format_RGBA64);
    }
    out=oriented(std::move(out),(exif>=1 && exif<=8)?flip[exif]:0);
    // Qt may change the pixel format during a transpose. Alder consumes
    // four straight, tightly-packed 16-bit channels per sensor site.
    if(raw && !out.isNull()){
        out=std::move(out).convertToFormat(QImage::Format_RGBA64);
        if(out.colorSpace()!=QColorSpace(QColorSpace::SRgbLinear) ||
           out.bytesPerLine()!=out.width()*8)return {};
    }
    return out;
}
#else
static QImage shellImage(const QString&,int){return {};}
static QImage wic(const QString&,bool,int&,const std::atomic<int>*){return {};}
#endif
bool explorerThumbnail(const QString& file){return !shellImage(file,1024).isNull();}

static QImage takeImage(std::unique_ptr<alder::Result> data) {
    if(!data || data->w<1 || data->h<1 || data->bgra.size()!=size_t(data->w)*data->h*4) return {};
    // The last copy of the image owns the render allocation.
    QImage image(data->bgra.data(),data->w,data->h,data->w*4,QImage::Format_ARGB32,
                 [](void* owner){delete static_cast<alder::Result*>(owner);},data.get());
    if(!image.isNull()) {
        data.release();
        image.setColorSpace(QColorSpace::SRgb);
    }
    return image;
}
static QImage dngPreview(const char* path,int edge) {
    // A DNG without an embedded JPEG needs strip/tile decompression. Keep
    // at most one active on the thumbnail pool, at reduced CFA resolution.
    // Reserve the GPU for the currently selected full-resolution photo.
    static std::mutex limit;
    std::lock_guard<std::mutex> lock(limit);
    NativePlane plane;
    if(!plainDNGPreview(path,plane))return {};
    alder::Options opt;
    opt.cuda=false;opt.chroma=false;opt.luma=false;opt.sharpenAmount=0;
    auto data=std::make_unique<alder::Result>();
    if(!alder::develop(plane,opt,*data))return {};
    auto image=takeImage(std::move(data));
    if(edge>0 && qMax(image.width(),image.height())>edge)
        image=image.scaled(edge,edge,Qt::KeepAspectRatio,Qt::SmoothTransformation);
    return image;
}
QImage preview(const Photo& p,int edge) try {
    QImage out;
    if(!p.jpeg.isEmpty()) out=bitmap(p.jpeg,edge);
    if(!out.isNull()) return out;
    if(!p.raw) out=bitmap(p.path,edge);
    else {
        uint64_t offset=0;
        size_t count=0;
        int flip=0;
        auto name=p.path.toUtf8();
        if(banyan::preview(name.constData(),offset,count,flip,edge)) {
            PreviewStream in(p.path);
            if(in.openSlice(offset,count))out=oriented(readStandard(&in,edge,false),flip);
        }
        if(out.isNull() && banyan::suffix(name.constData(),"dng"))out=dngPreview(name.constData(),edge);
    }
    return out.isNull()?shellImage(p.path,edge):out;
} catch(...) {return {};}
static QString describe(const NativePlane& r) {
    QStringList parts;
    if(!r.model.empty()) parts<<QString::fromStdString(r.model);
    if(!r.lens.empty()) parts<<QString::fromStdString(r.lens);
    QStringList capture;
    if(r.focal>0) capture<<QString::number(r.focal,'g',4)+" mm";
    if(r.aperture>0) capture<<"ƒ/"+QString::number(r.aperture,'g',3);
    if(r.shutter>0) capture<<(r.shutter<0.5f?"1/"+QString::number(qRound(1./r.shutter))+" s":QString::number(r.shutter,'g',3)+" s");
    if(r.iso) capture<<"ISO "+QString::number(r.iso);
    if(!capture.isEmpty()) parts<<capture.join("   ");
    if(!r.date.empty()) parts<<QString::fromStdString(r.date);
    if(r.bits) parts<<QString("%1 bit  %2").arg(r.bits).arg(QString::fromStdString(r.encoding));
    return parts.join('\n');
}
static void histogram(Frame& f) {
    auto in=f.image.convertToFormat(QImage::Format_ARGB32);
    f.image=in;
    for(int y=0;y<in.height();++y) {
        const auto* row=reinterpret_cast<const QRgb*>(in.constScanLine(y));
        for(int x=0;x<in.width();++x) {
            auto c=row[x];
            ++f.hist[0][qRed(c)];++f.hist[1][qGreen(c)];++f.hist[2][qBlue(c)];
            ++f.hist[3][(77*qRed(c)+150*qGreen(c)+29*qBlue(c))>>8];
        }
    }
}
Display render(const Photo& p,alder::Options opt,bool preferWic,Sensor& cache) try {
    QElapsedTimer clock;clock.start();
    if(!currentFile(p)) return {};
    auto stop=[&]{return opt.cancel && opt.cancel->load()!=0;};
    if(stop()) return {};
    auto f=std::make_shared<Frame>();
    auto bytes=p.path.toUtf8();
    const char* path=bytes.constData();
    QString id=p.path+"|"+QString::number(p.modified)+"|"+QString::number(p.bytes);
    if(cache.key!=id) {cache={};cache.key=id;}
    if(!p.raw) {
        f->image=bitmap(p.path,0);
        int iso=0;
        if(f->image.isNull()) f->image=wic(p.path,false,iso,opt.cancel);
        if(f->image.isNull()) return {};
        histogram(*f);
        f->decoder="标准图像";
    } else {
        auto data=std::make_unique<alder::Result>();
        auto useNative=[&]{
            if(stop()) return false;
            if(banyan::suffix(path,"arq")) {
                if(!cache.arq) {
                    auto r=std::make_unique<LinearRaw>();
                    if(!plainARQ(path,*r,opt.cancel))return false;
                    cache.arq=std::move(r);
                }
                f->decoder=banyan::name(banyan::Decoder::arq);
                return alder::develop(*cache.arq,opt,*data);
            }
            bool reused=!!cache.raw;
            if(!cache.raw) {
                auto r=std::make_unique<NativePlane>();
                if(!banyan::read(path,*r,opt.cancel))return false;
                cache.raw=std::move(r);
            }
            auto& r=*cache.raw;
            f->decoder=banyan::name(banyan::identify(r));
            f->details=describe(r);
            f->focus=af::read(r.tags,r.codec=="CR3");
            if(!reused) f->unpackMs=r.unpackMs;
            return !stop() && alder::develop(r,opt,*data);
        };
        auto useWic=[&]{
            if(stop())return false;
            int iso=0;
            auto linear=wic(p.path,true,iso,opt.cancel);
            if(linear.isNull()||stop())return false;
            bool cr=banyan::suffix(path,"cr3")&&canonIsCRaw(path);
            f->decoder=banyan::name(cr?banyan::Decoder::canonCompressed:banyan::Decoder::system);
            f->focus={};f->details.clear();f->unpackMs=0;
            NativeTags tags;
            if(banyan::tags(path,tags)) f->focus=af::read(tags,cr);
            return alder::developLinear(reinterpret_cast<const uint16_t*>(linear.constBits()),linear.width(),linear.height(),iso,opt,*data);
        };
        bool ok=preferWic?(useWic()||useNative()):(useNative()||useWic());
        if(!ok || stop() || data->w<1 || data->h<1 || data->bgra.size()!=size_t(data->w)*data->h*4) return {};
        f->gain=data->gain; f->raw=true; f->cuda=data->cuda;
        f->device=QString::fromStdString(data->device);f->note=QString::fromStdString(data->diagnostic);
        for(int i=0;i<4;++i)std::copy_n(data->hist[i],256,f->hist[i].begin());
        f->image=takeImage(std::move(data));
    }
    if(stop() || !currentFile(p) || f->image.isNull())return {};
    f->full=true;
    f->decodeMs=clock.nsecsElapsed()/1e6;
    return f;
} catch(...) { return {}; }
}
