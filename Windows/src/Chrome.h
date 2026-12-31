// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>
#include <cmath>

namespace lens::chrome {
// Draw at a consistent optical size, independent of platform symbol fonts.
enum class Symbol { House,Folder,Grid,Single,Drive,Focus,Minus,Plus,Fit,Sliders,Sidebar,
    Previous,Next,Close,Upload,Trash,Star,Rated,Keep,Kept,Scope,Aperture,Shutter,Iso,
    Lower,Raise,More,Selection };
inline QIcon icon(Symbol symbol,QColor ink=QColor("#e6e9f0")){
    QPixmap image(72,72);image.setDevicePixelRatio(3);image.fill(Qt::transparent);
    QPainter p(&image);p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(ink,1.8,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    auto line=[&](int a,int b,int c,int d){p.drawLine(a,b,c,d);};
    auto box=[&](int x,int y,int w,int h,int r=2){p.drawRoundedRect(QRectF(x,y,w,h),r,r);};
    auto circle=[&](int x,int y,int r){p.drawEllipse(QPointF(x,y),r,r);};
    auto path=[&](std::initializer_list<QPointF> pts){p.drawPolyline(pts.begin(),int(pts.size()));};
    auto rotate=[&](int n){p.translate(12,12);p.rotate(n);p.translate(-12,-12);};
    switch(symbol){
    case Symbol::House:
        path({{2,11},{12,3},{22,11}});path({{5,9},{5,20},{10,20},{10,14},{14,14},{14,20},{19,20},{19,9}});break;
    case Symbol::Folder:
        path({{2,8},{2,5},{9,5},{11,7},{21,7},{22,8},{22,19},{21,20},{3,20},{2,19},{2,8}});
        line(2,10,22,10);break;
    case Symbol::Grid:for(int y:{3,14})for(int x:{3,14})box(x,y,7,7);break;
    case Symbol::Single:box(2,5,20,14,3);break;
    case Symbol::Drive:
        box(2,12,20,8);path({{2,14},{5,5},{19,5},{22,14}});line(5,16,6,16);line(15,16,19,16);break;
    case Symbol::Focus:for(int n=0;n<4;++n){path({{3,8},{3,4},{4,3},{8,3}});rotate(90);}break;
    case Symbol::Minus:case Symbol::Plus:
        circle(10,10,7);line(15,15,21,21);line(7,10,13,10);if(symbol==Symbol::Plus)line(10,7,10,13);break;
    case Symbol::Fit:for(int n=0;n<2;++n){line(4,4,10,10);path({{4,10},{4,4},{10,4}});rotate(180);}break;
    case Symbol::Sliders:
        for(int y:{5,12,19}){int x=y==12?16:8;line(2,y,x-2,y);circle(x,y,2);line(x+2,y,22,y);}break;
    case Symbol::Sidebar:box(2,4,20,16,3);line(15,4,15,20);line(18,8,19,8);line(18,12,19,12);break;
    case Symbol::Next:rotate(180);[[fallthrough]];
    case Symbol::Previous:path({{15,4},{7,12},{15,20}});break;
    case Symbol::Close:line(5,5,19,19);line(5,19,19,5);break;
    case Symbol::Upload:
        path({{4,10},{4,21},{20,21},{20,10}});line(12,2,12,15);path({{7,7},{12,2},{17,7}});break;
    case Symbol::Trash:
        line(3,6,21,6);line(9,3,15,3);path({{5,6},{6,21},{18,21},{19,6}});line(10,10,10,17);line(14,10,14,17);break;
    case Symbol::Star:case Symbol::Rated:{
        QPolygonF star;
        for(int i=0;i<10;++i){
            double theta=i*3.141592653589793/5, r=i%2?4.7:10;
            star<<QPointF(12+r*std::sin(theta),12-r*std::cos(theta));
        }
        if(symbol==Symbol::Rated)p.setBrush(ink);
        p.drawPolygon(star);break;
    }
    case Symbol::Keep:case Symbol::Kept:
        if(symbol==Symbol::Kept)p.setBrush(ink);
        circle(12,12,9);
        if(symbol==Symbol::Kept)p.setPen(QPen(QColor("#067367"),2));
        path({{8,12},{11,15},{16,9}});break;
    case Symbol::Scope:
        circle(12,12,8);circle(12,12,1);for(int i=0;i<4;++i){line(12,1,12,6);rotate(90);}break;
    case Symbol::Aperture:
        circle(12,12,10);for(int i=0;i<6;++i){line(10,8,20,8);rotate(60);}break;
    case Symbol::Shutter:
        circle(12,14,8);line(12,6,12,2);line(10,2,14,2);line(18,8,20,6);line(12,14,12,9);break;
    case Symbol::Iso:
        for(int i=0;i<4;++i)p.fillRect(2+i*6,16-4*i,3,4+4*i,ink);break;
    case Symbol::Lower:case Symbol::Raise:
        circle(12,12,10);line(7,12,17,12);if(symbol==Symbol::Raise)line(12,7,12,17);break;
    case Symbol::More:
        p.setBrush(ink);for(int x:{5,12,19})circle(x,12,1);break;
    case Symbol::Selection:
        p.setPen(QPen(ink,1.75,Qt::DashLine));box(2,2,20,20,4);p.fillRect(7,7,10,10,ink);break;
    }
    p.end();return QIcon(image);
}

// Three surfaces from the macOS inspector and filmstrip. Avoid per-frame blur on the photo itself.
class Surface final : public QWidget {
public:
    enum Style { Side,Card,Film };
    explicit Surface(Style s):kind(s){}
private:
    Style kind;
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        const auto r=QRectF(rect()).adjusted(.5,.5,-.5,-.5);
        const int radius=kind==Film?21:kind==Card?18:0;
        QPainterPath path;path.addRoundedRect(r,radius,radius);p.setClipPath(path);
        if(kind!=Card){
            p.fillPath(path,QColor("#191d27"));
            QRadialGradient sky(0,0,415);sky.setColorAt(0,QColor(36,143,209,74));sky.setColorAt(1,Qt::transparent);
            p.fillPath(path,sky);
            QRadialGradient glow(width(),height()*.78,365);glow.setColorAt(0,QColor(98,94,225,64));glow.setColorAt(1,Qt::transparent);
            p.fillPath(path,glow);
        }
        if(kind==Side){p.fillRect(0,0,1,height(),QColor(255,255,255,29));return;}
        QLinearGradient fill(r.topLeft(),r.bottomRight());
        fill.setColorAt(0,QColor(255,255,255,27));fill.setColorAt(.58,QColor(255,255,255,11));fill.setColorAt(1,QColor(42,117,251,10));
        p.fillPath(path,fill);p.setClipping(false);
        QLinearGradient rim(r.topLeft(),r.bottomRight());
        rim.setColorAt(0,QColor(255,255,255,72));rim.setColorAt(.55,QColor(255,255,255,22));rim.setColorAt(1,QColor(255,255,255,44));
        p.setPen(QPen(QBrush(rim),.9));p.drawPath(path);
    }
};

inline QLabel* label(const QString& text,int size=13,bool bold=false,const QString& color="#f1f3f8"){
    auto widget=new QLabel(text);
    widget->setTextFormat(Qt::PlainText);
    widget->setStyleSheet(QString("font-size:%1px;font-weight:%2;color:%3;background:transparent;")
        .arg(size).arg(bold?600:400).arg(color));
    return widget;
}
inline QWidget* divider(bool vertical=false,int extent=20){
    auto w=new QWidget;w->setStyleSheet("background:rgba(255,255,255,35)");
    if(vertical)w->setFixedSize(1,extent);else w->setFixedHeight(1);
    return w;
}

inline void setFlag(QPushButton* b,const char* key,bool on){
    if(b->property(key).isValid()&&b->property(key).toBool()==on)return;
    b->setProperty(key,on);b->style()->unpolish(b);b->style()->polish(b);b->update();
}
}
