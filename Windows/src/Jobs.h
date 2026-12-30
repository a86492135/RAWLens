// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Develop.h"
#include <QCache>
#include <QThreadPool>
#include <QSet>
#include <QTimer>
#include <QElapsedTimer>
#include <deque>

namespace lens {
// All UI callbacks are marshalled to this object's thread. No GUI objects
// are read by the workers. One full-sized mosaic at a time bounds peak RAM.
class Jobs final : public QObject {
    using Stop=std::shared_ptr<std::atomic<int>>;
    struct Work {
        QString id;
        Photo p;
        alder::Options options;
        bool system=false;
        Stop stop;
    };
    struct Small { Photo photo; int edge; QString id; };
    QThreadPool renderPool, previewPool;
    QCache<QString,QImage> images{112*1024};
    QCache<QString,Display> developed{384*1024};
    QSet<QString> waiting;
    std::deque<Small> small;
    QSet<QString> invalid;
    QString shown, wanted, currentLarge;
    int active=0;
    quint64 generation=0;
    QTimer debounce;
    QElapsedTimer slow;
    std::shared_ptr<Work> working;
    std::deque<Work> plan;
    Sensor sensor;
    void pump();
    void next();
public:
    Jobs();
    ~Jobs() override;
    std::function<void(QString,int)> changed;
    std::function<void(Display,bool)> ready;
    QImage thumb(const Photo&,int edge=432);
    void clear();
    void leave();
    void select(const Photo&,const QList<Photo>& neighbors,alder::Options,bool system,int delay);
};
}
