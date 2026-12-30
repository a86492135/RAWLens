// SPDX-License-Identifier: GPL-3.0-only
#include "Views.h"
#include <cmath>
namespace lens {
QString resource(const QString& name){return QCoreApplication::applicationDirPath()+"/"+name;}
namespace {
const QColor mint("#8cf1d6");
QFont fontAt(int pixels,int weight=400){
    QFont f=QApplication::font();f.setPixelSize(pixels);f.setWeight(QFont::Weight(weight));return f;
}
void cover(QPainter& p,const QRectF& dst,const QImage& im){
    if(im.isNull())return;
    const qreal ratio=std::min(im.width()/dst.width(),im.height()/dst.height());
    QSizeF size=dst.size()*ratio;
    p.drawImage(dst,im,QRectF((im.width()-size.width())*.5,(im.height()-size.height())*.5,size.width(),size.height()));
}
}
Home::Home(){
    setObjectName("home");
    auto page=new QVBoxLayout(this);page->setContentsMargins(48,38,48,48);
    auto head=new QHBoxLayout;
    auto logo=new QLabel;
    QPixmap mark(100,100);mark.fill(Qt::transparent);
    QPainter icon(&mark);icon.setRenderHint(QPainter::SmoothPixmapTransform);icon.setRenderHint(QPainter::Antialiasing);
    QPainterPath mask;mask.addRoundedRect(0,0,100,100,23,23);icon.setClipPath(mask);
    icon.drawPixmap(mark.rect(),QPixmap(resource("RawLens.png")));icon.end();logo->setPixmap(mark);
    logo->setScaledContents(true);logo->setFixedSize(40,40);head->addWidget(logo);head->addSpacing(6);
    auto brand=new QLabel("RawLens");brand->setFont(fontAt(25,600));head->addWidget(brand);head->addStretch();
    switchBackground=new QPushButton("切换背景");head->addWidget(switchBackground);
    page->addLayout(head);page->addStretch(4);
    auto title=new QLabel("从原片开始。");title->setFont(fontAt(50,600));page->addWidget(title);
    auto desc=new QLabel("将照片或文件夹拖到这里，开始选片");
    desc->setFont(fontAt(17));desc->setStyleSheet("color:#e8eef5");page->addWidget(desc);
    page->addSpacing(23);
    auto row=new QHBoxLayout;row->setSpacing(12);
    open=new QPushButton("打开照片文件夹   →");file=new QPushButton("选择照片");
    open->setObjectName("primary");
    for(auto b:{open,file}){b->setFixedHeight(48);b->setFont(fontAt(16,600));row->addWidget(b);}
    row->addStretch();page->addLayout(row);page->addStretch(2);
    disks=new QVBoxLayout;page->addLayout(disks);
    auto caption=new QLabel("WINDOWS     /     "+QCoreApplication::applicationVersion()+"     •     BANYAN   +   ALDER");
    caption->setStyleSheet("color:#c4cdd5;font-size:11px;letter-spacing:1px");page->addSpacing(12);page->addWidget(caption);
    connect(switchBackground,&QPushButton::clicked,this,[this]{
        QSettings s;s.setValue("evening",!s.value("evening").toBool());refresh();
    });
    refresh();
}
void Home::refresh(){
    mountain=QImage(resource(QSettings().value("evening").toBool()?"Afterglow.png":"Sunrise.png"));
    update();
}
void Home::paintEvent(QPaintEvent*){
    QPainter p(this);p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.fillRect(rect(),QColor("#111823"));cover(p,rect(),mountain);
    QLinearGradient sky(0,0,width()*.79,height()*.2);
    sky.setColorAt(0,QColor(4,10,21,156));sky.setColorAt(1,QColor(4,10,21,5));p.fillRect(rect(),sky);
    QLinearGradient foot(0,height()*.5,0,height());
    foot.setColorAt(0,QColor(6,10,20,0));foot.setColorAt(1,QColor(6,10,20,195));p.fillRect(rect(),foot);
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
class Thumbnail final:public QStyledItemDelegate {
    Album& album; Jobs& jobs; Strip* list;
public:
    Thumbnail(Album& a,Jobs& j,Strip* w):QStyledItemDelegate(w),album(a),jobs(j),list(w){}
    QSize sizeHint(const QStyleOptionViewItem&,const QModelIndex&)const override{return list->gridSize();}
    void paint(QPainter* p,const QStyleOptionViewItem& opt,const QModelIndex& idx)const override{
        const auto& item=album.at(idx.row());
        const bool film=list->film;
        const bool current=opt.state & QStyle::State_Selected;
        const QRect tile=opt.rect.adjusted(5,5,-5,film?-5:-53);
        auto photo=jobs.thumb(item);
        p->save();p->setRenderHint(QPainter::Antialiasing);p->setRenderHint(QPainter::SmoothPixmapTransform);
        QPainterPath clip;clip.addRoundedRect(tile,8,8);p->save();p->setClipPath(clip);p->fillRect(tile,QColor("#21252a"));
        if(!photo.isNull()) cover(*p,tile,photo);
        else {p->setPen(QColor("#98a2af"));p->drawText(tile,Qt::AlignCenter,QFileInfo(item.path).suffix().toUpper());}
        if(!film){
            QString badge=item.jpeg.isEmpty()?QFileInfo(item.path).suffix().toUpper():"JPG+RAW";
            if(item.locked)badge.prepend("已锁  ");
            p->setFont(fontAt(11,600));int w=p->fontMetrics().horizontalAdvance(badge)+14;
            QRect r(tile.right()-w-7,tile.y()+8,w,21);
            p->setPen(Qt::NoPen);p->setBrush(QColor(8,11,17,182));p->drawRoundedRect(r,6,6);
            p->setPen(Qt::white);p->drawText(r,Qt::AlignCenter,badge);
        }
        if(!film || item.kept){
            int d=film?14:22;
            QRect r(tile.x()+7,tile.y()+7,d,d);
            p->setBrush(item.kept?mint:QColor(0,0,0,91));p->setPen(QPen(item.kept?mint:QColor(255,255,255,199),1.4));
            p->drawEllipse(r);
            if(item.kept){p->setPen(QPen(QColor("#123331"),1.9));auto c=r.center();
                p->drawPolyline(QPolygon({c+QPoint(-4,0),c+QPoint(-1,3),c+QPoint(5,-3)}));}
        }
        if(film && item.rating){
            QRect r(tile.left(),tile.bottom()-18,tile.width(),19);
            p->fillRect(r,QColor(0,0,0,146));p->setPen(QColor("#ffce6a"));p->setFont(fontAt(11));
            p->drawText(r,Qt::AlignCenter,QString(item.rating,QChar(0x2605)));
        }
        p->restore();
        if(current || (opt.state & QStyle::State_MouseOver)){
            p->setBrush(Qt::NoBrush);p->setPen(QPen(current?mint:QColor("#7c8998"),current?2:1));p->drawPath(clip);
        }
        if(!film){
            p->setFont(fontAt(13,500));p->setPen(current?mint:QColor("#e4e8ee"));
            p->drawText(QRect(tile.x(),tile.bottom()+3,tile.width(),21),Qt::AlignVCenter,p->fontMetrics().elidedText(item.name,Qt::ElideMiddle,tile.width()));
            p->setFont(fontAt(16));
            for(int k=0;k<5;++k){p->setPen(k<item.rating?QColor("#ffca65"):QColor("#5b616b"));
                p->drawText(QRect(tile.x()+k*22,tile.bottom()+23,22,22),Qt::AlignCenter,QString(QChar(0x2605)));}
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
    if(film){setFixedHeight(98);setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);}
    else setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    columns(230);
}
void Strip::columns(int target){
    cell=target;
    const int w=std::max(1,width()-style()->pixelMetric(QStyle::PM_ScrollBarExtent)-4);
    const int c=w/std::max(1,w/cell);
    setGridSize(film?QSize(117,83):QSize(c,c*2/3+54));
}
void Strip::resizeEvent(QResizeEvent* e){QListView::resizeEvent(e);columns(cell);}
void Strip::mouseReleaseEvent(QMouseEvent* e){
    const auto index=indexAt(e->pos());QListView::mouseReleaseEvent(e);
    if(!index.isValid() || e->button()!=Qt::LeftButton)return;
    int r=index.row();auto rect=visualRect(index);
    QPoint pt=e->pos()-rect.topLeft();
    if(film){activate(r);return;}
    if(QRect(6,6,35,35).contains(pt))keep(r);
    else if(pt.y()>=rect.height()-30 && pt.x()>=5 && pt.x()<115) rate(r,(pt.x()-5)/22+1);
    else if(e->modifiers().testFlag(Qt::ControlModifier)||pt.y()>=rect.height()-53)pick(r);
    else activate(r);
}
void Strip::wheelEvent(QWheelEvent* e){
    if(!film || std::abs(e->angleDelta().x())>std::abs(e->angleDelta().y())){QListView::wheelEvent(e);return;}
    delta+=e->angleDelta().y();
    if(std::abs(delta)>=120){step(-delta/120);delta%=120;}
    e->accept();
}
Canvas::Canvas(){setMinimumSize(265,215);setMouseTracking(true);}
qreal Canvas::fit()const{return image.isNull()?1:std::min(double(width())/image.width(),double(height())/image.height());}
void Canvas::constrain(){
    scale=std::clamp(scale,fit(),std::max(8.,fit()));
    auto clamp=[](double c,double half){return half>=.5?.5:std::clamp(c,half,1-half);};
    if(!image.isNull()){
        center={clamp(center.x(),width()/(2.*scale*image.width())),clamp(center.y(),height()/(2.*scale*image.height()))};
        if(zoomText) zoomText(QString::number(qRound(scale*devicePixelRatioF()*100))+"%");
    }
    setCursor(scale>fit()?Qt::OpenHandCursor:Qt::CrossCursor);update();
}
void Canvas::display(QImage im,af::Regions af,bool start){
    double rel=scale/fit();image=std::move(im);points=std::move(af);
    if(start)reset();else{scale=fit()*rel;constrain();}
}
void Canvas::reset(){center={.5,.5};scale=fit();constrain();}
void Canvas::change(qreal next,QPointF at){
    if(image.isNull())return;
    next=std::clamp(next,fit(),std::max(8.,fit()));
    auto d=(at-QPointF(rect().center()))*(1./scale-1./next);
    center+=QPointF(d.x()/image.width(),d.y()/image.height());scale=next;constrain();
}
void Canvas::zoom(double factor){change(factor,rect().center());}
void Canvas::actual(bool focus){
    scale=1./devicePixelRatioF();
    if(focus&&!points.empty())center={points.front().x,points.front().y};
    constrain();
}
void Canvas::resizeEvent(QResizeEvent* e){
    if(!image.isNull() && e->oldSize().isValid()){
        double old=std::min(double(e->oldSize().width())/image.width(),double(e->oldSize().height())/image.height());
        if(scale<=old+.00001)scale=fit();
    }
    constrain();
}
void Canvas::paintEvent(QPaintEvent*){
    QPainter p(this);p.fillRect(rect(),QColor("#080a0d"));
    if(!image.isNull()){
        QSizeF sz=QSizeF(image.size())*scale;
        QRectF r((width()*.5-center.x()*sz.width()),(height()*.5-center.y()*sz.height()),sz.width(),sz.height());
        p.setRenderHint(QPainter::SmoothPixmapTransform,scale*devicePixelRatioF()<1);
        p.drawImage(r,image);
        if(showPoints)for(const auto& a:points){
            double w=std::max(20.,a.w*r.width()),h=std::max(20.,a.h*r.height());
            QRectF box(r.x()+a.x*r.width()-w*.5,r.y()+a.y*r.height()-h*.5,w,h);
            p.setPen(QPen(Qt::black,3));p.drawRect(box);p.setPen(QPen(QColor("#ff424d"),1.75));p.drawRect(box);
        }
    }
    if(!message.isEmpty()){
        p.setFont(fontAt(13,500));QString t=p.fontMetrics().elidedText(message,Qt::ElideMiddle,width()-45);
        QRect r(11,height()-41,p.fontMetrics().horizontalAdvance(t)+24,30);
        p.setRenderHint(QPainter::Antialiasing);p.setPen(Qt::NoPen);p.setBrush(QColor(4,7,14,195));p.drawRoundedRect(r,7,7);
        p.setPen(Qt::white);p.drawText(r,Qt::AlignCenter,t);
    }
}
void Canvas::wheelEvent(QWheelEvent* e){
    change(scale*std::pow(1.18,e->angleDelta().y()/120.),e->position());e->accept();
}
void Canvas::mouseDoubleClickEvent(QMouseEvent*){if(scale>fit()+.001)reset();else actual();}
void Canvas::mousePressEvent(QMouseEvent* e){press=e->position();dragging=true;setCursor(Qt::ClosedHandCursor);}
void Canvas::mouseReleaseEvent(QMouseEvent*){dragging=false;constrain();}
void Canvas::mouseMoveEvent(QMouseEvent* e){
    if(!dragging||image.isNull())return;
    auto d=press-e->position();press=e->position();
    center+=QPointF(d.x()/(scale*image.width()),d.y()/(scale*image.height()));constrain();
}
void Histogram::paintEvent(QPaintEvent*){
    QPainter p(this);p.fillRect(rect(),QColor("#101216"));
    if(!data)return;
    p.setCompositionMode(QPainter::CompositionMode_Plus);
    const QColor colors[]={{221,50,39,180},{34,197,85,185},{30,102,220,199},{99,100,109,130}};
    quint32 peak=1;for(const auto& channel:data->hist) for(int i=2;i<254;++i)peak=std::max(peak,channel[i]);
    for(int c=0;c<4;++c){
        QPolygonF poly;poly<<QPointF(0,height());
        for(int i=0;i<256;++i)poly<<QPointF(width()*i/255.,height()*(1-.94*sqrt(double(data->hist[c][i])/peak)));
        poly<<QPointF(width(),height());p.setPen(Qt::NoPen);p.setBrush(colors[c]);p.drawPolygon(poly);
    }
}
}
