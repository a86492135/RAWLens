// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Library.h"
#include "Alder.h"
#include "AFFrame.h"
#include <QImage>
#include <QColorSpace>
#include <QStringList>
#include <array>
namespace lens {
struct CaptureDetails {
    QString model, lens, date, focal, aperture, shutter, iso, bits, encoding;
};
struct Frame {
    QImage image;
    QString decoder, device, note;
    CaptureDetails details;
    af::Regions focus;
    std::array<std::array<quint32,256>,4> hist{};
    float gain = 0;
    double decodeMs = 0, unpackMs = 0, displayMs = 0;
    bool full = false, raw = false, cuda = false;
};
using Display = std::shared_ptr<Frame>;
struct Sensor {
    QString key;
    std::unique_ptr<NativePlane> raw;
    std::unique_ptr<LinearRaw> arq;
};
bool currentFile(const Photo& photo);
QImage preview(const Photo& photo, int edge);
bool explorerThumbnail(const QString& filename);
Display render(const Photo& photo, alder::Options options, bool preferWic, Sensor& reuse);
}
