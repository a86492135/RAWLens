// SPDX-License-Identifier: GPL-3.0-only
#include "Views.h"
#include <algorithm>
#include <cmath>
#include <QLocale>
#ifdef Q_OS_WIN
#include <QAbstractNativeEventFilter>
#include <windows.h>
#include <dbt.h>
#endif

namespace lens {
QString resource(const QString& name){return QCoreApplication::applicationDirPath()+"/"+name;}
namespace {
const QColor accent("#1f78f7"), selection("#0a84ff"), gold("#ffd60a");

#ifdef Q_OS_WIN
// Windows broadcasts mount/eject events to top-level windows, not their child widgets.
// Coalesce events from card readers with several slots and let Window scan off the UI thread.
class DriveWatch final:public QObject,public QAbstractNativeEventFilter {
    Home* home;
    QTimer debounce;
public:
    explicit DriveWatch(Home* owner):QObject(owner),home(owner){
        debounce.setSingleShot(true);
        connect(&debounce,&QTimer::timeout,this,[this]{
            if(!home->isVisible())return;
            if(home->rescan->isEnabled())home->rescan->click();
            else debounce.start(500);
        });
        qApp->installNativeEventFilter(this);
    }
    ~DriveWatch() override{qApp->removeNativeEventFilter(this);}
    bool nativeEventFilter(const QByteArray& type,void* message,qintptr*) override{
        if(type!="windows_generic_MSG")return false;
        const auto* event=static_cast<const MSG*>(message);
        if(event->message==WM_DEVICECHANGE &&
           (event->wParam==DBT_DEVICEARRIVAL || event->wParam==DBT_DEVICEREMOVECOMPLETE))
            debounce.start(250);
        return false;
    }
};
#endif

QFont fontAt(int pixels,int weight=400){
    QFont f=QApplication::font();f.setPixelSize(pixels);f.setWeight(QFont::Weight(weight));return f;
}
void cover(QPainter& p,const QRectF& dst,const QImage& im,bool topLeading=false){
    if(im.isNull() || dst.isEmpty())return;
    const qreal ratio=std::min(im.width()/dst.width(),im.height()/dst.height());
    QSizeF size=dst.size()*ratio;
    QPointF origin=topLeading ? QPointF() : QPointF((im.width()-size.width())*.5,(im.height()-size.height())*.5);
    p.drawImage(dst,im,QRectF(origin,size));
}
void folderIcon(QPainter& p,QPointF center,QColor color){
    p.save();p.translate(center);
    QPainterPath path;
    path.moveTo(-10,-5);path.quadTo(-10,-8,-7,-8);path.lineTo(-2,-8);path.lineTo(0,-6);
    path.lineTo(7,-6);path.quadTo(10,-6,10,-3);path.lineTo(10,5);
    path.quadTo(10,8,7,8);path.lineTo(-7,8);path.quadTo(-10,8,-10,5);path.closeSubpath();
    path.addRoundedRect(-8,-4,16,1.4,.7,.7);
    p.fillPath(path,color);p.restore();
}
void driveIcon(QPainter& p,QPointF center,QColor color){
    p.save();p.translate(center);
    QPainterPath path;
    path.moveTo(-10,0);path.lineTo(-7,-5);path.quadTo(-6,-7,-4,-7);
    path.lineTo(4,-7);path.quadTo(6,-7,7,-5);path.lineTo(10,0);
    path.quadTo(9,-1,7,-1);path.lineTo(-7,-1);path.quadTo(-9,-1,-10,0);
    path.addRoundedRect(-10,0,20,7,3,3);
    path.addRoundedRect(-7,2.5,8,2,1,1);path.addEllipse(QPointF(6,3.5),1.1,1.1);
    p.fillPath(path,color);p.restore();
}

// Vector glyphs keep the same weight at 100%, 125% and 200% Windows scaling.
class HomeButton final:public QPushButton {
public:
    enum Kind { Choose, Update, Refresh, More };
    HomeButton(QWidget* parent,Kind kind,const QString& label):QPushButton(label,parent),kind(kind){
        setAccessibleName(label);setCursor(Qt::PointingHandCursor);
        setStyleSheet("QPushButton{background:transparent;border:none;padding:0} QPushButton::menu-indicator{image:none}");
    }
private:
    Kind kind;
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        const QRectF r=QRectF(rect()).adjusted(.7,.7,-.7,-.7);
        const bool primary=kind==Choose, circle=kind==Refresh;
        QColor surface=primary ? QColor(Qt::white) : circle ? QColor(255,255,255,25) : QColor(15,24,35,195);
        if(isDown()) surface=primary ? QColor("#d8dfeb") : QColor(37,52,72,225);
        else if(underMouse()) surface=primary ? QColor("#eef5ff") : circle ? QColor(255,255,255,55) : QColor(49,64,83,230);
        p.setPen(hasFocus() && window()->testAttribute(Qt::WA_KeyboardFocusChange) ? QPen(QColor("#65bcff"),1.4) : QPen(Qt::NoPen));p.setBrush(surface);
        p.drawRoundedRect(r,r.height()/2,r.height()/2);
        if(!isEnabled())p.setOpacity(.45);
        const qreal y=r.center().y();
        if(primary){
            const QColor ink("#0f1c2e");
            folderIcon(p,{32,y},ink);
            p.setPen(ink);p.setFont(fontAt(15,600));p.drawText(QRectF(51,0,width()-118,height()),Qt::AlignVCenter,text());
            p.setPen(QColor(15,28,46,149));p.setFont(fontAt(13,500));
            p.drawText(QRectF(width()-76,0,53,height()),Qt::AlignRight|Qt::AlignVCenter,"Ctrl+O");
        }else if(kind==More){
            p.setPen(Qt::NoPen);p.setBrush(Qt::white);
            for(int i:{-6,0,6})p.drawEllipse(QPointF(r.center().x()+i,y),1.65,1.65);
        }else{
            if(!circle){
                p.setFont(fontAt(12,500));p.setPen(Qt::white);
                p.drawText(QRectF(35,0,width()-42,height()),Qt::AlignVCenter,text());
            }
            p.translate(circle?r.center().x():21.,y);
            p.setPen(QPen(Qt::white,1.45,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            if(circle){
                p.drawArc(QRectF(-5,-5,10,10),53*16,-320*16);
                p.drawPolyline(QPolygonF{{2,-7},{0,-5},{2,-3}});
            }else{
                for(int i=0;i<2;++i){
                    p.drawArc(QRectF(-5.5,-5.5,11,11),12*16,137*16);
                    p.drawPolyline(QPolygonF{{2,-2},{5.5,-.8},{6.8,-4}});
                    p.rotate(180);
                }
            }
        }
    }
};

class SourceButton final:public QPushButton {
    QString detail;
    QColor tint;
    bool folder;
public:
    SourceButton(QString name,QString subtitle,QString path,QColor color,bool isFolder):
        QPushButton(name),detail(std::move(subtitle)),tint(color),folder(isFolder){
        setFixedHeight(59);setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        setCursor(Qt::PointingHandCursor);setToolTip(QDir::toNativeSeparators(path));
        setAccessibleName(name);setAccessibleDescription(detail);
        setStyleSheet("QPushButton{background:transparent;border:none;padding:0}");
    }
    void paintEvent(QPaintEvent*) override{
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        bool hover=underMouse()||hasFocus();
        p.setPen(Qt::NoPen);
        if(hover||isDown()){
            p.setBrush(QColor(255,255,255,isDown()?18:31));p.drawRoundedRect(rect(),14,14);
        }
        auto plate=tint;plate.setAlpha(41);
        p.setBrush(plate);p.drawRoundedRect(12,11,37,37,11,11);
        if(folder)folderIcon(p,{30.5,29.5},tint);else driveIcon(p,{30.5,29.5},tint);
        const int w=width()-97;
        p.setFont(fontAt(14,600));p.setPen(Qt::white);
        p.drawText(QRect(62,9,w,21),Qt::AlignVCenter,p.fontMetrics().elidedText(text(),Qt::ElideMiddle,w));
        p.setFont(fontAt(12));p.setPen(QColor(255,255,255,179));
        p.drawText(QRect(62,31,w,18),Qt::AlignVCenter,p.fontMetrics().elidedText(detail,Qt::ElideMiddle,w));
        p.translate(width()-20,29.5);
        p.setPen(QPen(QColor(255,255,255,hover?241:117),1.55,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);p.drawPolyline(QPolygonF{{-1.5,-4},{2,0},{-1.5,4}});
    }
};
void emptyRows(QVBoxLayout* rows){
    while(auto item=rows->takeAt(0)){delete item->widget();delete item;}
}
QVBoxLayout* sourceGroup(QWidget* parent,const QString& heading,QPushButton* action){
    auto group=new QVBoxLayout(parent);group->setContentsMargins(0,0,0,0);group->setSpacing(0);
    auto top=new QHBoxLayout;top->setContentsMargins(12,0,12,7);
    auto label=new QLabel(heading);label->setFont(fontAt(17,600));label->setFixedHeight(action->height());
    top->addWidget(label);top->addStretch();top->addWidget(action);
    auto rows=new QVBoxLayout;rows->setSpacing(0);group->addLayout(top);group->addLayout(rows);
    return rows;
}
}
Home::Home(){
    setObjectName("home");
    brand=new QLabel("RawLens",this);subtitle=new QLabel("拖入照片或文件夹，开始选片",this);
    brand->setStyleSheet("color:white;background:transparent");
    subtitle->setFont(fontAt(16,500));subtitle->setStyleSheet("color:rgba(255,255,255,214);background:transparent");
    auto shadow=new QGraphicsDropShadowEffect(brand);
    shadow->setBlurRadius(8);shadow->setOffset(0,2);shadow->setColor(QColor(0,0,0,56));brand->setGraphicsEffect(shadow);
    choose=new HomeButton(this,HomeButton::Choose,"选择照片或文件夹");
    check=new HomeButton(this,HomeButton::Update,"检查更新");
    more=new HomeButton(this,HomeButton::More,"更多选项");more->setToolTip("更多选项");
    auto choices=new QMenu(choose);
    file=choices->addAction("打开照片…\tCtrl+O");open=choices->addAction("打开文件夹…\tCtrl+Shift+O");
    choose->setMenu(choices);choose->setToolTip("打开照片  Ctrl+O\n打开文件夹  Ctrl+Shift+O");
    switchBackground=new QAction("切换首页背景",this);
    connect(switchBackground,&QAction::triggered,this,[this]{
        QSettings s;s.setValue("evening",!s.value("evening").toBool());refresh();
    });
    sources=new QScrollArea(this);sources->setFrameShape(QFrame::NoFrame);sources->setWidgetResizable(true);
    sources->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    sources->setStyleSheet("QScrollArea, QLabel {background:transparent;border:none;color:white}"
                           "QScrollBar:vertical{background:transparent;width:6px}"
                           "QScrollBar::handle:vertical{background:rgba(255,255,255,80);min-height:24px;border-radius:3px}"
                           "QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical{height:0}");
    auto content=new QWidget;sources->setWidget(content);content->setAutoFillBackground(false);
    sources->viewport()->setAutoFillBackground(false);
    auto sections=new QVBoxLayout(content);sections->setContentsMargins(0,0,0,0);sections->setSpacing(0);
    sections->setAlignment(Qt::AlignTop);sections->setSizeConstraint(QLayout::SetMinAndMaxSize);
    auto disks=new QWidget;sections->addWidget(disks);
    rescan=new HomeButton(disks,HomeButton::Refresh,"刷新磁盘");rescan->setToolTip("刷新磁盘");rescan->setFixedSize(28,28);
    drives=sourceGroup(disks,"存储设备",rescan);
    recent=new QWidget;auto recentBox=new QVBoxLayout(recent);recentBox->setContentsMargins(0,0,0,0);recentBox->setSpacing(0);
    auto separator=new QFrame;separator->setFixedHeight(1);separator->setStyleSheet("background:rgba(255,255,255,36);margin:0 12px");
    recentBox->addSpacing(15);recentBox->addWidget(separator);recentBox->addSpacing(15);
    auto folders=new QWidget;recentBox->addWidget(folders);sections->addWidget(recent);
    auto clear=new QPushButton("清除记录");clear->setCursor(Qt::PointingHandCursor);clear->setFixedHeight(24);
    clear->setToolTip("仅清除列表，保留原片和标记");
    clear->setStyleSheet("QPushButton{background:transparent;border:none;color:rgba(255,255,255,185);font-size:12px;padding:0}"
                         "QPushButton:hover,QPushButton:focus{color:white}");
    history=sourceGroup(folders,"最近打开",clear);
    connect(clear,&QPushButton::clicked,this,[this]{QSettings().remove("folders");refreshRecent();});
#ifdef Q_OS_WIN
    new DriveWatch(this);
#endif
    setDrives({});refreshRecent();refresh();
}
void Home::refresh(){
    mountain=QImage(resource(QSettings().value("evening").toBool()?"Afterglow.png":"Sunrise.png"));
    diffused=mountain.scaledToWidth(38,Qt::SmoothTransformation);update();
}
void Home::setDrives(const QList<QStorageInfo>& volumes,const QSet<QString>& removable){
    emptyRows(drives);
    auto add=[this](QString name,QString detail,QString path,bool external){
        auto row=new SourceButton(name,detail,path,external?QColor("#ff9f0a"):QColor("#5ac8fa"),false);
        connect(row,&QPushButton::clicked,this,[this,path]{if(chooseDrive)chooseDrive(path);});
        drives->addWidget(row);
    };
    for(const auto& volume:volumes){
        const auto path=volume.rootPath();
        const bool ext=removable.contains(path);
        QString detail=ext?"外接存储":path.startsWith("//")?"网络存储":"本机磁盘";
        if(volume.bytesAvailable()>=0)
            detail+="  ·  "+QLocale().formattedDataSize(volume.bytesAvailable(),1,QLocale::DataSizeSIFormat)+" 可用";
        QString name=volume.displayName();
        if(name.isEmpty())name=QDir::toNativeSeparators(path);
#ifdef Q_OS_WIN
        else if(path.size()>=2 && path[1]==':' && !name.contains(path.left(2),Qt::CaseInsensitive))
            name+=" ("+path.left(2)+")";
#endif
        add(name,detail,path,ext);
    }
    if(!drives->count())add("浏览磁盘","选择照片文件夹",QDir::rootPath(),false);
    arrange();
}
void Home::refreshRecent(){
    emptyRows(history);
    const auto paths=QSettings().value("folders").toStringList();
    for(const auto& path:paths){
        QFileInfo folder(path);
        QString name=folder.fileName();if(name.isEmpty())name=QDir::toNativeSeparators(path);
        auto row=new SourceButton(name,QDir::toNativeSeparators(folder.path()),path,QColor("#75c4ff"),true);
        connect(row,&QPushButton::clicked,this,[this,path]{if(openRecent)openRecent(path);});
        history->addWidget(row);
    }
    recent->setVisible(!paths.isEmpty());arrange();
}
void Home::showEvent(QShowEvent* event){
    QWidget::showEvent(event);refreshRecent();rescan->click();
}
void Home::resizeEvent(QResizeEvent* event){QWidget::resizeEvent(event);arrange();}
void Home::arrange(){
    const int inset=std::clamp(qRound(width()*.057),40,84);
    const int bottom=height()-std::clamp(qRound(height()*.084),34,86);
    const int cardW=std::clamp(qRound(width()*.32),330,420);
    // Include both header heights and the 31 px divider only when there are recents.
    const int cardH=std::min(bottom-64,36+35+drives->count()*59+(recent->isHidden()?0:62+history->count()*59));
    panel=QRect(width()-inset-cardW,bottom-cardH,cardW,cardH);
    sources->setGeometry(panel.adjusted(10,18,-10,-18));
    auto title=fontAt(std::clamp(qRound(width()*.055),50,74),700);
#ifdef Q_OS_WIN
    title.setFamilies({"Arial Rounded MT Bold","Segoe UI Variable Display","Segoe UI"});
#else
    title.setFamilies({"Arial Rounded MT Bold","Helvetica Neue"});
#endif
    title.setLetterSpacing(QFont::AbsoluteSpacing,-2);
    brand->setFont(title);
    const int textW=panel.left()-inset-20;
    int y=bottom-49;
    choose->setGeometry(inset,y,246,49);
    y-=height()<600?20:27;
    subtitle->setGeometry(inset,y-24,textW,24);
    const int h=QFontMetrics(title).height()+4;
    brand->setGeometry(inset,y-29-h,textW,h);
    more->setGeometry(width()-57,10,33,33);check->setGeometry(width()-165,10,100,33);
    update();
}
void Home::paintEvent(QPaintEvent*){
    QPainter p(this);p.setRenderHint(QPainter::SmoothPixmapTransform);p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(),QColor("#111823"));cover(p,rect(),mountain,true);
    QLinearGradient foot(0,0,0,height());
    foot.setColorAt(.32,QColor(0,0,0,0));foot.setColorAt(.59,QColor(0,0,0,54));
    foot.setColorAt(1,QColor(0,0,0,179));p.fillRect(rect(),foot);
    QLinearGradient side(width()*.5,0,width(),0);
    side.setColorAt(0,QColor(0,0,0,0));side.setColorAt(1,QColor(0,0,0,41));p.fillRect(rect(),side);
    QPainterPath shape;shape.addRoundedRect(QRectF(panel).adjusted(.5,.5,-.5,-.5),29,29);
    p.save();p.setClipPath(shape);cover(p,rect(),diffused,true);
    p.fillRect(panel,QColor(23,34,49,239));p.restore();
    p.setPen(QPen(QColor(255,255,255,30),.85));p.setBrush(Qt::NoBrush);p.drawPath(shape);
}
QVariant Album::data(const QModelIndex& i,int role)const{
    if(!i.isValid() || i.row()>=rows.size())return {};
    if(role==Qt::DisplayRole || role==Qt::AccessibleTextRole)return at(i.row()).name;
    if(role==Qt::ToolTipRole)return at(i.row()).path;
    return {};
}
void Album::reset(QList<int> indexes){
    beginResetModel();rows=std::move(indexes);endResetModel();
}
void Album::add(QList<Photo> batch) {
    if(batch.isEmpty())return;
    beginInsertRows({},rowCount(),int(rowCount()+batch.size()-1));
    for(auto& p:batch){rows<<int(photos.size());photos<<std::move(p);}
    endInsertRows();
}
namespace {
// Shared drawing and hit targets, matching the 12-point grid gutter and 113-point film pitch.
struct TileGeometry {
    QRectF photo,keep,caption,ratings;
    explicit TileGeometry(QRectF cell){
        photo=cell.adjusted(6,8,-6,-54);
        keep=QRectF(photo.topLeft()+QPointF(4,4),QSizeF(24,24));
        caption=QRectF(photo.left(),photo.bottom(),photo.width(),21);
        ratings=QRectF(photo.center().x()-50,caption.bottom(),100,24);
    }
};
void drawStar(QPainter& p,QPointF center,double radius,bool filled){
    QPolygonF points;
    for(int i=0;i<10;++i){
        const double angle=i*.6283185307179586,r=i%2 ? radius*.456:radius;
        points<<center+QPointF(std::sin(angle)*r,-std::cos(angle)*r);
    }
    p.setPen(QPen(filled?gold:QColor("#75777c"),.95,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    p.setBrush(filled?QBrush(gold):QBrush(Qt::NoBrush));p.drawPolygon(points);
}
void drawKeep(QPainter& p,QPointF center,bool kept,bool film){
    const int radius=film?7:9;
    p.setBrush(kept?selection:QColor(0,0,0,115));
    p.setPen(QPen(QColor(255,255,255,kept?255:179),1));p.drawEllipse(center,radius,radius);
    if(!kept)return;
    p.setPen(QPen(Qt::white,1.7,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    p.drawPolyline(QPolygonF{center+QPointF(-4,0),center+QPointF(-1,3),center+QPointF(4,-3)});
}
class Thumbnail final:public QStyledItemDelegate {
    Album& album; Jobs& jobs; Strip* list;
public:
    Thumbnail(Album& a,Jobs& j,Strip* w):QStyledItemDelegate(w),album(a),jobs(j),list(w){}
    QSize sizeHint(const QStyleOptionViewItem&,const QModelIndex&)const override{return list->gridSize();}
    void paint(QPainter* p,const QStyleOptionViewItem& opt,const QModelIndex& idx)const override{
        const auto& item=album.at(idx.row());
        const bool film=list->film,current=opt.state & QStyle::State_Selected;
        const auto geometry=TileGeometry(opt.rect);
        const auto photo=jobs.thumb(item);
        QRectF tile=geometry.photo;
        p->save();p->setRenderHint(QPainter::Antialiasing);p->setRenderHint(QPainter::SmoothPixmapTransform);
        if(film){
            tile=QRectF(0,0,100,65);tile.moveCenter(QRectF(opt.rect).center());
            if(current){
                const auto halo=tile.adjusted(-3,-3,3,3);
                p->setBrush(accent);p->setPen(QPen(QColor(31,120,247,103),5));
                p->drawRoundedRect(halo,13,13);
                p->setPen(QPen(Qt::white,2));p->drawRoundedRect(halo,13,13);
            }else tile.adjust(3,2,-3,-2);
        }
        QPainterPath clip;
        if(film)clip.addRoundedRect(tile,10,10);
        else clip.addRoundedRect(tile.adjusted(1,1,-1,-1),11,11);
        p->save();p->setClipPath(clip);p->fillRect(tile,QColor("#161616"));
        if(!photo.isNull()){
            if(film)cover(*p,tile,photo);
            else{
                QRectF fit(QPointF(),QSizeF(photo.size()).scaled(tile.size(),Qt::KeepAspectRatio));
                fit.moveCenter(tile.center());p->drawImage(fit,photo);
            }
        }else{
            p->setFont(fontAt(11,500));p->setPen(QColor("#98a2af"));
            p->drawText(tile,Qt::AlignCenter,QFileInfo(item.path).suffix().toUpper());
        }
        if(!film && (item.locked || !item.jpeg.isEmpty())){
            QString badge=item.jpeg.isEmpty()?QString():QString("JPG+RAW");
            if(item.locked)badge.prepend(badge.isEmpty()?"已锁":"已锁  ");
            p->setFont(fontAt(10,600));const auto w=p->fontMetrics().horizontalAdvance(badge)+12;
            QRectF r(tile.right()-w-6,tile.y()+6,w,19);
            p->setPen(Qt::NoPen);p->setBrush(QColor(0,0,0,169));p->drawRoundedRect(r,9.5,9.5);
            p->setPen(Qt::white);p->drawText(r,Qt::AlignCenter,badge);
        }
        if(!film)drawKeep(*p,geometry.keep.center(),item.kept,false);
        else{
            if(item.kept)drawKeep(*p,tile.topLeft()+QPointF(11,11),true,true);
            if(item.rating>0){
                QRectF r(tile.left()+4,tile.bottom()-21,item.rating*11+9,17);
                p->setPen(Qt::NoPen);p->setBrush(QColor(0,0,0,196));p->drawRoundedRect(r,8.5,8.5);
                for(int i=0;i<item.rating;++i)drawStar(*p,{r.left()+10+i*11,r.center().y()},5,true);
            }
        }
        p->restore();
        if((current&&!film) || (!current&&(opt.state & QStyle::State_MouseOver))){
            p->setBrush(Qt::NoBrush);p->setPen(QPen(current?selection:QColor(255,255,255,110),current?3:1));p->drawPath(clip);
        }
        if(!film){
            p->setFont(fontAt(11,500));p->setPen(current?Qt::white:QColor("#a6a7ac"));
            p->drawText(geometry.caption.adjusted(0,4,0,0),Qt::AlignCenter,
                        p->fontMetrics().elidedText(item.name,Qt::ElideMiddle,int(tile.width())));
            for(int i=0;i<5;++i)drawStar(*p,{geometry.ratings.left()+10+i*20,geometry.ratings.center().y()},6.5,i<item.rating);
        }
        p->restore();
    }
};
}
Strip::Strip(Album& album,Jobs& jobs,bool bottom):film(bottom){
    setModel(&album);setViewMode(IconMode);setUniformItemSizes(true);setMovement(Static);
    setFlow(LeftToRight);setWrapping(!film);setResizeMode(Adjust);setMouseTracking(true);
    setSelectionMode(SingleSelection);
    setHorizontalScrollMode(ScrollPerPixel);setVerticalScrollMode(ScrollPerPixel);
    setItemDelegate(new Thumbnail(album,jobs,this));setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    if(film){
        setFixedHeight(78);setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setStyleSheet("QListView{background:transparent;border:none;outline:none}");
        viewport()->setAutoFillBackground(false);
    }else{
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);setViewportMargins(12,10,12,8);
        setStyleSheet("QListView{background:#101319;border:none;outline:none}");
    }
    columns(cell);
}
void Strip::columns(int target){
    const bool changed=cell!=target;
    cell=std::max(112,target);
    // IconMode wraps at equality, so reserve one pixel to avoid losing a full column.
    const int w=std::max(1,viewport()->width()-1);
    const int pitch=w/std::max(1,w/(cell+12));
    const QSize size=film?QSize(113,78):QSize(pitch,qRound((pitch-12)/1.5)+62);
    if(size==gridSize())return;
    setGridSize(size);
    if(changed && currentIndex().isValid())scrollTo(currentIndex(),PositionAtCenter);
}
void Strip::resizeEvent(QResizeEvent* e){QListView::resizeEvent(e);columns(cell);}
void Strip::mouseReleaseEvent(QMouseEvent* e){
    const auto index=indexAt(e->pos());QListView::mouseReleaseEvent(e);
    if(!index.isValid() || e->button()!=Qt::LeftButton)return;
    const int row=index.row();
    if(film){activate(row);return;}
    const TileGeometry geometry(visualRect(index));
    const auto pt=e->position();
    if(e->modifiers().testFlag(Qt::ControlModifier)||geometry.caption.contains(pt))pick(row);
    else if(geometry.keep.contains(pt))keep(row);
    else if(geometry.ratings.contains(pt))rate(row,std::min(5,int((pt.x()-geometry.ratings.x())/20)+1));
    else if(geometry.photo.contains(pt))activate(row);
}
void Strip::wheelEvent(QWheelEvent* e){
    if(!film){QListView::wheelEvent(e);return;}
    const bool precise=!e->pixelDelta().isNull();
    const auto move=precise?e->pixelDelta():e->angleDelta();
    if(e->phase()==Qt::ScrollBegin || !wheelTime.isValid() || wheelTime.elapsed()>250){
        trackpadAxis=0;delta=0;
    }
    wheelTime.restart();
    if(!move.isNull() && (!precise || !trackpadAxis))
        trackpadAxis=std::abs(move.x())>std::abs(move.y())?1:2;
    if(trackpadAxis==1){
        if(precise)horizontalScrollBar()->setValue(horizontalScrollBar()->value()-move.x());
        else QListView::wheelEvent(e);
    }else if(e->phase()!=Qt::ScrollMomentum){
        if((delta<0 && move.y()>0)||(delta>0 && move.y()<0))delta=0;
        delta+=move.y();
        const int threshold=precise?57:120;
        if(std::abs(delta)>=threshold){step(std::clamp(-delta/threshold,-4,4));delta%=threshold;}
    }
    if(e->phase()==Qt::ScrollEnd){trackpadAxis=0;delta=0;}
    e->accept();
}
namespace {
QCursor lensCursor(bool minus){
    QPixmap mark(52,52);mark.fill(Qt::transparent);mark.setDevicePixelRatio(2);
    QPainter p(&mark);p.setRenderHint(QPainter::Antialiasing);
    QPainterPath lens;lens.addEllipse(QPointF(11,11),8,8);
    lens.moveTo(17,17);lens.lineTo(24,24);lens.moveTo(7,11);lens.lineTo(15,11);
    if(!minus){lens.moveTo(11,7);lens.lineTo(11,15);}
    p.strokePath(lens,QPen(Qt::white,4,Qt::SolidLine,Qt::RoundCap));
    p.strokePath(lens,QPen(Qt::black,2,Qt::SolidLine,Qt::RoundCap));
    p.end();return QCursor(mark,11,11);
}
}
Canvas::Canvas():plus(lensCursor(false)),minus(lensCursor(true)){
    setMinimumSize(265,215);setMouseTracking(true);setAttribute(Qt::WA_OpaquePaintEvent);
    motion.setStartValue(0.);motion.setEndValue(1.);motion.setDuration(235);
    QEasingCurve ease(QEasingCurve::BezierSpline);ease.addCubicBezierSegment({.19,.78},{.22,1},{1,1});
    motion.setEasingCurve(ease);connect(&motion,&QVariantAnimation::valueChanged,this,[this]{update();});
}
qreal Canvas::fit()const{
    if(image.isNull() || width()<=0 || height()<=0)return 1;
    return std::min(double(width())/image.width(),double(height())/image.height());
}
qreal Canvas::inspection()const{return fit()*devicePixelRatioF()>=1 ? fit()*2 : 1/devicePixelRatioF();}
QRectF Canvas::imageRect()const{
    QSizeF size=QSizeF(image.size())*scale;
    QPointF origin(width()*.5-center.x()*size.width(),height()*.5-center.y()*size.height());
    const auto dpr=devicePixelRatioF();
    if(qAbs(scale*dpr-1)<1e-7)origin=QPointF(qRound(origin.x()*dpr)/dpr,qRound(origin.y()*dpr)/dpr);
    // Interpolating image and focus bounds together keeps the cursor's anchor steady.
    if(motion.state()==QAbstractAnimation::Running){
        const auto t=motion.currentValue().toReal();
        origin=from.topLeft()*(1-t)+origin*t;size=from.size()*(1-t)+size*t;
    }
    return QRectF(origin,size);
}
void Canvas::animateFrom(const QRectF& start){
    motion.stop();
    if(start.isEmpty() || start==imageRect() || !style()->styleHint(QStyle::SH_Widget_Animate))return;
#ifdef Q_OS_WIN
    BOOL enabled=FALSE;
    if(!SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&enabled,0) || !enabled)return;
#endif
    from=start;motion.start();
}
void Canvas::constrain(){
    scale=std::clamp(scale,fit(),std::max(16./devicePixelRatioF(),fit()*2));
    auto clamp=[](double c,double half){return half>=.5?.5:std::clamp(c,half,1-half);};
    if(!image.isNull()){
        center={clamp(center.x(),width()/(2.*scale*image.width())),clamp(center.y(),height()/(2.*scale*image.height()))};
        if(zoomText)zoomText(QString::number(qRound(scale*devicePixelRatioF()*100))+"%");
        if(dragging)setCursor(Qt::ClosedHandCursor);
        else setCursor(scale>fit()+1e-7 ? minus:plus);
    }else unsetCursor();
    update();
}
void Canvas::display(QImage im,af::Regions af,bool start){
    // An inspection click on the camera preview still means 1:1 on the developed RAW.
    // Keep the same point under the cursor while the preview's pixel dimensions change.
    const bool inspecting=!start && !image.isNull() && !im.isNull() &&
        image.size()!=im.size() && qFuzzyCompare(scale,inspection());
    const auto previousFrame=inspecting?imageRect():QRectF();
    const double relative=scale/fit();
    motion.stop();
    image=std::move(im);points=std::move(af);
    if(start||image.isNull()){center={.5,.5};scale=fit();dragging=pressed=false;}
    else scale=fit()*relative;
    if(inspecting){
        change(inspection(),zoomAnchor,false);animateFrom(previousFrame);return;
    }
    constrain();
}
void Canvas::reset(){change(fit(),QRectF(rect()).center());}
void Canvas::change(qreal next,QPointF at,bool animate){
    if(image.isNull())return;
    const auto start=imageRect();
    zoomAnchor=at;
    next=std::clamp(next,fit(),std::max(16./devicePixelRatioF(),fit()*2));
    auto d=(at-QRectF(rect()).center())*(1./scale-1./next);
    center+=QPointF(d.x()/image.width(),d.y()/image.height());scale=next;constrain();
    if(animate)animateFrom(start);else motion.stop();
}
void Canvas::zoom(double factor){change(scale*factor,QRectF(rect()).center());}
void Canvas::toggleZoom(){change(scale>fit()+1e-7 ? fit():inspection(),QRectF(rect()).center());}
void Canvas::actual(bool focus){
    if(image.isNull())return;
    const auto start=imageRect();
    zoomAnchor=QRectF(rect()).center();
    scale=inspection();
    if(focus&&!points.empty())center={points.front().x,points.front().y};
    constrain();animateFrom(start);
}
void Canvas::resizeEvent(QResizeEvent* e){
    motion.stop();
    zoomAnchor=QRectF(rect()).center();
    if(!image.isNull() && e->oldSize().isValid()){
        double old=std::min(double(e->oldSize().width())/image.width(),double(e->oldSize().height())/image.height());
        if(scale<=old+.00001)scale=fit();
    }
    constrain();
}
void Canvas::paintEvent(QPaintEvent*){
    QPainter p(this);p.fillRect(rect(),QColor("#0b0b0b"));
    if(!image.isNull()){
        const auto r=imageRect();
        p.setRenderHint(QPainter::SmoothPixmapTransform,r.width()*devicePixelRatioF()<image.width());
        p.drawImage(r,image);
        if(showPoints)for(const auto& a:points){
            double w=a.w>0?a.w*r.width():20.,h=a.h>0?a.h*r.height():20.;
            QRectF box(r.x()+a.x*r.width()-w*.5,r.y()+a.y*r.height()-h*.5,w,h);
            box=box.intersected(r);
            p.setPen(QPen(Qt::black,3.6));p.drawRect(box);p.setPen(QPen(QColor("#ff424d"),1.7));p.drawRect(box);
        }
    }
    if(!message.isEmpty()){
        p.setFont(fontAt(13,500));QString t=p.fontMetrics().elidedText(message,Qt::ElideMiddle,width()-60);
        const int w=p.fontMetrics().horizontalAdvance(t)+24;
        QRect r((width()-w)/2,height()-50,w,34);
        p.setRenderHint(QPainter::Antialiasing);p.setPen(Qt::NoPen);p.setBrush(QColor(0,0,0,185));p.drawRoundedRect(r,17,17);
        p.setPen(Qt::white);p.drawText(r,Qt::AlignCenter,t);
    }
}
void Canvas::wheelEvent(QWheelEvent* e){
    const bool precise=!e->pixelDelta().isNull();
    const double delta=precise?e->pixelDelta().y()*.006:e->angleDelta().y()*.14/120;
    if(delta!=0)change(scale*std::exp(std::clamp(delta,-.6,.6)),e->position(),!precise);
    e->accept();
}
void Canvas::mouseDoubleClickEvent(QMouseEvent*){
    // A first click already toggled zoom. Suppress the second release.
    dragging=pressed=false;
}
void Canvas::mousePressEvent(QMouseEvent* e){
    if(e->button()==Qt::RightButton){reset();return;}
    if(e->button()!=Qt::LeftButton||image.isNull())return;
    press=previous=e->position();pressed=true;dragging=false;
}
void Canvas::mouseReleaseEvent(QMouseEvent* e){
    if(!pressed||e->button()!=Qt::LeftButton)return;
    pressed=false;
    if(!dragging&&rect().contains(e->pos())){
        if(e->modifiers().testFlag(Qt::AltModifier)||scale>fit()+1e-7)reset();
        else change(inspection(),e->position());
    }
    dragging=false;constrain();
}
void Canvas::mouseMoveEvent(QMouseEvent* e){
    if(!pressed || image.isNull() || !(e->buttons()&Qt::LeftButton))return;
    if(!dragging && QLineF(press,e->position()).length()<3)return;
    dragging=true;
    if(scale<=fit()+1e-7)return;
    motion.stop();
    zoomAnchor=QRectF(rect()).center();
    auto d=previous-e->position();previous=e->position();
    center+=QPointF(d.x()/(scale*image.width()),d.y()/(scale*image.height()));constrain();
}
void Histogram::paintEvent(QPaintEvent*){
    QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
    const auto bounds=QRectF(rect()).adjusted(.5,.5,-.5,-.5);
    QLinearGradient plate(bounds.topLeft(),bounds.bottomRight()),rim(bounds.topLeft(),bounds.bottomRight());
    plate.setColorAt(0,QColor(255,255,255,29));plate.setColorAt(.5,QColor(255,255,255,11));plate.setColorAt(1,QColor(0,122,255,9));
    rim.setColorAt(0,QColor(255,255,255,82));rim.setColorAt(.5,QColor(255,255,255,22));rim.setColorAt(1,QColor(255,255,255,43));
    p.setBrush(plate);p.setPen(QPen(QBrush(rim),.85));p.drawRoundedRect(bounds,18,18);
    p.save();p.translate(14,14);const int w=width()-28,h=110;
    p.setClipRect(QRectF(0,0,w,h));
    p.setPen(QPen(QColor(255,255,255,26),.6));
    for(int i=1;i<=3;++i)p.drawLine(QPointF(w*i/4.,0),QPointF(w*i/4.,h));
    const QColor rgb[]={QColor("#ff453a"),QColor("#30d158"),QColor("#0a84ff")};
    if(data){
        // Use the same clipped RGB peak and separate luminance trace as Inspector.swift.
        std::array<quint32,768> bins;
        for(int i=0;i<3;++i)std::copy_n(data->hist[i].begin(),256,bins.begin()+256*i);
        std::nth_element(bins.begin(),bins.begin()+761,bins.end());
        const auto peak=std::max(1u,bins[761]);
        p.setCompositionMode(QPainter::CompositionMode_Plus);
        for(int c=0;c<4;++c){
            QPolygonF line;line.reserve(258);
            for(int i=0;i<256;++i)
                line<<QPointF(w*i/255.,h*(1-std::min(1.,std::sqrt(double(data->hist[c][i])/peak))));
            if(c==3){p.setPen(QPen(QColor(255,255,255,219),1));p.drawPolyline(line);}
            else{
                QColor color=rgb[c];color.setAlpha(117);p.setBrush(color);p.setPen(Qt::NoPen);
                line<<QPointF(w,h)<<QPointF(0,h);p.drawPolygon(line);
            }
        }
    }
    p.restore();p.setPen(Qt::NoPen);
    for(int i=0;i<3;++i){p.setBrush(rgb[i]);p.drawEllipse(QPointF(16.5+i*9,136.5),2.5,2.5);}
    p.setFont(fontAt(11));p.setPen(QColor(255,255,255,164));
    const QRectF text(41,127,width()-55,19);
    p.drawText(text,Qt::AlignLeft|Qt::AlignVCenter,"RGB + 亮度");
    p.drawText(text,Qt::AlignRight|Qt::AlignVCenter,!data?"—":data->raw&&data->full?"全尺寸":"采样");
}
}
