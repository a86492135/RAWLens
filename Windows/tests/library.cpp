// RawLens for Windows • GPL-3.0-only
// This test only uses synthetic headers inside a private temporary directory.
// No successful system recycle operation is invoked.
#include "../src/Library.h"
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QSettings>
#include <QTemporaryDir>
#include <algorithm>
#include <stdexcept>

namespace {
void save(const QString& path, const QByteArray& bytes) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.flush())
        throw std::runtime_error("write failed");
}
QByteArray read(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) throw std::runtime_error("read failed");
    return f.readAll();
}
QByteArray packet(int rating) {
    return QByteArray("<x:xmpmeta xmlns:x='adobe:ns:meta/'>"
        "<rdf:RDF xmlns:rdf='http://www.w3.org/1999/02/22-rdf-syntax-ns#'>"
        "<rdf:Description xmlns:xmp='http://ns.adobe.com/xap/1.0/' xmp:Rating='") +
        QByteArray::number(rating) + "' xmlns:crs='http://ns.adobe.com/camera-raw-settings/1.0/' "
        "crs:Exposure2012='+0.60'/></rdf:RDF></x:xmpmeta>";
}
} // namespace

#define CHECK(x) do { if (!(x)) { qCritical() << "FAIL line" << __LINE__ << #x << error; return 1; } ++passed; } while (false)
int main(int argc, char** argv) {
    QCoreApplication app(argc,argv);
    QString error;
    int passed = 0;
    using namespace lens;
    QTemporaryDir temp;
    CHECK(temp.isValid());
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.filePath("user"));
    QSettings::setPath(QSettings::IniFormat,QSettings::SystemScope,temp.filePath("system"));
    QString folder = temp.filePath("照片 01");
    CHECK(QDir().mkdir(folder));
    const QString raw = folder + "/飞行 002.ARW", jpeg = folder + "/飞行 002.JPG";
    const QString xmp = folder + "/飞行 002.xmp";
    const auto sensor = QByteArray::fromHex("49492a0008000000010046470300010000000200000000000000");
    const auto twin = QByteArray::fromHex("ffd8ffe000044a46ffda000280ffd9");
    save(raw,sensor);
    save(jpeg,twin);
    save(xmp,packet(4));
    int batches = 0;
    auto grouped = scan(folder,true,error,nullptr,{},[&](const QList<Photo>& p){batches += int(p.size());});
    CHECK(error.isEmpty() && batches == 1 && grouped.size() == 1);
    auto& p = grouped.front();
    CHECK(p.raw && p.rating == 4 && p.jpeg.endsWith(".JPG") && !canTrash(p));
    CHECK(setRating(p,0,error) && p.ratedOverride && p.rating == 0 && !canTrash(p));
    CHECK(setKept(p,true,error) && p.kept);
    const auto split = scan(folder,false,error);
    CHECK(split.size() == 2 && split[0].kept && split[1].kept);
    CHECK(split[0].rating == 0 && split[1].rating == 0);
    CHECK(setRating(p,-1,error) && !p.ratedOverride && p.rating == 4);
    CHECK(!setRating(p,6,error));
    CHECK(!trashPhotos(grouped,error) && !error.isEmpty());
    CHECK(!copyPhotos(grouped,folder+"/inside",false,error));
    CHECK(!QFileInfo::exists(folder+"/inside"));
    CHECK(!copyPhotos(grouped,folder,false,error,nullptr,{},true));
    const auto copied = temp.filePath("checked");
    CHECK(copyPhotos(grouped,copied,false,error));
    CHECK(read(copied+"/飞行 002.ARW") == sensor && read(copied+"/飞行 002.JPG") == twin);
    CHECK(!QFileInfo::exists(copied+"/飞行 002.xmp"));
    CHECK(!copyPhotos(grouped,copied,false,error));
    CHECK(copyPhotos(grouped,copied,false,error,nullptr,{},true));
    CHECK(read(copied+"/飞行 002 (1).ARW") == sensor && read(copied+"/飞行 002 (1).JPG") == twin);
    CHECK(setRating(p,5,error));
    const auto exportDir = temp.filePath("rated");
    CHECK(copyPhotos(grouped,exportDir,true,error));
    CHECK(read(exportDir+"/飞行 002.xmp").contains("xmp:Rating='5'"));
    CHECK(read(exportDir+"/飞行 002.xmp").contains("crs:Exposure2012='+0.60'"));
    CHECK(read(exportDir+"/飞行 002.ARW") == sensor);
    CHECK(read(exportDir+"/飞行 002.JPG").contains("xmp:Rating=\"5\""));
    CHECK(read(exportDir+"/飞行 002.JPG").endsWith(twin.mid(8)));
    auto exported = scan(exportDir,false,error);
    CHECK(exported.size()==2 && exported[0].rating==5 && exported[1].rating==5);
    CHECK(read(raw) == sensor && read(jpeg) == twin && read(xmp) == packet(4));
    std::atomic<int> stop{1};
    CHECK(scan(folder,true,error,&stop).isEmpty());
    CHECK(!copyPhotos(grouped,temp.filePath("stopped"),false,error,&stop));
    CHECK(!QFileInfo::exists(temp.filePath("stopped")));
    save(raw,sensor+"different");
    CHECK(!copyPhotos(grouped,temp.filePath("changed"),false,error));
    CHECK(!QFileInfo::exists(temp.filePath("changed/飞行 002.ARW")));
    auto changed = scan(folder,false,error);
    auto found = std::find_if(changed.begin(),changed.end(),[](const Photo& f){return f.raw;});
    CHECK(found != changed.end() && !found->ratedOverride && !found->kept);
    CHECK(QFile::remove(xmp));
    changed = scan(folder,false,error);
    CHECK(changed.size() == 2);
    for (const auto& file : changed) {
        if (file.raw) CHECK(file.rating == 2 && !canTrash(file));
    }
    save(folder+"/飞行 002.NEF",sensor);
    CHECK(scan(folder,true,error).size() == 3);
    save(folder+"/other.JPG",twin);
    save(folder+"/other.JPG.xmp",QByteArray("<broken"));
    const auto invalid = scan(folder,true,error);
    CHECK(invalid.size() == 4);
    for (const auto& value : invalid) {
        if (value.name == "other.JPG") CHECK(!canTrash(value));
    }
    qInfo() << "Library workflow checks passed:" << passed;
    return 0;
}
