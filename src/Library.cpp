// RawLens for Windows • GPL-3.0-only
#include "Library.h"
#include "../engine/BanyanReader.h"

#include <QCollator>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <QXmlStreamReader>
#include <algorithm>
#include <utility>
#include <cmath>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <wincodec.h>
#include <winioctl.h>
#endif

namespace lens {
namespace {
using Cancel = const std::atomic<int>*;
bool stopped(Cancel c) { return c && c->load(std::memory_order_relaxed) != 0; }
bool fail(QString& error, const QString& text) { error = text; return false; }
const QSet<QString> rawTypes = {
    "cr3","cr2","crw","arw","arq","srf","sr2","nef","nrw","raf","rw2","raw","rwl","orf","pef",
    "dng","3fr","fff","iiq","mos","mrw","x3f","erf","kdc","dcr","srw","rwz","mef","gpr","ari"
};
bool jpegType(const QString& ext) { return ext == "jpg" || ext == "jpeg"; }
bool supported(const QString& ext) {
    static const QSet<QString> other = {"png","tiff","tif","heic","heif","webp","bmp"};
    return rawTypes.contains(ext) || jpegType(ext) || other.contains(ext);
}
QString fold(const QString& name) { return name.normalized(QString::NormalizationForm_C).toCaseFolded(); }
QString stem(const QFileInfo& info) { return fold(info.completeBaseName()); }
bool regular(const QFileInfo& info, bool folder = false) {
    if (info.isSymLink() || (folder ? !info.isDir() : !info.isFile())) return false;
#ifdef Q_OS_WIN
    const auto native = QDir::toNativeSeparators(info.absoluteFilePath()).toStdWString();
    DWORD attr = GetFileAttributesW(native.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
#endif
    return true;
}

bool lockedFile(const QFileInfo& info) {
#ifdef Q_OS_WIN
    const auto path = QDir::toNativeSeparators(info.absoluteFilePath()).toStdWString();
    const DWORD attr = GetFileAttributesW(path.c_str());
    return attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_READONLY);
#else
    return !(info.permissions() & (QFile::WriteOwner | QFile::WriteGroup | QFile::WriteOther));
#endif
}

struct Stamp {
    QString path;
    qint64 size = 0, changed = 0;
    static Stamp of(const QFileInfo& f) {
        return {f.absoluteFilePath(), f.size(), f.lastModified().toMSecsSinceEpoch()};
    }
    bool current() const {
        QFileInfo f(path);
        return regular(f) && f.size() == size && f.lastModified().toMSecsSinceEpoch() == changed;
    }
};
constexpr int absent = -2;
constexpr int bad = -3;
constexpr qint64 maxPacket = 32 * 1024 * 1024;
constexpr qint64 headerSize = 65536;
constexpr int noLocal = 6;
constexpr int keepBit = 8;

struct Asset {
    Stamp file;
    QString key;
    QList<Stamp> packets;
    int original = 0;
    bool locked = false, protect = false;
};

int ratingPacket(const QByteArray& bytes) {
    if (bytes.isEmpty() || bytes.size() > maxPacket) return bad;
    QXmlStreamReader xml(bytes);
    int found = absent;
    bool rdf = false;
    auto isRating = [](QStringView uri, QStringView name) {
        return name == u"Rating" && uri == u"http://ns.adobe.com/xap/1.0/";
    };
    auto receive = [&](const QString& number) {
        bool ok = false;
        const int v = number.trimmed().toInt(&ok);
        if (!ok || v < -1 || v > 5 || (found != absent && found != v)) return false;
        found = v;
        return true;
    };
    while (!xml.atEnd()) {
        if (xml.readNext() == QXmlStreamReader::DTD) return bad;
        if (!xml.isStartElement()) continue;
        if (xml.name() == u"RDF" && xml.namespaceUri() == u"http://www.w3.org/1999/02/22-rdf-syntax-ns#")
            rdf = true;
        for (const auto& a : xml.attributes()) {
            if (isRating(a.namespaceUri(), a.name()) && !receive(a.value().toString())) return bad;
        }
        if (isRating(xml.namespaceUri(), xml.name()) && !receive(xml.readElementText())) return bad;
    }
    return xml.hasError() || (!rdf && found == absent) ? bad : found;
}

QByteArray readPacket(const Stamp& s) {
    if (!s.current() || s.size <= 0 || s.size > maxPacket) return {};
    QFile f(s.path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    auto bytes = f.read(s.size);
    return bytes.size() == s.size && s.current() ? bytes : QByteArray();
}

// Windows Rating / RatingPercent tags, including JPEG's Exif TIFF directory.
int tiffStars(const QByteArray& bytes, qsizetype base = 0) {
    if (base < 0 || base + 8 > bytes.size()) return absent;
    const auto* b = reinterpret_cast<const unsigned char*>(bytes.constData()) + base;
    const auto n = bytes.size() - base;
    const bool little = b[0] == 'I' && b[1] == 'I';
    if (!little && !(b[0] == 'M' && b[1] == 'M')) return absent;
    auto read = [&](qsizetype at, int count = 2) {
        quint32 v = 0;
        for (int i = 0; i < count; ++i) v = (v << 8) | b[at + (little ? count - 1 - i : i)];
        return v;
    };
    if (read(2) != 42) return absent;
    qsizetype dir = read(4,4);
    if (dir < 8 || dir > n - 2) return absent;
    int percent = absent;
    const auto count = read(dir);
    for (quint32 i = 0; i < count; ++i) {
        const qsizetype off = dir + 2 + 12 * i;
        if (off + 12 > n) break;
        auto tag = read(off), type = read(off + 2);
        if ((tag != 0x4746 && tag != 0x4749) || (type != 3 && type != 4) || read(off+4,4) != 1) continue;
        int v = int(read(off + 8, type == 3 ? 2 : 4));
        if (v < 0 || v > (tag == 0x4746 ? 5 : 100)) return bad;
        if (tag == 0x4746) return v;
        static constexpr int buckets[] = {0,1,25,50,75,99};
        percent = 0;
        for (int j = 1; j < 6; ++j)
            if (std::abs(v - buckets[j]) < std::abs(v - buckets[percent])) percent = j;
    }
    return percent;
}
int embedded(const QString& path, const QString& ext, QByteArray head, QFile& file, bool& protect) {
    const bool jpeg = jpegType(ext);
    int exif = tiffStars(head);
    if (jpeg) {
        // Walk APP segments only, never decompress scan data to read metadata.
        qsizetype p = 2;
        while (p + 4 <= head.size() && quint8(head[p]) == 0xff) {
            const auto code = quint8(head[p+1]);
            if (code == 0xda || code == 0xd9) break;
            const auto end = p + 2 + (quint8(head[p+2]) << 8) + quint8(head[p+3]);
            if (end < p + 4 || end > 2 * 1024 * 1024) { protect = true; break; }
            if (end + 4 > head.size() && !file.atEnd()) head += file.read(end + 4 - head.size());
            if (end > head.size()) { protect = true; break; }
            if (code == 0xe1 && head.mid(p+4,6) == QByteArray("Exif\0\0",6))
                exif = tiffStars(head,p+10);
            p = end;
        }
    }
    protect |= exif > 0 || exif == bad;
    QByteArray xmp;
    const auto start = head.indexOf("<x:xmpmeta");
    if (start >= 0) {
        const auto end = head.indexOf("</x:xmpmeta>",start);
        if (end >= 0) xmp = head.mid(start,end+12-start);
    }
    if (xmp.isEmpty() && (rawTypes.contains(ext) || ext == "tif" || ext == "tiff")) {
        NativeTags tags;
        if (banyan::tags(path.toUtf8().constData(),tags) && !tags.xmp.empty())
            xmp = QByteArray(reinterpret_cast<const char*>(tags.xmp.data()),qsizetype(tags.xmp.size()));
    }
    while (xmp.endsWith('\0')) xmp.chop(1);
    if (xmp.isEmpty()) {
        if (head.contains("xmp:Rating") || start >= 0) protect = true;
        return exif;
    }
    const int rating = ratingPacket(xmp);
    protect |= rating > 0 || rating == bad;
    return rating >= -1 ? rating : exif;
}

QString keyFor(const Stamp& f, const QByteArray& header) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(fold(f.path).toUtf8());
    hash.addData(QByteArray(1,'\0') + QByteArray::number(f.size) + QByteArray(1,'\0'));
    hash.addData(header);
    return QString::fromLatin1(hash.result().toHex());
}
QSettings marks() {
    // This function is intentionally not used to share instances between workers.
    return QSettings(QSettings::IniFormat, QSettings::UserScope, "RawLens", "PhotoMarks");
}
int mark(QSettings& db, const QString& key) {
    bool ok = false;
    const int value = db.value(key, noLocal).toInt(&ok);
    return ok && value >= 0 && value <= keepBit + noLocal && (value & 7) <= noLocal ? value : -1;
}
} // namespace

struct FileGroup {
    QList<Asset> assets;
    bool protect = false, merged = false;
};

namespace {
struct Directory {
    QList<QFileInfo> files;
    QHash<QString,QList<QFileInfo>> packets;
    QHash<QString,QList<QFileInfo>> raws, jpegs;
    QHash<QString,int> counts;
    QSet<QString> names;
    QSet<QString> unsafe;

    void index(const QFileInfo& info) {
        const QString ext = info.suffix().toLower();
        const auto base = stem(info);
        if (ext != "xmp" && !supported(ext)) return;
        if (!regular(info) || info.isHidden()) {
            unsafe.insert(base);
            if (ext == "xmp") unsafe.insert(stem(QFileInfo(base)));
            return;
        }
        if (ext == "xmp") { packets[base].append(info); return; }
        ++counts[base];
        names.insert(info.absoluteFilePath());
        if (rawTypes.contains(ext)) raws[base].append(info);
        if (jpegType(ext)) jpegs[base].append(info);
        files.append(info);
    }

    Asset inspect(const QFileInfo& file) const {
        Asset a;
        a.file = Stamp::of(file);
        a.locked = lockedFile(file);
        a.protect = unsafe.contains(stem(file));
        const auto ext = file.suffix().toLower();
        QFile source(a.file.path);
        if (!source.open(QIODevice::ReadOnly) || !source.size() || !a.file.current()) return {};
        const auto head = source.read(headerSize);
        if (head.size() != std::min(headerSize,a.file.size)) return {};
        a.key = keyFor(a.file,head);
        const int inFile = embedded(a.file.path,ext,head,source,a.protect);
        if (!a.file.current()) return {};
        const auto base = stem(file);
        int rating = absent;
        auto probe = [&](const QString& k) {
            auto group = packets.constFind(k);
            if (group == packets.cend()) return;
            if (group->size() != 1) { a.protect = true; return; }
            auto stamp = Stamp::of(group->front());
            a.packets.append(stamp);
            const int v = ratingPacket(readPacket(stamp));
            a.protect |= v == bad || v > 0 || lockedFile(group->front());
            if (rating == absent && v >= -1) rating = v;
        };
        // The more specific IMG.ARW.xmp wins over IMG.xmp. A shared
        // packet belongs to a unique RAW, never its ungrouped JPEG twin.
        probe(fold(file.fileName()));
        if (counts.value(base) == 1 || (rawTypes.contains(ext) && raws.value(base).size() == 1))
            probe(base);
        else if (raws.value(base).size() > 1 && packets.contains(base)) a.protect = true;
        a.original = std::max(0, rating >= -1 ? rating : inFile);
        return a;
    }
};

Photo loadGroup(const Directory& dir,const QFileInfo& f,bool merge,QSettings& db) {
    Photo p;
    auto group = std::make_shared<FileGroup>();
    const QString base = stem(f), ext = f.suffix().toLower();
    p.raw = rawTypes.contains(ext);
    const bool pair = merge && dir.raws.value(base).size() == 1 && dir.jpegs.value(base).size() == 1;
    if (pair && jpegType(ext)) return {};
    group->assets.append(dir.inspect(f));
    if (p.raw && pair) group->assets.append(dir.inspect(dir.jpegs.value(base).front()));
    group->merged = merge;
    auto& primary = group->assets.front();
    p.path = primary.file.path;
    p.name = f.fileName();
    p.bytes = primary.file.size;
    p.modified = primary.file.changed;
    p.key = primary.key;
    if (group->assets.size() > 1) p.jpeg = group->assets.back().file.path;
    for (const Asset& a : group->assets) {
        if (a.key.isEmpty()) return {};
        p.locked |= a.locked;
        p.fileRating = std::max(p.fileRating,a.original);
        group->protect |= a.protect;
        const int local = mark(db,a.key);
        if (local < 0) { group->protect = true; continue; }
        p.kept |= bool(local & keepBit);
        if ((local & 7) != noLocal) {
            p.ratedOverride = true;
            p.rating = std::max(p.rating,local & 7);
        }
    }
    if (!p.ratedOverride) p.rating = p.fileRating;
    p.group = group;
    return p;
}

bool edit(Photo& p, int stars, int keep, QString& error) {
    error.clear();
    if (!p.group || stars < -1 || stars > 5) return fail(error,"照片或星级无效。");
    auto db = marks();
    for (const Asset& a : p.group->assets) {
        int old = mark(db,a.key);
        if (old < 0) return fail(error,"本机标记异常，请重新扫描。");
        int next = keep < 0 ? ((old & keepBit) | (stars < 0 ? noLocal : stars))
                            : ((old & 7) | (keep ? keepBit : 0));
        if (next == noLocal) db.remove(a.key);
        else db.setValue(a.key,next);
    }
    db.sync();
    if (db.status() != QSettings::NoError) return fail(error,"保存本机标记失败，请检查磁盘空间和读写权限。");
    if (keep >= 0) p.kept = keep != 0;
    else { p.ratedOverride = stars >= 0; p.rating = stars < 0 ? p.fileRating : stars; }
    return true;
}
} // namespace

bool setRating(Photo& p, int stars, QString& error) { return edit(p,stars,-1,error); }
bool setKept(Photo& p, bool keep, QString& error) { return edit(p,-1,keep,error); }
bool canTrash(const Photo& p) {
    return p.group && !p.kept && !p.locked && p.rating == 0 && p.fileRating == 0 && !p.group->protect;
}

QList<Photo> scan(const QString& folder,bool merge,QString& error,Cancel cancel,Progress progress,Batch batch) {
    error.clear();
    const QFileInfo root(folder);
    if (folder.isEmpty() || !regular(root,true) || !root.isReadable()) {
        error = "无法读取目录，请检查磁盘和权限。";
        return {};
    }
    auto db = marks();
    if (db.status() != QSettings::NoError) {
        error = "无法读取本机标记。为保护原片，已停止扫描。";
        return {};
    }
    Directory dir;
    const auto resolved = root.canonicalFilePath();
    if (resolved.isEmpty()) { error = "无法确认目录位置。"; return {}; }
    const QDir source(resolved);
    const auto entries = source.entryInfoList(QDir::Files | QDir::System | QDir::Hidden | QDir::NoDotAndDotDot,QDir::NoSort);
    for (const auto& entry : entries) {
        if (stopped(cancel)) return {};
        dir.index(entry);
    }
    QCollator order;
    order.setCaseSensitivity(Qt::CaseInsensitive);
    order.setNumericMode(true);
    std::sort(dir.files.begin(), dir.files.end(),[&](const QFileInfo& a,const QFileInfo& b){
        int c = order.compare(a.fileName(),b.fileName());
        return c == 0 ? a.fileName() < b.fileName() : c < 0;
    });
    QList<Photo> all, pending;
    all.reserve(dir.files.size());
    int skipped = 0, count = 0, total = int(dir.files.size());
    QElapsedTimer timer;
    timer.start();
    for (const QFileInfo& f : std::as_const(dir.files)) {
        if (stopped(cancel)) return {};
        Photo p = loadGroup(dir,f,merge,db);
        if (!p.path.isEmpty()) {
            if (batch) pending.append(p);
            all.append(std::move(p));
        } else if (!(merge && jpegType(f.suffix().toLower()) &&
                     dir.raws.value(stem(f)).size() == 1 && dir.jpegs.value(stem(f)).size() == 1)) ++skipped;
        ++count;
        if (count == total || pending.size() >= 96 || timer.elapsed() >= 80) {
            if (batch && !pending.isEmpty()) { batch(pending); pending.clear(); }
            if (progress) progress(count,total);
            timer.restart();
        }
    }
    if (skipped) error = QString("已跳过 %1 组无法读取的文件，请检查存储卡。").arg(skipped);
    return all;
}

namespace {
constexpr auto namespaceXmp = "http://ns.adobe.com/xap/1.0/";
QByteArray ratedXmp(const QByteArray& previous, int stars) {
    const QByteArray attr = QByteArray(" xmlns:xmp=\"") + namespaceXmp + "\" xmp:Rating=\"" +
                            QByteArray::number(stars) + "\"";
    if (previous.isEmpty()) return QByteArray("<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">"
        "<rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">"
        "<rdf:Description rdf:about=\"\"") + attr + "/></rdf:RDF></x:xmpmeta>";

    // Preserve edits, formatting and original namespaces. For unusual or
    // invalid rating encodings, stop without publishing a mismatched packet.
    int before = ratingPacket(previous);
    if (before == bad) return {};
    if (before == stars) return previous;
    QString xml = QString::fromUtf8(previous);
    static const QRegularExpression token(
        R"((?:\bxmp:Rating\s*=\s*['"]|<xmp:Rating\s*>)\s*(-?\d+)(?=\s*(?:['"]|</xmp:Rating>)))");
    auto cursor = token.globalMatch(xml);
    if (cursor.hasNext()) {
        const auto match = cursor.next();
        if (cursor.hasNext()) return {};
        xml.replace(match.capturedStart(1), match.capturedLength(1), QString::number(stars));
    } else if (before == absent) {
        auto pos = xml.lastIndexOf("</rdf:RDF>");
        if (pos < 0) return {};
        xml.insert(pos,QString("<rdf:Description rdf:about=\"\"%1/>").arg(QString::fromUtf8(attr)));
    } else return {};
    QByteArray result = xml.toUtf8();
    return ratingPacket(result) == stars ? result : QByteArray();
}

bool verify(const QString& path,const QByteArray& digest,Cancel cancel) {
    QFile f(path);
    if (!regular(QFileInfo(path)) || !f.open(QIODevice::ReadOnly)) return false;
    QCryptographicHash h(QCryptographicHash::Sha256);
    while (!f.atEnd()) {
        if (stopped(cancel)) return false;
        const QByteArray chunk = f.read(1024 * 1024);
        if (chunk.isEmpty()) return false;
        h.addData(chunk);
    }
    return f.error() == QFileDevice::NoError && h.result() == digest;
}

// Replace only the JPEG XMP APP1 segment, preserving the original entropy
// coded scan, EXIF, ICC profile and other metadata. Called only on exports.
bool ratedJpegHead(QFile& in, int stars,QByteArray& out) {
    const QByteArray signature = QByteArray(namespaceXmp) + '\0';
    if (!in.seek(0) || in.read(2) != QByteArray::fromHex("ffd8")) return false;
    out = QByteArray::fromHex("ffd8");
    bool present = false;
    for (;;) {
        if (in.pos() > 16 * 1024 * 1024) return false;
        auto marker = in.read(2);
        if (marker.size() != 2 || quint8(marker[0]) != 0xff) return false;
        if (quint8(marker[1]) == 0xda) {
            if (!in.seek(in.pos() - 2)) return false;
            break;
        }
        auto length = in.read(2);
        if (length.size() != 2) return false;
        const int n = (int(quint8(length[0])) << 8) + quint8(length[1]) - 2;
        if (n < 0) return false;
        auto payload = in.read(n);
        if (payload.size() != n) return false;
        if (quint8(marker[1]) == 0xe1 && payload.startsWith(signature)) {
            if (present) return false;
            present = true;
            auto updated = ratedXmp(payload.mid(signature.size()), stars);
            if (updated.isEmpty()) return false;
            payload = signature + updated;
            if (payload.size() > 65533) return false;
            length[0] = char((payload.size()+2) >> 8);
            length[1] = char((payload.size()+2) & 255);
        }
        out += marker + length + payload;
    }
    if (!present) {
        auto packet = signature + ratedXmp({},stars);
        QByteArray segment = QByteArray::fromHex("ffe1");
        segment += char((packet.size() + 2) >> 8);
        segment += char((packet.size() + 2) & 255);
        // Place APP1 before image coding tables. Keep a leading JFIF APP0.
        int where = 2;
        if (out.size() >= 6 && quint8(out[3]) == 0xe0)
            where += 2 + (int(quint8(out[4])) << 8) + quint8(out[5]);
        out.insert(where,segment+packet);
    }
    return true;
}

bool stageImage(const Asset& a,const QString& staged,int jpegStars,Cancel cancel) {
    QFile input(a.file.path), output(staged);
    if (!a.file.current() || !input.open(QIODevice::ReadOnly) ||
        !output.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return false;
    const auto header = input.read(headerSize);
    if (keyFor(a.file,header) != a.key || !input.seek(0)) return false;
    QCryptographicHash written(QCryptographicHash::Sha256);
    auto emitChunk = [&](const QByteArray& chunk) {
        if (output.write(chunk) != chunk.size()) return false;
        written.addData(chunk);
        return true;
    };
    if (jpegStars >= 0) {
        QByteArray updated;
        if (!ratedJpegHead(input,jpegStars,updated) || !emitChunk(updated)) return false;
    }
    while (!input.atEnd()) {
        if (stopped(cancel)) return false;
        const auto chunk = input.read(1024 * 1024);
        if (chunk.isEmpty() || !emitChunk(chunk)) return false;
    }
    if (input.error() != QFileDevice::NoError || input.pos() != a.file.size ||
        !a.file.current() || !output.flush()) return false;
    output.setFileTime(QDateTime::fromMSecsSinceEpoch(a.file.changed),QFileDevice::FileModificationTime);
    output.close();
    return verify(staged,written.result(),cancel);
}

bool stagePacket(const QByteArray& bytes,const QString& staged,Cancel cancel) {
    QFile packet(staged);
    if (bytes.isEmpty() || !packet.open(QIODevice::WriteOnly | QIODevice::NewOnly) ||
        packet.write(bytes) != bytes.size() || !packet.flush()) return false;
    packet.close();
    return verify(staged,QCryptographicHash::hash(bytes,QCryptographicHash::Sha256),cancel);
}

#ifdef Q_OS_WIN
// Windows reports some USB card readers as fixed disks. Ask the storage
// driver as well as GetDriveType before writing to the same volume.
bool internalDrive(const QString& path) {
    const auto root = QDir::toNativeSeparators(QStorageInfo(path).rootPath());
    if (root.size() != 3 || root.at(1) != ':' || GetDriveTypeW(root.toStdWString().c_str()) != DRIVE_FIXED)
        return false;
    const auto volume = (QStringLiteral("\\\\.\\") + root.left(2)).toStdWString();
    HANDLE disk = CreateFileW(volume.c_str(),0,FILE_SHARE_READ | FILE_SHARE_WRITE,
                              nullptr,OPEN_EXISTING,0,nullptr);
    if (disk == INVALID_HANDLE_VALUE) return false;
    STORAGE_PROPERTY_QUERY q{};
    q.PropertyId = StorageDeviceProperty;
    q.QueryType = PropertyStandardQuery;
    alignas(STORAGE_DEVICE_DESCRIPTOR) unsigned char bytes[4096]{};
    DWORD used = 0;
    const auto ok = DeviceIoControl(disk,IOCTL_STORAGE_QUERY_PROPERTY,&q,sizeof(q),
                                    bytes,sizeof(bytes),&used,nullptr);
    CloseHandle(disk);
    if (!ok || used < sizeof(STORAGE_DEVICE_DESCRIPTOR)) return false;
    const auto* meta = reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(bytes);
    return !meta->RemovableMedia && meta->BusType != BusTypeUsb && meta->BusType != BusTypeSd &&
           meta->BusType != BusTypeMmc && meta->BusType != BusType1394;
}
#endif

bool outsideSource(const QString& root,const QString& destination) {
    if (root.isEmpty() || destination.isEmpty()) return false;
    const auto input = fold(QDir::cleanPath(root)), output = fold(QDir::cleanPath(destination));
    if (input == output || output.startsWith(input + "/") || (input.endsWith('/') && output.startsWith(input)))
        return false;
#ifdef Q_OS_WIN
    QStorageInfo a(root), b(destination);
    if (!a.isValid() || !a.isReady() || !b.isValid() || !b.isReady()) return false;
    if ((a == b || (!a.device().isEmpty() && a.device() == b.device())) && !internalDrive(root)) return false;
#endif
    return true;
}

bool matchingGroup(const Photo& p) {
    return p.group && !p.group->assets.isEmpty() && p.path == p.group->assets.front().file.path &&
           p.key == p.group->assets.front().key && p.rating >= 0 && p.rating <= 5 &&
           (p.group->assets.size()==1 ? p.jpeg.isEmpty() : p.jpeg == p.group->assets.back().file.path);
}
} // namespace

bool copyPhotos(const QList<Photo>& selection,const QString& newFolder,bool exportRatings,
                QString& error,Cancel cancel,Progress progress,bool allowExisting) {
    error.clear();
    if (selection.isEmpty() || newFolder.isEmpty()) return fail(error,"未选择照片或目标位置。");
    if (stopped(cancel)) return fail(error,"已取消。");
    QFileInfo destInfo(newFolder);
    if (!destInfo.isAbsolute() || destInfo.fileName().isEmpty() || destInfo.fileName() == "." ||
        destInfo.fileName() == "..") return fail(error,"目标路径无效。");
    const bool existing = destInfo.exists();
    if (existing && !allowExisting) return fail(error,"目标已存在，请使用新的文件夹名。");
    const QFileInfo parent = existing ? destInfo : QFileInfo(destInfo.absolutePath());
    const auto checked = parent.canonicalFilePath();
    if (!regular(parent,true) || checked.isEmpty()) return fail(error,"请先选择可访问的目标目录。");
    const auto target = existing ? checked : QDir(checked).filePath(destInfo.fileName());
    QSet<QString> sources, keys;
    QHash<QString,int> rawStemCount;
    for (const auto& p : selection) {
        if (!matchingGroup(p)) return fail(error,"照片记录无效，请重新打开目录。");
        const auto root = QFileInfo(p.path).absolutePath();
        if (!sources.contains(root) && (!regular(QFileInfo(root),true) ||
            fold(QFileInfo(root).canonicalFilePath()) != fold(root) || !outsideSource(root,checked)))
            return fail(error,"请选择原片目录及来源存储卡以外的位置。");
        sources.insert(root);
        if (p.raw) ++rawStemCount[fold(root + "/" + QFileInfo(p.path).completeBaseName())];
        for (const auto& a : p.group->assets) {
            if (keys.contains(a.key)) return fail(error,"选择中有重复照片。");
            keys.insert(a.key);
        }
    }
    if (!existing && !QDir(checked).mkdir(destInfo.fileName())) return fail(error,"无法创建新的目标文件夹。");
    const QDir dest(target);
    auto sameFolder = [&]{
        const QFileInfo f(target);
        return regular(f,true) && fold(f.canonicalFilePath()) == fold(target);
    };
    if (!sameFolder()) return fail(error,"目标位置已更改。");
    // Reserve the complete stem, including .JPG.xmp and .ARW.xmp sidecars.
    QSet<QString> reserved;
    for (const auto& f : dest.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,QDir::NoSort)) {
        reserved.insert(stem(f));
        if (f.suffix().compare("xmp",Qt::CaseInsensitive)==0) reserved.insert(stem(QFileInfo(f.completeBaseName())));
    }
    QHash<QString,QString> mapped;
    int completed = 0;
    const int total = int(selection.size());
    for (const auto& p : selection) {
        auto abortGroup = [&](const QString& reason) {
            return fail(error,QString("已完成 %1 / %2 组。%3  %4").arg(completed).arg(total).arg(p.name,reason));
        };
        if (stopped(cancel)) return abortGroup("已取消，已完成的副本保留。");
        if (!sameFolder()) return abortGroup("目标位置已变化。");
        QTemporaryDir temp(dest.filePath(".rawlens-XXXXXX"));
        if (!temp.isValid()) return abortGroup("无法创建临时目录。");
        const QFileInfo main(p.path);
        const auto original = main.completeBaseName();
        const auto sourceStem = fold(main.absolutePath() + "/" + original);
        QString name = mapped.value(sourceStem);
        if (name.isEmpty()) {
            name = original;
            int suffix = 0;
            while (reserved.contains(fold(name))) name = original + " (" + QString::number(++suffix) + ")";
            mapped.insert(sourceStem,name);
            reserved.insert(fold(name));
        }
        QStringList ready;
        for (const auto& a : p.group->assets) {
            const QFileInfo f(a.file.path);
            const bool jpeg = jpegType(f.suffix().toLower());
            const auto imageName = name + "." + f.suffix();
            if (!stageImage(a,temp.filePath(imageName), exportRatings && jpeg ? p.rating : -1,cancel))
                return abortGroup(stopped(cancel) ? "已取消。" : "原片已变化，或写入和校验失败。");
            ready.append(imageName);
            if (!exportRatings) continue;
            const auto packets = a.packets;
            if (packets.isEmpty() && !jpeg) {
                const bool uniqueRaw = p.raw && rawStemCount.value(sourceStem) == 1;
                QString sidecar = name + (uniqueRaw ? QString() : "." + f.suffix()) + ".xmp";
                if (!stagePacket(ratedXmp({},p.rating),temp.filePath(sidecar),cancel))
                    return abortGroup("无法写入评分 XMP。");
                ready.append(sidecar);
            }
            for (const auto& old : packets) {
                const auto originalPacket = readPacket(old);
                if (originalPacket.isEmpty()) return abortGroup("XMP 已变化或无法读取。");
                const auto specific = stem(QFileInfo(old.path)) == fold(f.fileName());
                QString sidecar = name + (specific || !p.raw ? "." + f.suffix() : QString()) + ".xmp";
                if (!stagePacket(ratedXmp(originalPacket,p.rating),temp.filePath(sidecar),cancel))
                    return abortGroup("无法安全保留已有 XMP 的调整，请检查旁车。");
                ready.append(sidecar);
            }
        }
        if (stopped(cancel) || !sameFolder()) return abortGroup("已取消或目标已变化。");
        for (const auto& file : ready) {
            if (QFileInfo::exists(dest.filePath(file))) return abortGroup("发现重名文件，没有覆盖。");
        }
        for (const auto& file : ready) {
            if (!QFile::rename(temp.filePath(file),dest.filePath(file)))
                return abortGroup("发布副本失败，请核对目标目录中已复制的文件。");
        }
        ++completed;
        if (progress) progress(completed,total);
    }
    return true;
}

namespace {
#ifdef Q_OS_WIN
// Ask the filesystem's shell transfer handler to *recycle* the item. Do not
// submit a generic DeleteItem, even on volumes without a recycle bin.
bool recycle(const Asset& a) {
    using Microsoft::WRL::ComPtr;
    const auto path = QDir::toNativeSeparators(a.file.path).toStdWString();
    // A truncated or unrecognised file must never be treated as an unrated
    // image. Native RAW takes priority, followed by the installed WIC codec.
    NativeTags tags;
    if (!banyan::tags(a.file.path.toUtf8().constData(),tags)) {
        ComPtr<IWICImagingFactory> factory;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        UINT width = 0, height = 0;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(factory.GetAddressOf()))) ||
            FAILED(factory->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,
                                    WICDecodeMetadataCacheOnDemand,decoder.GetAddressOf())) ||
            FAILED(decoder->GetFrame(0,frame.GetAddressOf())) ||
            FAILED(frame->GetSize(&width,&height)) || !width || !height) return false;
    }
    ComPtr<IShellItem> item, parent, bin, moved;
    ComPtr<ITransferSource> source;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(),nullptr,IID_PPV_ARGS(item.GetAddressOf()))) ||
        FAILED(item->GetParent(parent.GetAddressOf())) ||
        FAILED(parent->BindToHandler(nullptr,BHID_Transfer,IID_PPV_ARGS(source.GetAddressOf()))) ||
        FAILED(SHGetKnownFolderItem(FOLDERID_RecycleBinFolder,KF_FLAG_DEFAULT,nullptr,
                                    IID_PPV_ARGS(bin.GetAddressOf())))) return false;
    if (!a.file.current() || lockedFile(QFileInfo(a.file.path))) return false;
    HRESULT hr = source->RecycleItem(item.Get(),bin.Get(),TSF_DELETE_RECYCLE_IF_POSSIBLE,moved.GetAddressOf());
    return SUCCEEDED(hr) && moved.Get() && !QFileInfo::exists(a.file.path);
}
#endif

bool recheck(const Photo& p,const Directory& dir,QSettings& db) {
    if (!matchingGroup(p) || !canTrash(p) || !dir.names.contains(p.path)) return false;
    auto fresh = loadGroup(dir,QFileInfo(p.path),p.group->merged,db);
    if (p.path != fresh.path || p.jpeg != fresh.jpeg || !canTrash(fresh)) return false;
    for (int i=0; i<p.group->assets.size(); ++i) {
        const auto& before = p.group->assets.at(i);
        const auto& now = fresh.group->assets.at(i);
        if (!before.file.current() || before.key != now.key || before.packets.size() != now.packets.size()) return false;
        for (int j=0; j<before.packets.size(); ++j) {
            if (!before.packets[j].current() || before.packets[j].path != now.packets[j].path) return false;
        }
    }
    return db.status() == QSettings::NoError;
}
} // namespace

bool trashPhotos(const QList<Photo>& selection,QString& error,Cancel cancel,Progress progress) {
    error.clear();
    if (selection.isEmpty() || stopped(cancel)) return fail(error,"没有待移入回收站的照片，或操作已取消。");
    const QString root = QFileInfo(selection.front().path).absolutePath();
    QSet<QString> files;
    if (!regular(QFileInfo(root),true) || fold(QFileInfo(root).canonicalFilePath()) != fold(root))
        return fail(error,"原片目录已变化，请重新扫描。");
    for (const auto& p : selection) {
        if (!matchingGroup(p) || !canTrash(p)) return fail(error,"选中项中有受保护的照片。");
        for (const auto& a : p.group->assets) {
            if (files.contains(a.key) || QFileInfo(a.file.path).absolutePath() != root)
                return fail(error,"重复选择或原片目录不一致。");
            files.insert(a.key);
        }
    }
    Directory dir;
    QDir folder(root);
    for (const auto& f : folder.entryInfoList(QDir::Files | QDir::System | QDir::Hidden | QDir::NoDotAndDotDot,QDir::NoSort))
        dir.index(f);
    auto db = marks();
    // Re-read every selected member and its sidecars before moving the first one.
    for (const auto& p : selection) {
        if (stopped(cancel) || !recheck(p,dir,db))
            return fail(error,p.name + " 的文件、评分或保留状态已变化，已停止清理。");
    }
#ifdef Q_OS_WIN
    if (!internalDrive(root)) return fail(error,"此磁盘无法确认支持回收站，已保留全部原片。");
    HRESULT hr = CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return fail(error,"无法初始化 Windows 回收站。");
    struct Apartment {
        bool owned;
        ~Apartment() { if (owned) CoUninitialize(); }
    } apartment{SUCCEEDED(hr)};
    int completed = 0;
    for (const auto& p : selection) {
        db.sync();
        const auto base = QFileInfo(p.path).completeBaseName();
        Directory check;
        // Query this stem once more at commit time. Refuse new companions,
        // unreadable sidecars or changes made after the confirmation screen.
        for (const auto& f : folder.entryInfoList(QStringList{base + ".*"},
                 QDir::Files | QDir::System | QDir::Hidden | QDir::NoDotAndDotDot, QDir::NoSort))
            check.index(f);
        if (stopped(cancel) || !recheck(p,check,db))
            return fail(error,QString("已移入 %1 组。操作取消或照片已变化，请重新扫描。").arg(completed));
        for (const auto& a : p.group->assets) {
            if (!recycle(a))
                return fail(error,QString("已移入 %1 组。%2 无法移入回收站，操作已停止。请核对已移动文件。")
                            .arg(completed).arg(QFileInfo(a.file.path).fileName()));
        }
        ++completed;
        if (progress) progress(completed,int(selection.size()));
    }
    return true;
#else
    Q_UNUSED(progress);
    return fail(error,"仅 Windows 版本启用回收站。");
#endif
}
} // namespace lens
