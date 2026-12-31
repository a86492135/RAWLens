// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Jobs.h"
#include <QStorageInfo>
#include <QtWidgets>
namespace lens {
QString resource(const QString& name);
class Home final: public QWidget {
    QImage mountain, diffused;
    QLabel *brand,*subtitle;
    QScrollArea *sources;
    QVBoxLayout *drives,*history;
    QWidget *recent;
    QRect panel;
    void arrange();
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void showEvent(QShowEvent*) override;
public:
    Home();
    void refresh();
    void refreshRecent();
    void setDrives(const QList<QStorageInfo>& volumes,const QSet<QString>& removable={});
    QAction *open,*file,*switchBackground;
    QPushButton *choose,*check,*rescan,*more;
    std::function<void(QString)> chooseDrive,openRecent;
};
class Album final: public QAbstractListModel {
public:
    QList<Photo> photos;
    QList<int> rows;
    int rowCount(const QModelIndex& parent={}) const override {return parent.isValid()?0:int(rows.size());}
    QVariant data(const QModelIndex&,int role)const override;
    const Photo& at(int row)const{return photos.at(rows.at(row));}
    void reset(QList<int> indexes);
    void updateRow(int r){if(r>=0 && r<rowCount()) Q_EMIT dataChanged(index(r),index(r));}
    void add(QList<Photo> batch);
};
class Strip final: public QListView {
public:
    bool film;
    Strip(Album& album, Jobs& jobs,bool film);
    std::function<void(int)> pick,activate,keep,step;
    std::function<void(int,int)> rate;
    void mouseReleaseEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void columns(int target);
private:
    int delta=0,cell=168;
    QElapsedTimer wheelTime;
    int trackpadAxis=0;
};
class Canvas final:public QWidget {
    QImage image;
    af::Regions points;
    qreal scale=1;
    QPointF center{.5,.5},press,previous,zoomAnchor;
    bool dragging=false,pressed=false;
    QVariantAnimation motion;
    QRectF from;
    QCursor plus,minus;
    qreal fit()const;
    qreal inspection()const;
    QRectF imageRect()const;
    void animateFrom(const QRectF&);
    void constrain();
    void change(qreal,QPointF,bool animate=true);
public:
    Canvas();
    QString message;
    bool showPoints=false;
    std::function<void(QString)> zoomText;
    void display(QImage im,af::Regions af={},bool reset=false);
    void zoom(double factor);
    void toggleZoom();
    void actual(bool focus=false);
    void reset();
    void paintEvent(QPaintEvent*)override;
    void resizeEvent(QResizeEvent*)override;
    void wheelEvent(QWheelEvent*)override;
    void mouseDoubleClickEvent(QMouseEvent*)override;
    void mousePressEvent(QMouseEvent*)override;
    void mouseMoveEvent(QMouseEvent*)override;
    void mouseReleaseEvent(QMouseEvent*)override;
};
class Histogram final:public QWidget {
public:
    Display data;
    Histogram(){setFixedHeight(157);}
    void paintEvent(QPaintEvent*)override;
};
}
