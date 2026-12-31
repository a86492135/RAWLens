// SPDX-License-Identifier: GPL-3.0-only
#include "Window.h"
#include "AppVersion.h"
#include "EngineVersions.h"
#include <QtNetwork>
#include "Chrome.h"
#ifdef Q_OS_WIN
#include <windows.h>
#endif
namespace lens {
using namespace chrome;
namespace {
QPushButton* button(QBoxLayout* row,const QString& label,std::function<void()> action,const char* style=""){
    auto b=new QPushButton(label);b->setObjectName(style);b->setCursor(Qt::PointingHandCursor);
    QObject::connect(b,&QPushButton::clicked,b,[action]{action();});row->addWidget(b);return b;
}
QHBoxLayout* line(QVBoxLayout* v){
    auto row=new QHBoxLayout;row->setSpacing(8);v->addLayout(row);return row;
}
QVBoxLayout* layoutFor(QWidget* w,int margin=15){
    auto v=new QVBoxLayout(w);v->setSpacing(10);v->setContentsMargins(margin,margin,margin,margin);return v;
}
QHBoxLayout* horizontal(QWidget* w,int spacing,int inset=0){
    auto row=new QHBoxLayout(w);row->setSpacing(spacing);row->setContentsMargins(inset,0,inset,0);return row;
}
QPushButton* toolButton(QBoxLayout* row,Symbol symbol,const QString& hint,std::function<void()> action){
    auto b=button(row,"",std::move(action),"tool");b->setFixedSize(27,28);b->setToolTip(hint);
    b->setAccessibleName(hint);b->setIcon(icon(symbol));b->setIconSize({18,18});return b;
}
QString shortName(QString s,int n){return s.size()<=n?s:s.left(n/2)+"…"+s.right(n/2);}
bool confirm(QWidget* owner,QString heading,QString reason,QString accept){
    QMessageBox q(QMessageBox::Warning,heading,reason,QMessageBox::Cancel,owner);q.setTextFormat(Qt::PlainText);
    auto yes=q.addButton(accept,QMessageBox::DestructiveRole);q.setDefaultButton(QMessageBox::Cancel);q.setEscapeButton(QMessageBox::Cancel);
    q.exec();return q.clickedButton()==yes;
}
const QString releases="https://github.com/a86492135/RAWLens/releases";
QVersionNumber stableVersion(QString tag){
    if(tag.startsWith('v'))tag.remove(0,1);
    qsizetype end=0;
    auto version=QVersionNumber::fromString(tag,&end);
    if(end!=tag.size() || version.segmentCount()!=3 || version.toString()!=tag)return {};
    return version;
}
bool offersUpdate(const QVersionNumber& release,const QVersionNumber& current,bool preview){
    return release>current || (preview && release==current);
}
struct WindowsRelease {
    QVersionNumber version;
    QString tag;
};
// A stable Mac release can include Windows previews. Require the exact stable ZIP.
WindowsRelease windowsRelease(const QJsonArray& entries,const QString& backend){
    WindowsRelease best;
    for(const auto& entry:entries){
        const auto release=entry.toObject();
        if(release.value("draft").toBool(true) || release.value("prerelease").toBool(true))continue;
        const auto tag=release.value("tag_name").toString();
        const auto version=stableVersion(tag);
        if(version.isNull() || (!best.version.isNull() && version<=best.version))continue;
        const auto filename="RawLens-"+version.toString()+"-Windows-x64-"+backend+".zip";
        const auto assets=release.value("assets").toArray();
        for(const auto& item:assets){
            const auto asset=item.toObject();
            if(asset.value("name").toString()==filename && asset.value("state").toString()=="uploaded"
               && asset.value("size").toInteger()>0){
                best={version,tag};
                break;
            }
        }
    }
    return best;
}
}
Window::Window(){
    setWindowTitle("RawLens");setWindowIcon(QIcon(resource("RawLens.png")));
    setAcceptDrops(true);setMinimumSize(900,600);resize(1300,838);
    files.setMaxThreadCount(1);volumes.setMaxThreadCount(1);QSettings prefs;
    options.sharpenAmount=qBound(0,prefs.value("sharp",65).toInt(),120);
    if(options.sharpenAmount)lastSharp=options.sharpenAmount;
    options.exposureEV=qBound(-1.,prefs.value("ev",0.).toDouble(),1.);
    options.luma=prefs.value("luma",true).toBool();options.chroma=prefs.value("chroma",true).toBool();
    options.cuda=prefs.value("gpu",true).toBool();
    auto center=new QWidget;setCentralWidget(center);auto content=layoutFor(center,0);content->setSpacing(0);
    content->addWidget(top);content->addWidget(stack,1);
    for(auto w:{static_cast<QWidget*>(home),gallery,viewer})stack->addWidget(w);
    connect(home->open,&QAction::triggered,this,[this]{choose();});
    connect(home->file,&QAction::triggered,this,[this]{choose(true);});
    bar->setFixedSize(190,14);statusBar()->setSizeGripEnabled(false);
    statusBar()->addPermanentWidget(bar);statusBar()->addPermanentWidget(stop);
    bar->hide();stop->hide();statusBar()->hide();
    connect(stop,&QPushButton::clicked,this,[this]{cancel.store(1);stop->setEnabled(false);note("正在停止…");});
    connect(statusBar(),&QStatusBar::messageChanged,this,[this](QString text){if(!busy&&text.isEmpty())statusBar()->hide();});
    connect(home->rescan,&QPushButton::clicked,this,[this]{disks();});
    home->chooseDrive=[this](QString path){choose(false,path);};
    home->openRecent=[this](QString path){open(path);};
    menu();buildTop();buildGrid();buildViewer();
    center->setStyleSheet("QPushButton:focus {border:1px solid #65bcff;}");
    // Keep arrow keys on the photo list after a mouse click, while allowing Tab navigation.
    for(auto page:{top,gallery,viewer})
        for(auto b:page->findChildren<QPushButton*>())b->setFocusPolicy(Qt::TabFocus);
    jobs.changed=[this](QString path,int edge){
        if(edge==432){(single()?film:grid)->viewport()->update();return;}
        if(single() && valid() && !frame && current().path==path){
            QImage im=jobs.thumb(current(),1728);if(!im.isNull())canvas->display(im);
        }
    };
    jobs.ready=[this](Display f,bool cached){if(single()&&valid())display(std::move(f),cached);};
    for(auto s:{grid,film}){
        s->pick=[this](int r){pick(r);};
        s->activate=[this](int r){view(r);};
        s->step=[this](int d){step(d);};
        s->keep=[this](int r){mark(r,-2);};
        s->rate=[this](int r,int v){mark(r,v);};
        s->installEventFilter(this);
    }
    connect(grid->selectionModel(),&QItemSelectionModel::currentChanged,this,[this](const QModelIndex& i){
        if(!single() && i.isValid() && i.row()!=cursor){cursor=i.row();refresh();}
    });
    // PageUp, PageDown and keyboard search may move the current item directly in QListView.
    // pick() assigns cursor before setCurrentIndex(), so this cannot recurse through view().
    connect(film->selectionModel(),&QItemSelectionModel::currentChanged,this,[this](const QModelIndex& i){
        if(single()&&valid()&&i.isValid()&&i.row()!=cursor)view(i.row());
    });
    film->viewport()->installEventFilter(this);
    grid->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(grid,&QWidget::customContextMenuRequested,this,[this](QPoint p){
        auto i=grid->indexAt(p);if(!i.isValid())return;
        pick(i.row());QMenu m(this);
        m.addAction(current().kept?"取消保留":"保留图片",this,[this]{mark(cursor,-2);});
        m.addAction("恢复文件评分",this,[this]{mark(cursor,-1);});
        m.addAction("在资源管理器中显示",this,[this]{reveal();});
        m.addSeparator();m.addAction("删除图片…",this,[this]{trash(false);})->setEnabled(canTrash(current())&&complete);
        m.exec(grid->viewport()->mapToGlobal(p));
    });
    shortcut(prefs.value("keepKey","Q").toString());
    refresh();
}
Window::~Window(){cancel.store(1);files.waitForDone();jobs.leave();volumes.waitForDone();}
void Window::disks(){
    // Drive discovery can block on disconnected network mounts.
    if(QCoreApplication::arguments().value(1)=="--self-test"){
        home->setDrives({});return;
    }
    home->rescan->setEnabled(false);
    volumes.start([this]{
        QList<QStorageInfo> drives;
        QSet<QString> removable;
        for(const auto& d:QStorageInfo::mountedVolumes()){
            if(!d.isValid()||!d.isReady()||d.bytesTotal()<=0)continue;
            drives.append(d);
#ifdef Q_OS_WIN
            if(GetDriveTypeW(QDir::toNativeSeparators(d.rootPath()).toStdWString().c_str())==DRIVE_REMOVABLE)
                removable.insert(d.rootPath());
#endif
        }
        QMetaObject::invokeMethod(this,[this,drives,removable]{
            home->setDrives(drives,removable);home->rescan->setEnabled(true);
        },Qt::QueuedConnection);
    });
}
void Window::note(QString text){
    statusBar()->show();statusBar()->showMessage(text,3600);
}
void Window::showHome(){
    if(busy)return;
    jobs.clear();album.reset({});album.photos.clear();cursor=-1;folder.clear();frame.reset();hist->data.reset();canvas->display({});
    switchPage(home);statusBar()->clearMessage();statusBar()->hide();setWindowTitle("RawLens");
}
void Window::switchPage(QWidget* page){
    QWidget* old=stack->currentWidget();
    if(old==page)return;
    // Cross-fade on navigation only. Never snapshot the canvas while stepping through photos.
    bool motion=isVisible()&&QGuiApplication::platformName()!="offscreen";
#ifdef Q_OS_WIN
    BOOL enabled=FALSE;
    motion=motion&&SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&enabled,0)&&enabled;
#endif
    auto surface=centralWidget();
    if(motion&&surface->width()*surface->height()*surface->devicePixelRatioF()*surface->devicePixelRatioF()<10000000){
        auto image=surface->grab();
        auto overlay=new QLabel(surface);overlay->setAttribute(Qt::WA_TransparentForMouseEvents);
        overlay->setPixmap(image);overlay->setGeometry(surface->rect());overlay->show();
        auto fade=new QGraphicsOpacityEffect(overlay);overlay->setGraphicsEffect(fade);
        auto anim=new QPropertyAnimation(fade,"opacity",overlay);
        anim->setDuration(195);anim->setStartValue(1.);anim->setEndValue(0.);anim->setEasingCurve(QEasingCurve::OutCubic);
        connect(anim,&QPropertyAnimation::finished,overlay,&QWidget::deleteLater);anim->start();
    }
    top->setVisible(page!=home);
    for(auto w:{gridTools,gridHeading})w->setVisible(page==gallery);
    for(auto w:{singleTools,singleHeading})w->setVisible(page==viewer);
    stack->setCurrentWidget(page);
}
void Window::buildTop(){
    auto row=horizontal(top,8,15);top->setFixedHeight(51);
    toolButton(row,Symbol::House,"返回首页",[this]{showHome();});
    auto folderButton=toolButton(row,Symbol::Folder,"打开照片或文件夹",[this]{});
    auto chooseMenu=new QMenu(folderButton);
    chooseMenu->addAction("打开照片…",this,[this]{choose(true);});
    chooseMenu->addAction("打开文件夹…",this,[this]{choose();});
    folderButton->setMenu(chooseMenu);
    format->addItems({"全部格式","仅 RAW","仅 JPG","其他图片"});
    filter->addItems({"全部照片","已保留","未保留","已评分","四星及以上","已加锁","未评分","一星","二星","三星","四星","五星"});
    format->setAccessibleName("文件格式");filter->setAccessibleName("筛选照片");
    for(auto c:{format,filter}){
        c->setFixedSize(c==format?100:106,25);row->addWidget(c);
        connect(c,&QComboBox::currentIndexChanged,this,[this]{if(!busy)refilter();});
    }
    row->addSpacing(14);
    auto g=horizontal(gridHeading,10);
    folderName=label("",14,true);folderName->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Preferred);
    folderName->setMinimumWidth(0);folderCount=label("",13,false,"#b0b3ba");
    g->addWidget(folderName);g->addWidget(folderCount);g->addStretch();
    gridHeading->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    row->addWidget(gridHeading,1);
    auto one=layoutFor(singleHeading,0);one->setSpacing(1);
    file=label("",14,true);counter=label("",11,false,"#b0b3ba");
    for(auto w:{file,counter}){w->setAlignment(Qt::AlignCenter);w->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);one->addWidget(w);}
    singleHeading->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    row->addWidget(singleHeading,1);
    auto tools=horizontal(gridTools,10);
    showSingle=button(tools,"单张",[this]{view(cursor);},"single");
    showSingle->setFixedSize(67,27);showSingle->setIcon(icon(Symbol::Single));showSingle->setIconSize({14,14});
    showSingle->setToolTip("返回单张  Ctrl+2 / Esc");
    save=button(tools,"一键拷卡 · 0",[this]{copy();},"drive");
    save->setIcon(icon(Symbol::Drive,QColor("#132725")));save->setFixedHeight(28);
    save->setToolTip("拷贝整个文件夹中已保留的原片  Ctrl+E");
    auto sizes=new QWidget;sizes->setStyleSheet("QWidget#sizes { background:#25282d;border-radius:6px; }");sizes->setObjectName("sizes");
    auto segments=horizontal(sizes,0,2);
    auto group=new QButtonGroup(sizes);
    const int saved=QSettings().value("tileSize",168).toInt();
    for(int n:{112,168,234}){
        auto b=button(segments,n==112?"小":n==168?"中":"大",[this,n]{grid->columns(n);QSettings().setValue("tileSize",n);},"size");
        b->setFixedSize(44,23);b->setCheckable(true);group->addButton(b,n);
        b->setToolTip("缩略图大小 · "+b->text());
    }
    int target=group->button(saved)?saved:168;
    group->button(target)->setChecked(true);grid->columns(target);
    sizes->setFixedSize(136,27);tools->addWidget(sizes);
    more=toolButton(tools,Symbol::More,"更多操作",[this]{});more->setMenu(appMenu);
    row->addWidget(gridTools);
    auto controls=horizontal(singleTools,8);
    auto back=button(controls,"网格",[this]{showGrid();},"grid");back->setToolTip("网格预览当前列表  Ctrl+2 / Esc");
    back->setFixedSize(67,27);back->setIcon(icon(Symbol::Grid));back->setIconSize({14,14});
    afButton=toolButton(controls,Symbol::Focus,"显示或隐藏相机对焦点  Ctrl+J",[this]{focus->trigger();});
    afButton->setCheckable(true);
    toolButton(controls,Symbol::Minus,"缩小  −",[this]{canvas->zoom(.8);});
    zoom=button(controls,"适应",[this]{canvas->toggleZoom();},"zoom");zoom->setFixedSize(62,24);
    zoom->setToolTip("实际像素 Z / 适应窗口 F");canvas->zoomText=[this](QString s){zoom->setText(s);};
    toolButton(controls,Symbol::Plus,"放大  +",[this]{canvas->zoom(1.25);});
    toolButton(controls,Symbol::Fit,"适应窗口  F",[this]{canvas->reset();});
    controls->addWidget(divider(true));
    auto opts=toolButton(controls,Symbol::Sliders,"显影与浏览设置",[this]{});
    auto viewerMenu=new QMenu(opts);viewerMenu->addActions(settings->actions());viewerMenu->addSeparator();
    viewerMenu->addMenu(appMenu);opts->setMenu(viewerMenu);
    infoButton=toolButton(controls,Symbol::Sidebar,"照片信息  I",[this]{info->trigger();});
    row->addWidget(singleTools);
    for(auto c:{format,filter})connect(c,&QComboBox::activated,this,[this]{(single()?film:grid)->setFocus();});
    top->hide();
}
void Window::buildGrid(){
    auto v=layoutFor(gallery,0);v->setSpacing(0);v->addWidget(grid,1);
    emptyGrid->setAlignment(Qt::AlignCenter);emptyGrid->setAttribute(Qt::WA_TransparentForMouseEvents);
    emptyGrid->setStyleSheet("color:#a2a7b0;background:transparent;");grid->viewport()->installEventFilter(this);
    auto shelf=new QWidget;shelf->setFixedHeight(60);
    shelf->setObjectName("gridFooter");shelf->setStyleSheet("QWidget#gridFooter{background:#21242b;border-top:1px solid #373941;}");
    auto foot=horizontal(shelf,12,18);v->addWidget(shelf);
    auto marker=new QLabel;marker->setPixmap(icon(Symbol::Selection,QColor("#b2b7c1")).pixmap(19));foot->addWidget(marker);
    auto selection=new QVBoxLayout;selection->setSpacing(2);selection->setAlignment(Qt::AlignVCenter);foot->addLayout(selection,1);
    gridFile=label("",13,true);summary=label("",11,false,"#b3b6be");
    for(auto w:{gridFile,summary}){w->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);selection->addWidget(w);}
    remove=button(foot,"删除图片…",[this]{trash(false);},"danger");remove->setIcon(icon(Symbol::Trash));remove->setIconSize({14,14});
    foot->addWidget(divider(true,21));
    clean=button(foot,"清理未保留的 RAW…",[this]{trash(true);},"danger");
    for(auto w:{remove,clean}){
        w->setFixedHeight(28);
        w->setToolTip("只允许将未保留、未加锁且没有星级保护的照片移至回收站");
    }
}
void Window::buildViewer(){
    auto root=horizontal(viewer,0);
    auto left=new QWidget;auto v=layoutFor(left,0);v->setSpacing(0);root->addWidget(left,1);
    v->addWidget(canvas,1);
    auto arrow=[this](int by,Symbol symbol,QString hint){
        auto b=new QPushButton(canvas);b->setObjectName("arrow");b->setFixedSize(34,34);
        b->setIcon(icon(symbol));b->setIconSize({18,18});b->setToolTip(hint);b->setAccessibleName(hint);
        b->setCursor(Qt::PointingHandCursor);connect(b,&QPushButton::clicked,this,[this,by]{step(by);});
        return b;
    };
    previousButton=arrow(-1,Symbol::Previous,"上一张");nextButton=arrow(1,Symbol::Next,"下一张");
    canvas->installEventFilter(this);
    focusChip->setObjectName("focusChip");focusChip->setStyleSheet("QWidget#focusChip{background:rgba(0,0,0,180);border-radius:16px;}");
    focusChip->move(14,14);focusChip->setFixedHeight(33);
    auto af=horizontal(focusChip,7,11);
    auto marker=new QLabel;marker->setPixmap(icon(Symbol::Focus,QColor("#d7d9dc")).pixmap(15));af->addWidget(marker);
    focusStatus=label("",12);af->addWidget(focusStatus);
    focusZoom=button(af,"放大",[this]{canvas->actual(true);},"tool");focusZoom->setFixedWidth(42);
    toolButton(af,Symbol::Close,"隐藏对焦点",[this]{focus->setChecked(false);})->setFixedSize(17,20);
    v->addWidget(compact);
    auto gutter=new QWidget;auto inset=layoutFor(gutter,0);inset->setContentsMargins(16,8,16,8);
    filmBar=new Surface(Surface::Film);filmBar->setFixedHeight(92);inset->addWidget(filmBar);v->addWidget(gutter);
    auto strip=horizontal(filmBar,10);strip->setContentsMargins(14,0,10,0);
    auto stats=new QVBoxLayout;stats->setSpacing(3);stats->setAlignment(Qt::AlignVCenter);
    filmFilter=label("",11,false,"#bac6d4");filmCount=label("",14,true);filmKept=label("",11,false,"#bac6d4");
    for(auto w:{filmFilter,filmCount,filmKept})stats->addWidget(w);
    strip->addLayout(stats);strip->addWidget(divider(true,54));strip->addWidget(film,1);
    film->setToolTip("上下滚动切换照片，左右滚动浏览缩略图");
    panel=new Surface(Surface::Side);panel->setFixedWidth(342);root->addWidget(panel);
    buildInspector();buildActions();
    setInfo(info->isChecked());canvas->showPoints=focus->isChecked();
}
void Window::buildInspector(){
    auto side=layoutFor(panel,0);side->setSpacing(0);
    scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setStyleSheet("QScrollArea { background:transparent; border:none; }");
    scroll->viewport()->setAutoFillBackground(false);
    auto area=new QWidget;scroll->setWidget(area);area->setAutoFillBackground(false);
    side->addWidget(scroll,1);side->addWidget(divider());side->addWidget(footer);
    auto rail=layoutFor(area,18);rail->setSpacing(12);
    detail=label("",15,true);detail->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    detail->setTextInteractionFlags(Qt::TextSelectableByMouse);rail->addWidget(detail);
    auto badges=line(rail);badges->setSpacing(4);
    auto badge=[&](QString ink,QString fill){
        auto l=label("",10,true);
        l->setStyleSheet(l->styleSheet()+QString("background:%1;color:%2;border-radius:9px;padding:2px 6px;").arg(fill,ink));
        l->setFixedHeight(19);badges->addWidget(l);return l;
    };
    typeBadge=badge("#5fdaff","rgba(35,188,235,38)");encodingBadge=badge("#ffda47","rgba(245,189,15,35)");
    engineBadge=badge("#62e9d1","rgba(25,212,172,34)");
    bitsBadge=badge("#f6f9ff","rgba(255,255,255,28)");sizeBadge=badge("#f6f9ff","rgba(255,255,255,28)");
    badges->addStretch();
    rail->addWidget(hist);hist->setVisible(showHistogram->isChecked());
    auto section=[&](QString text){
        auto h=label(text,13,true,"#d9ddea");h->setContentsMargins(3,9,0,0);rail->addWidget(h);
    };
    section("曝光");
    auto box=new Surface(Surface::Card);auto values=layoutFor(box,0);values->setSpacing(0);
    values->setContentsMargins(0,3,0,3);rail->addWidget(box);
    auto reading=[](QHBoxLayout* row,QString name,Symbol symbol){
        auto cell=new QWidget;cell->setFixedHeight(62);row->addWidget(cell,1);
        auto fields=horizontal(cell,10,13);
        auto glyph=new QLabel;glyph->setPixmap(icon(symbol,QColor("#bfd6ff")).pixmap(19));fields->addWidget(glyph);
        auto texts=new QVBoxLayout;texts->setSpacing(4);texts->setAlignment(Qt::AlignVCenter);fields->addLayout(texts,1);
        texts->addWidget(label(name,11,false,"#b5becd"));
        auto l=label("—",15,true);l->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);texts->addWidget(l);return l;
    };
    auto row1=line(values);row1->setSpacing(0);
    focal=reading(row1,"焦距",Symbol::Scope);row1->addWidget(divider(true,32));aperture=reading(row1,"光圈",Symbol::Aperture);
    auto stroke=line(values);stroke->setContentsMargins(11,0,11,0);stroke->addWidget(divider());
    auto row2=line(values);row2->setSpacing(0);
    shutter=reading(row2,"快门",Symbol::Shutter);row2->addWidget(divider(true,32));iso=reading(row2,"ISO",Symbol::Iso);
    section("拍摄参数");
    auto meta=new Surface(Surface::Card);auto rows=layoutFor(meta,0);
    rows->setContentsMargins(16,0,16,0);rows->setSpacing(0);rail->addWidget(meta);
    for(const QString key:{"相机","镜头","拍摄时间","输出尺寸","压缩","位深"}){
        auto w=new QWidget;w->setObjectName("meta");auto fields=horizontal(w,8);rows->addWidget(w);
        w->setMinimumHeight(41);fields->setContentsMargins(0,8,0,8);fields->addWidget(label(key,13,false,"#b7bfcd"));
        auto value=label("");value->setTextInteractionFlags(Qt::TextSelectableByMouse);
        value->setAlignment(Qt::AlignRight|Qt::AlignVCenter);value->setWordWrap(true);
        QSizePolicy policy(QSizePolicy::Ignored,QSizePolicy::Minimum);policy.setHeightForWidth(true);
        value->setMinimumWidth(0);value->setSizePolicy(policy);
        fields->addWidget(value,1);metadata<<value;
    }
    section("显影与预览");
    auto develop=new Surface(Surface::Card);rail->addWidget(develop);
    auto edits=layoutFor(develop,0);edits->setContentsMargins(16,0,16,0);edits->setSpacing(0);
    auto processing=line(edits);processing->setContentsMargins(0,13,0,13);
    engine=label("",12,true,"#50e4cc");engine->setWordWrap(true);
    engine->setTextInteractionFlags(Qt::TextSelectableByMouse);processing->addWidget(engine,1);
    timing=label("",12);processing->addWidget(timing);
    edits->addWidget(rawTools);
    auto raw=layoutFor(rawTools,0);raw->setSpacing(0);raw->addWidget(divider());
    auto strength=line(raw);strength->setContentsMargins(0,11,0,5);
    strength->addWidget(label("捕获锐化"));strength->addStretch();
    amount=label("",13,false,"#60efd9");strength->addWidget(amount);
    toggleSharp=button(strength,"",[this]{sharp->setValue(sharp->value()?0:lastSharp);},"toggle");
    toggleSharp->setCheckable(true);toggleSharp->setFixedSize(32,18);toggleSharp->setAccessibleName("启用捕获锐化");
    toggleSharp->setToolTip("开关捕获锐化  S");
    auto thumb=new QWidget(toggleSharp);thumb->setFixedSize(14,14);thumb->setStyleSheet("background:white;border-radius:7px;");
    thumb->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto updateAmount=[this,thumb](int n){
        amount->setText(n?QString::number(n):"关闭");toggleSharp->setChecked(n>0);
        thumb->move(n?16:2,2);
    };
    sharp->setRange(0,120);sharp->setValue(options.sharpenAmount);sharp->setFocusPolicy(Qt::TabFocus);
    sharp->setAccessibleName("锐化强度");raw->addWidget(sharp);updateAmount(sharp->value());
    auto apply=[this]{options.sharpenAmount=sharp->value();if(sharp->value())lastSharp=sharp->value();
        QSettings().setValue("sharp",sharp->value());request(60);};
    connect(sharp,&QSlider::valueChanged,this,[this,apply,updateAmount](int n){updateAmount(n);if(!sharp->isSliderDown())apply();});
    connect(sharp,&QSlider::sliderReleased,this,apply);
    raw->addSpacing(11);raw->addWidget(divider());auto gainRow=line(raw);
    lockGain=button(gainRow,"",[this]{gain();},"gain");lockGain->setFixedHeight(41);
    lockGain->setAccessibleName("场景增益");
    auto gainFields=horizontal(lockGain,10);
    auto gainLabel=label("场景增益");gainValue=label("");gainState=label("",13,false,"#b7bfcd");
    for(auto l:{gainLabel,gainValue,gainState})l->setAttribute(Qt::WA_TransparentForMouseEvents);
    gainFields->addWidget(gainLabel);gainFields->addStretch();gainFields->addWidget(gainValue);gainFields->addWidget(gainState);
    lockGain->setToolTip("锁定或释放场景增益  L");raw->addWidget(divider());
    auto exposure=line(raw);exposure->setSpacing(5);exposure->setContentsMargins(0,10,0,10);
    exposure->addWidget(label("预览曝光",13,false,"#bdc4d1"));exposure->addStretch();
    minusEV=toolButton(exposure,Symbol::Lower,"降低预览曝光  0.10 EV",[this]{ev->stepDown();});
    ev->setRange(-1,1);ev->setSingleStep(.1);ev->setDecimals(2);ev->setSuffix(" EV");
    ev->setButtonSymbols(QAbstractSpinBox::NoButtons);ev->setKeyboardTracking(false);
    ev->setAlignment(Qt::AlignCenter);ev->setFixedSize(90,27);ev->setAccessibleName("预览曝光值");
    ev->setToolTip("输入 −1 至 +1 之间的数值，回车确认");ev->setValue(options.exposureEV);exposure->addWidget(ev);
    plusEV=toolButton(exposure,Symbol::Raise,"提高预览曝光  0.10 EV",[this]{ev->stepUp();});
    connect(ev,&QDoubleSpinBox::valueChanged,this,[this](double value){
        options.exposureEV=value;QSettings().setValue("ev",value);
        minusEV->setEnabled(value>-1);plusEV->setEnabled(value<1);request(80);
    });
    connect(ev,&QDoubleSpinBox::editingFinished,this,[this]{if(single()&&ev->hasFocus())film->setFocus();});
    rail->addWidget(timings);auto cost=layoutFor(timings,0);cost->setSpacing(12);
    cost->addWidget(label("完整解码耗时",13,true,"#d9ddea"));
    auto costPanel=new Surface(Surface::Card);cost->addWidget(costPanel);auto duration=layoutFor(costPanel,14);
    rawCost=label("");rawCost->setWordWrap(true);duration->addWidget(rawCost);
    rail->addStretch();
}
void Window::buildActions(){
    footer->setObjectName("footer");footer->setStyleSheet("QWidget#footer{background:rgba(30,32,46,182);}");
    auto v=layoutFor(footer,16);v->setSpacing(10);
    auto actions=horizontal(controls,0);
    ratingMenu=button(actions,"评分 ▾",[]{},"rateMenu");ratingMenu->setFixedSize(44,28);
    ratings=new QMenu(ratingMenu);ratingMenu->setMenu(ratings);ratingMenu->setAccessibleName("评分来源和导出");
    ratings->addAction("清除评分   0",this,[this]{mark(cursor,0);});
    restoreRating=ratings->addAction("恢复文件评分",this,[this]{mark(cursor,-1);});
    ratings->addSeparator();ratings->addAction("导出评分副本…",this,[this]{copy(true,true);});
    for(int i=1;i<=5;++i){
        auto star=toolButton(actions,Symbol::Star,QString("%1 星").arg(i),[this,i]{mark(cursor,i);});
        star->setObjectName("star");star->setFixedSize(24,28);star->setIconSize({17,17});stars.append(star);
    }
    actions->addStretch();
    sendPS=button(actions,"Ps",[this]{adobe(false);},"ps");actions->addSpacing(4);
    sendLR=button(actions,"Lr",[this]{adobe(true);},"lr");actions->addSpacing(4);
    sendPS->setToolTip("导入 Photoshop  Ctrl+Shift+P");sendLR->setToolTip("导入 Lightroom  Ctrl+Shift+L");
    for(auto b:{sendPS,sendLR}){b->setFixedSize(24,24);b->setAccessibleName(b->toolTip());}
    copyButton=toolButton(actions,Symbol::Upload,"复制已保留的原片  Ctrl+E",[this]{copy();});
    revealButton=toolButton(actions,Symbol::Folder,"在资源管理器中显示  Ctrl+R",[this]{reveal();});
    v->addWidget(controls);keepButton=button(v,"保留图片",[this]{mark(cursor,-2);},"keep");
    keepButton->setFixedHeight(40);keepButton->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
    keepKey=label("Q",11,true);keepKey->setAlignment(Qt::AlignCenter);keepKey->setFixedSize(21,20);
    keepKey->setStyleSheet(keepKey->styleSheet()+"background:rgba(255,255,255,43);border-radius:5px;");
    keepKey->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto badge=horizontal(keepButton,0,13);badge->addStretch();badge->addWidget(keepKey);
    compact->setFixedHeight(50);compact->setObjectName("compact");compact->setStyleSheet("QWidget#compact{background:#242424;}");
    controlRow=horizontal(compact,16,16);
}
void Window::setInfo(bool on){
    panel->setVisible(on);compact->setVisible(!on);
    infoButton->setIcon(icon(Symbol::Sidebar,on?QColor("#2188ff"):QColor("#e6e9f0")));
    if(on){
        footer->layout()->addWidget(controls);footer->layout()->addWidget(keepButton);
        keepButton->setMaximumWidth(QWIDGETSIZE_MAX);
    }else{
        controlRow->addWidget(controls,1);controlRow->addWidget(keepButton);keepButton->setMaximumWidth(190);
    }
    controls->show();keepButton->show();
    if(single())film->setFocus();
}
void Window::menu(){
    auto add=[this](QMenu* m,QString label,QString key,std::function<void()> fn){
        auto a=m->addAction(label);if(!key.isEmpty())a->setShortcut(QKeySequence(key));
        connect(a,&QAction::triggered,this,[fn]{fn();});return a;
    };
    auto toggle=[this](QMenu* m,QString label,QString key,QString setting,bool initial,std::function<void(bool)> fn){
        auto a=m->addAction(label);a->setCheckable(true);
        if(!key.isEmpty())a->setShortcut(QKeySequence(key));
        a->setChecked(QSettings().value(setting,initial).toBool());
        connect(a,&QAction::toggled,this,[setting,fn](bool on){QSettings().setValue(setting,on);fn(on);});
        return a;
    };
    appMenu->setTitle("更多操作");home->more->setMenu(appMenu);
    auto menuKey=new QShortcut(QKeySequence(Qt::Key_F10),this);
    connect(menuKey,&QShortcut::activated,this,[this]{
        auto anchor=stack->currentWidget()==home?home->more:single()?infoButton:more;
        appMenu->popup(anchor->mapToGlobal(QPoint(anchor->width()-appMenu->sizeHint().width(),anchor->height()+4)));
        appMenu->setActiveAction(appMenu->actions().first());
    });
    auto f=appMenu->addMenu("文件");
    add(f,"打开照片…","Ctrl+O",[this]{choose(true);});
    add(f,"打开文件夹…","Ctrl+Shift+O",[this]{choose();});
    auto recent=f->addMenu("最近打开的文件夹");
    connect(recent,&QMenu::aboutToShow,this,[this,recent]{
        recent->clear();
        const auto paths=QSettings().value("folders").toStringList();
        for(const auto& path:paths)recent->addAction(QDir::toNativeSeparators(path),this,[this,path]{open(path);});
        recent->addSeparator();
        recent->addAction("清除记录",this,[this]{QSettings().remove("folders");home->refreshRecent();})->setEnabled(!paths.isEmpty());
    });
    add(f,"重新扫描","F5",[this]{if(!folder.isEmpty())open(folder);});
    f->addSeparator();
    add(f,"拷贝已保留原片…","Ctrl+E",[this]{copy();});
    add(f,"拷贝筛选结果…","",[this]{copy(true);});
    add(f,"导出筛选结果及星级…","",[this]{copy(true,true);});
    f->addSeparator();
    add(f,"在资源管理器中显示","Ctrl+R",[this]{reveal();});
    add(f,"在 Photoshop 中打开","Ctrl+Shift+P",[this]{adobe(false);});
    add(f,"发送到 Lightroom","Ctrl+Shift+L",[this]{adobe(true);});
    add(f,"重新选择 Adobe 应用","",[this]{
        QSettings s;s.remove("lrPath");s.remove("psPath");note("下次打开时选择应用程序");});
    add(f,"磁盘与状态…","",[this]{
        QStringList online;
        for(const auto& drive:QStorageInfo::mountedVolumes()){
            if(drive.isValid()&&drive.isReady()&&drive.bytesTotal()>0)
                online<<QString("%1    %2 / %3 GB 可用    %4").arg(drive.rootPath())
                    .arg(drive.bytesAvailable()/1e9,0,'f',1).arg(drive.bytesTotal()/1e9,0,'f',1)
                    .arg(drive.isReadOnly()?"只读":"可写");
        }
        QMessageBox::information(this,"磁盘与状态",online.join("\n"));
    });
    add(f,"请求资源管理器缩略图…","",[this]{
        if(!valid()||busy||!complete)return;
        auto items=album.rows;auto list=album.photos;
        tool([this,items,list](Progress report){
            int count=0,ok=0;for(int n:items){if(cancel.load())break;
                ok+=explorerThumbnail(list.at(n).path);report(++count,int(items.size()));}
            return QString("资源管理器返回 %1 / %2 个缩略图").arg(ok).arg(count);
        },[this](QString msg){note(msg);});
    });
    add(f,"退出","Ctrl+Q",[this]{close();});
    auto v=appMenu->addMenu("查看");
    add(v,"切换首页背景","",[this]{home->switchBackground->trigger();});
    merge=toggle(v,"合并 JPG+RAW","","merge",true,[this](bool){if(!busy&&!folder.isEmpty())open(folder);});
    merge->setToolTip("合并的照片归入 RAW，拷贝时同时包含 JPG。单独看 JPG 时请取消勾选。");
    add(v,"网格 / 单张","Ctrl+2",[this]{if(single())showGrid();else view(cursor);});
    add(v,"实际像素","Ctrl+1",[this]{canvas->actual();});
    add(v,"适应窗口","Ctrl+0",[this]{canvas->reset();});
    focus=toggle(v,"显示相机对焦点","Ctrl+J","focus",true,[this](bool on){
        canvas->showPoints=on;canvas->update();refresh();});
    add(v,"放大到首个对焦点","Ctrl+Shift+J",[this]{
        if(!single()||!frame||frame->focus.empty()){note("未找到对焦点记录");return;}
        focus->setChecked(true);canvas->actual(true);});
    info=toggle(v,"显示信息栏","Ctrl+I","info",true,[this](bool on){setInfo(on);});
    add(v,"全屏","F11",[this]{if(isFullScreen())showNormal();else showFullScreen();});
    auto edit=appMenu->addMenu("照片");
    // Space activates the focused control when tabbing through the toolbar.
    add(edit,"保留 / 取消保留\tSpace","",[this]{mark(cursor,-2);});
    add(edit,"恢复文件评分","",[this]{mark(cursor,-1);});
    add(edit,"删除图片…","Delete",[this]{trash(false);});
    add(edit,"保留快捷键…","",[this]{
        QStringList keys;for(char c='A';c<='Z';++c)if(!QString("ZFILS").contains(QChar(c)))keys<<QString(QChar(c));
        bool ok=false;auto key=QInputDialog::getItem(this,"保留快捷键","选择一个字母，空格键始终可用",keys,
            std::max(0,int(keys.indexOf(QSettings().value("keepKey","Q").toString()))),false,&ok);
        if(ok)shortcut(key);});
    auto dev=appMenu->addMenu("显影");settings=dev;
    useGPU=toggle(dev,"优先使用 NVIDIA CUDA","","gpu",true,[this](bool on){options.cuda=on;request();});
#if !RAWLENS_CUDA
    {QSignalBlocker block(useGPU);useGPU->setChecked(false);}options.cuda=false;useGPU->setEnabled(false);useGPU->setText("CUDA 未编入此版本");
#endif
    useWic=toggle(dev,"优先使用 Windows RAW 解码器","","wic",false,[this](bool){request();});
    add(dev,"切换捕获锐化","",[this]{sharp->setValue(sharp->value()?0:lastSharp);});
    luma=toggle(dev,"抑制亮度噪点","","luma",true,[this](bool on){options.luma=on;request(50);});
    chroma=toggle(dev,"自动彩噪抑制","","chroma",true,[this](bool on){options.chroma=on;request(50);});
    dev->addSeparator();
    prefetch=toggle(dev,"预取相邻照片","","prefetch",true,[this](bool){request();});
    showHistogram=toggle(dev,"显示直方图","","histogram",true,[this](bool on){hist->setVisible(on);});
    auto exposure=dev->addMenu("预览曝光");
    for(double value:{-1.,-.6,-.3,0.,.3,.6,1.}){
        add(exposure,QString::number(value,'f',2)+(value==0?" EV  默认":" EV"),"",[this,value]{ev->setValue(value);});
    }
    add(dev,"恢复默认显影设置","",[this]{
        options.lockedGain=0;ev->setValue(0);sharp->setValue(65);
        luma->setChecked(true);chroma->setChecked(true);request(60);
    });
    add(dev,"锁定 / 释放场景增益","",[this]{gain();});
    auto help=appMenu->addMenu("帮助");
    add(help,"选片快捷键","F1",[this]{QMessageBox::information(this,"快速上手",
        "拖入文件夹，点缩略图进入单张，点文件名选择。左上圆圈切换保留。\n\n"
        "1–5 评星，0 清星，空格保留，Ctrl+E 拷贝已保留照片。\n"
        "方向键或胶片条滚轮翻图，主图滚轮缩放，Z 实际像素，F 适应窗口。\n"
        "I 信息栏，S 锐化，L 锁定增益，Ctrl+J 对焦点，Ctrl+2 切换网格。\n"
        "F10 打开菜单，Tab 切换控件，空格执行当前操作。\n\n"
        "拷卡保留原片。需要带上本机星级时，使用「导出筛选结果及星级」。");});
    auto check=add(help,"检查更新…","",[this]{
        auto manager=new QNetworkAccessManager(this);
        QNetworkRequest r(QUrl("https://api.github.com/repos/a86492135/RAWLens/releases?per_page=100"));
        r.setTransferTimeout(8000);r.setRawHeader("User-Agent","RawLens-Windows");
        auto reply=manager->get(r);
        connect(reply,&QNetworkReply::finished,this,[this,reply,manager]{
            const auto entries=reply->error()==QNetworkReply::NoError
                ?QJsonDocument::fromJson(reply->readAll()).array():QJsonArray{};
            manager->deleteLater();
            const QString backend=RAWLENS_CUDA?"CUDA":"CPU";
            const auto release=windowsRelease(entries,backend);
            const auto& v=release.version;
            const bool newer=offersUpdate(v,stableVersion(RL_APP_VERSION),RL_PREVIEW_NUMBER>0);
            const QString text=v.isNull()?"未获取到 Windows x64 "+backend+" 正式版本。"
                :newer?"发现正式版 "+v.toString():"没有更新的正式版本。";
            const auto page=newer?releases+"/tag/"+release.tag:releases;
            if(QMessageBox::question(this,"检查更新",text+"\n打开 GitHub 发布页？")==QMessageBox::Yes)QDesktopServices::openUrl(QUrl(page));
        });});
    add(help,"关于 RawLens","",[this]{
        std::string name;bool gpu=alder::cudaAvailable(&name);
        QMessageBox::about(this,"RawLens","RawLens for Windows   " RL_DISPLAY_VERSION "\n" RL_BANYAN_LABEL "\n" RL_ALDER_LABEL "\n\n"+
            (gpu?"CUDA   "+QString::fromStdString(name):QString("当前可用   CPU"))+"\nGPL v3   ·   Qt "+QString(qVersion()));});
    add(help,"关于 Qt","",[]{QApplication::aboutQt();});
    connect(home->check,&QPushButton::clicked,check,&QAction::trigger);
    for(auto m:{f,v,edit,dev,help})addActions(m->actions());
}
void Window::shortcut(QString key){
    keepKey->setText(key.toUpper());keepButton->setToolTip("保留或取消保留  "+key.toUpper()+" / 空格");
    delete custom;custom=new QShortcut(QKeySequence(key),this);
    connect(custom,&QShortcut::activated,this,[this]{mark(cursor,-2);});QSettings().setValue("keepKey",key);
}
void Window::warn(const QString& text){
    QMessageBox q(QMessageBox::Warning,"RawLens",text,QMessageBox::Ok,this);q.setTextFormat(Qt::PlainText);q.exec();
}
void Window::choose(bool image,QString start){
    if(busy)return;
    if(start.isEmpty())start=folder;
    auto path=image?QFileDialog::getOpenFileName(this,"打开照片",start):QFileDialog::getExistingDirectory(this,"选择照片文件夹",start);
    if(!path.isEmpty())open(path);
}
void Window::tool(std::function<QString(Progress)> work,std::function<void(QString)> done){
    if(busy)return;
    busy=true;statusBar()->show();cancel.store(0);stop->setEnabled(true);bar->setRange(0,0);bar->show();stop->show();
    merge->setEnabled(false);format->setEnabled(false);filter->setEnabled(false);refresh();
    files.start([this,work,done]{
        QString msg;QElapsedTimer tick;tick.start();
        try{msg=work([this,&tick](int n,int total){
            if(tick.elapsed()<70 && n!=total)return;
            tick.restart();
            QMetaObject::invokeMethod(this,[this,n,total]{bar->setRange(0,total);bar->setValue(n);},Qt::QueuedConnection);
        });}catch(...){msg="操作中断，请核对目录和可用内存。";}
        QMetaObject::invokeMethod(this,[this,done,msg]{
            busy=false;bar->hide();stop->hide();merge->setEnabled(true);format->setEnabled(true);filter->setEnabled(true);
            if(statusBar()->currentMessage().isEmpty())statusBar()->hide();
            refresh();done(msg);
        },Qt::QueuedConnection);
    });
}
void Window::open(QString path){
    if(busy||path.isEmpty())return;
    QFileInfo input(path);
    const bool one=input.isFile(); if(!input.exists()||input.canonicalFilePath().isEmpty()){warn("找不到文件，请检查磁盘。");return;}
    bool enterSingle=one || single() || folder!=input.canonicalFilePath();
    preferred=one?input.canonicalFilePath():QString();
    previous=one?QString():valid()&&input.canonicalFilePath()==folder?current().path:QString();
    folder=one?input.canonicalPath():input.canonicalFilePath();
    if(folder.isEmpty()){warn("没有找到照片文件夹。");return;}
    jobs.clear();hist->data.reset();frame.reset();canvas->display({});dirty=false;complete=false;
    options.lockedGain=0;switchPage(gallery);statusBar()->show();
    cursor=-1;album.reset({});album.photos.clear();
    {QSignalBlocker a(format),b(filter);format->setCurrentIndex(0);filter->setCurrentIndex(0);}
    recount();
    folderName->setText(shortName(QDir(folder).dirName(),20));folderName->setToolTip(folder);
    setWindowTitle(QDir::toNativeSeparators(folder)+"    /    RawLens");
    const bool pairs=merge->isChecked();
    note("正在读取照片和星级…");
    tool([this,path=folder,pairs](Progress report){
        QString error;
        scan(path,pairs,error,&cancel,report,[this](QList<Photo> block){
            QMetaObject::invokeMethod(this,[this,block=std::move(block)]{
                album.add(block);if(cursor<0)pick(0);
                if(!single())summary->setText(QString("已读取 %1 张").arg(album.rowCount()));
                else counter->setText(QString("%1 / %2").arg(cursor+1).arg(album.rowCount()));
            },Qt::QueuedConnection);
        });
        return error;
    },[this,enterSingle](QString error){
        complete=error.isEmpty()&&!cancel.load();recount();
        if(complete&&album.rowCount()){
            QSettings s;auto recent=s.value("folders").toStringList();
            recent.removeAll(folder);recent.prepend(folder);s.setValue("folders",recent.mid(0,8));
        }
        if(complete){
            statusBar()->clearMessage();statusBar()->hide();
            if(!album.rowCount())note("当前目录没有可识别的照片");
        }
        else note(cancel.load()?"已取消扫描。按 F5 重新读取后可操作文件。":error);
        auto target=preferred.isEmpty()?previous:preferred;
        if(!single()&&album.rowCount()){
            int r=0;
            if(!target.isEmpty()){
                for(;r<album.rowCount();++r)if(album.at(r).path==target || album.at(r).jpeg==target)break;
            }
            if(r>=album.rowCount()&&!preferred.isEmpty()){note("此文件无法作为照片打开");}
            else if(enterSingle&&complete)view(r<album.rowCount()?r:0);
            else pick(r<album.rowCount()?r:0);
        }
        refresh();
    });
}
bool Window::matches(const Photo& p)const{
    if(format->currentIndex()==1)return p.raw;
    const auto ext=QFileInfo(p.path).suffix().toLower();
    const bool jpeg=ext=="jpg"||ext=="jpeg"||ext=="jpe";
    if(format->currentIndex()==2)return jpeg;
    if(format->currentIndex()==3)return !p.raw&&!jpeg;
    return true;
}
void Window::refilter(){
    int old=valid()?album.rows[cursor]:-1;
    QList<int> rows;int f=filter->currentIndex();
    for(int i=0;i<album.photos.size();++i){
        const auto& p=album.photos.at(i);
        bool ok=f==0||(f==1&&p.kept)||(f==2&&!p.kept)||(f==3&&p.rating>0)||(f==4&&p.rating>=4)||
            (f==5&&p.locked)||(f==6&&p.rating==0)||(f>=7&&p.rating==f-6);
        if(ok&&matches(p))rows.append(i);
    }
    int row=int(rows.indexOf(old));if(row<0)row=qMin(cursor,int(rows.size())-1);
    cursor=-1;album.reset(std::move(rows));dirty=false;recount();
    if(!album.rowCount()){
        if(single())showGrid();refresh();
    }else if(single()){
        view(qMax(0,row));
    }else pick(qMax(0,row));
}
void Window::pick(int r){
    if(r<0||r>=album.rowCount())return;
    cursor=r;auto s=single()?film:grid;
    auto idx=album.index(r);s->setCurrentIndex(idx);
    s->scrollTo(idx,single()?QAbstractItemView::PositionAtCenter:QAbstractItemView::EnsureVisible);refresh();
}
void Window::showGrid(){
    if(!single())return;
    jobs.leave();switchPage(gallery);grid->setFocus();frame.reset();hist->data.reset();canvas->display({});
    if(dirty)refilter();else pick(cursor);
}
void Window::view(int r){
    if(r<0||r>=album.rowCount())return;
    bool advance=single();if(advance && cursor==r)return;
    direction=r<cursor?-1:1;
    if(!advance)cursor=-1; // Ignore QListView restoring focus during the page switch.
    switchPage(viewer);
    frame.reset();hist->data.reset();hist->update();canvas->message.clear();
    refreshDetails(false);pick(r);film->setFocus();
    auto im=jobs.thumb(current(),1728);if(im.isNull())im=jobs.thumb(current());
    canvas->display(im,{},true);request(advance?45:0);
}
void Window::step(int by){
    if(valid())view(qBound(0,cursor+by,album.rowCount()-1));
}
void Window::request(int delay){
    if(!single()||!valid())return;
    QList<Photo> next;
    if(prefetch->isChecked())for(int d:{direction,-direction})if(cursor+d>=0 && cursor+d<album.rowCount())next<<album.at(cursor+d);
    canvas->message=frame?"正在更新显影…":"预览  ·  正在读取全尺寸…";canvas->update();
    jobs.select(current(),next,options,useWic->isChecked(),delay);
}
void Window::display(Display result,bool cached){
    frame=std::move(result);hist->data=frame;hist->update();
    if(!frame){
        canvas->message="仅预览  ·  未能显影，请检查格式、文件或 Windows RAW 扩展";canvas->update();
    }else{
        canvas->message={};canvas->display(frame->image,frame->focus);
    }
    refreshDetails(cached);refresh();
}
void Window::refreshDetails(bool cached){
    const auto d=frame?frame->details:CaptureDetails{};
    auto read=[](QLabel* l,const QString& value){
        l->setText(value.isEmpty()?"—":value);l->setToolTip(value);
    };
    read(focal,d.focal);read(aperture,d.aperture);read(shutter,d.shutter);read(iso,d.iso);
    const auto size=frame?frame->image.size():QSize();
    const QString resolution=frame?QString("%1 × %2  (%3 MP)").arg(size.width()).arg(size.height())
        .arg(double(size.width())*size.height()/1e6,0,'f',1):QString("—");
    const QStringList data={d.model,d.lens,d.date,resolution,d.encoding,d.bits};
    bool first=true;
    for(int n=0;n<data.size();++n){
        auto value=metadata[n];auto row=value->parentWidget();
        row->setVisible(!data[n].isEmpty());
        if(data[n].isEmpty())continue;
        value->setText(data[n]);value->setToolTip(data[n]);
        const QString edge=first?"":"QWidget#meta {border-top:1px solid rgba(255,255,255,30);}";
        if(row->styleSheet()!=edge)row->setStyleSheet(edge);
        first=false;
    }
    bitsBadge->setVisible(!d.bits.isEmpty());bitsBadge->setText(d.bits);
    encodingBadge->setText(d.encoding);
    bool raw=frame&&frame->raw;
    engineBadge->setText(frame?(raw?(frame->cuda?"GPU":"CPU"):"图像"):"预览");
    engine->setToolTip(frame?frame->note:QString());
    engine->setText(!frame?(canvas->message.startsWith("仅预览")?"全尺寸图像不可用":"正在读取拍摄信息…"):
                    raw?frame->decoder+" · "+(frame->cuda?"CUDA":"CPU"):frame->decoder);
    timing->setText(!frame?QString():cached?QString("命中缓存"):QString("总计 %1 ms").arg(frame->decodeMs,0,'f',0));
    timings->setVisible(raw);
    if(raw){
        QStringList costs;
        if(!frame->device.isEmpty())costs<<frame->device;
        if(frame->unpackMs>0)costs<<QString("解包    %1 ms").arg(frame->unpackMs,0,'f',1);
        costs<<QString("总计    %1 ms").arg(frame->decodeMs,0,'f',1);
        rawCost->setText(costs.join('\n'));
    }
    rawTools->setVisible(raw);
    minusEV->setEnabled(ev->value()>-1);plusEV->setEnabled(ev->value()<1);
}
// Count when a scan or filter changes. Never traverse the catalog while stepping through photos.
void Window::recount(){
    keptTotal=keptScope=cleanableRaw=cleanableOther=0;
    int formats=0;
    for(const auto& p:std::as_const(album.photos)){
        keptTotal+=p.kept;
        if(p.raw)formats|=1;
        else {
            const auto ext=QFileInfo(p.path).suffix().toLower();
            formats|=(ext=="jpg"||ext=="jpeg"||ext=="jpe")?2:4;
        }
        if(matches(p))keptScope+=p.kept;
    }
    for(int row:std::as_const(album.rows)){
        const auto& p=album.photos.at(row);
        if(canTrash(p))++(p.raw?cleanableRaw:cleanableOther);
    }
    format->setVisible((formats&(formats-1))!=0 || format->currentIndex()!=0);
}
void Window::refresh(){
    const bool active=valid()&&!busy&&complete;
    save->setEnabled(!busy&&complete&&keptTotal>0);
    save->setText(QString("一键拷卡 · %1").arg(keptTotal));
    showSingle->setEnabled(valid());
    remove->setEnabled(active&&canTrash(current()));
    bool rawGroup=valid()&&current().raw;
    int nClean=rawGroup?cleanableRaw:cleanableOther;
    clean->setEnabled(active&&filter->currentIndex()==0&&nClean>0);
    clean->setText(QString("清理未保留的 %1（%2 张）…").arg(rawGroup?"RAW":"常规图片").arg(nClean));
    const QString total=QString("%1 张").arg(album.rowCount());
    if(!single()){
        folderCount->setText(total);
        emptyGrid->setText(busy?"正在读取照片…":"没有符合条件的照片");emptyGrid->setVisible(album.rowCount()==0);
        gridFile->setText(valid()?shortName(current().name,33):"未选中照片");gridFile->setToolTip(valid()?current().path:QString());
        if(!busy)summary->setText("点按文件名选中，点按照片打开");
        return;
    }
    if(!valid())return;
    const auto& p=current();
    const auto type=QFileInfo(p.path).suffix().toUpper();
    const QString size=p.bytes<1000000?QString("%1 KB").arg(qMax(qint64(1),p.bytes/1000)):
        QString("%1 MB").arg(p.bytes/1000000.,0,'f',1);
    file->setText(shortName(p.name,32));file->setToolTip(p.path);
    counter->setText(QString("%1 / %2   ·   %3   ·   %4").arg(cursor+1).arg(album.rowCount()).arg(type,size));
    detail->setText(shortName(p.name,26));detail->setToolTip(p.name);
    typeBadge->setText((p.jpeg.isEmpty()?type:QString("JPG+RAW"))+(p.locked?" · 已锁":""));
    sizeBadge->setText(size);
    // The full compression description remains in the metadata card on narrow layouts.
    int badgeWidth=0;
    for(auto b:{typeBadge,encodingBadge,engineBadge,bitsBadge,sizeBadge})
        if(!b->text().isEmpty())badgeWidth+=b->sizeHint().width()+4;
    encodingBadge->setVisible(!encodingBadge->text().isEmpty() && badgeWidth<=panel->width()-40);
    filmFilter->setText(filter->currentText());filmCount->setText(total);
    filmKept->setText(QString("保留 %1").arg(keptScope));
    previousButton->setVisible(cursor>0);nextButton->setVisible(cursor+1<album.rowCount());
    keepButton->setText(p.kept?"已保留":"保留图片");keepButton->setEnabled(active);
    if(!keepButton->property("kept").isValid()||keepButton->property("kept").toBool()!=p.kept){
        setFlag(keepButton,"kept",p.kept);keepButton->setIcon(icon(p.kept?Symbol::Kept:Symbol::Keep));
    }
    ratingMenu->setEnabled(active);ratingMenu->setText(p.ratedOverride?"本机 ▾":p.fileRating?"文件 ▾":"评分 ▾");
    ratingMenu->setToolTip(QString("文件评分 %1 星 · 当前 %2 星").arg(p.fileRating).arg(p.rating));
    restoreRating->setEnabled(p.ratedOverride);
    copyButton->setEnabled(active&&keptScope>0);
    for(auto b:{sendPS,sendLR,revealButton})b->setEnabled(active);
    int n=0;for(auto star:stars){
        star->setEnabled(active);bool rated=++n<=p.rating;
        if(star->property("rated").isValid()&&star->property("rated").toBool()==rated)continue;
        star->setProperty("rated",rated);star->setAccessibleDescription(rated?"已选":"未选");
        star->setIcon(rated?icon(Symbol::Rated,QColor("#ffd60a")):icon(Symbol::Star,QColor("#a3a9b4")));
    }
    bool raw=frame&&frame->raw;
    lockGain->setEnabled((raw&&frame->gain>0)||options.lockedGain>0);
    if(raw){
        gainValue->setText(QString("%1×").arg(frame->gain,0,'f',3));
        gainState->setText(options.lockedGain>0?"锁定":"自动");
        lockGain->setAccessibleDescription(gainValue->text()+" "+gainState->text());
    }
    bool enabled=focus->isChecked();
    afButton->setChecked(enabled);
    if(!afButton->property("active").isValid()||afButton->property("active").toBool()!=enabled){
        afButton->setProperty("active",enabled);
        afButton->setIcon(icon(Symbol::Focus,enabled?QColor("#ffa12b"):QColor("#e6e9f0")));
    }
    focusChip->setVisible(enabled);
    int count=frame?int(frame->focus.size()):0;
    focusStatus->setText(count>1?QString("相机对焦点 · %1").arg(count):count?"相机对焦点":
        !frame&&!canvas->message.startsWith("仅预览")?"正在读取对焦信息…":"无可用的对焦点记录");
    focusZoom->setVisible(count>0);focusChip->adjustSize();
}
void Window::mark(int row,int value){
    if(busy||!complete||row<0||row>=album.rowCount())return;
    auto& p=album.photos[album.rows[row]];QString error;
    const bool wasKept=p.kept,wasCleanable=canTrash(p);
    bool ok=value==-2?setKept(p,!p.kept,error):setRating(p,p.rating==value?0:value,error);
    if(!ok){warn(error);return;}
    const int changed=int(p.kept)-int(wasKept);
    keptTotal+=changed;keptScope+=changed;
    (p.raw?cleanableRaw:cleanableOther)+=int(canTrash(p))-int(wasCleanable);
    album.updateRow(row);pick(row);
    if(filter->currentIndex()!=0){
        if(single())dirty=true;
        else refilter();
    }
}
void Window::gain(){
    if(options.lockedGain>0)options.lockedGain=0;
    else if(single()&&frame&&frame->gain>0)options.lockedGain=frame->gain;
    else return;
    refresh();request();
}
void Window::adobe(bool lr){
    if(!valid())return;
    QSettings s;const QString key=lr?"lrPath":"psPath";
    const QString name=lr?"Lightroom":"Photoshop";
    QString exe=s.value(key).toString();
    if(!QFileInfo(exe).isFile()){
        exe=QFileDialog::getOpenFileName(this,"选择已安装的 "+name+" 应用程序",qEnvironmentVariable("ProgramFiles")+"/Adobe","Windows 应用程序 (*.exe)");
        if(exe.isEmpty())return;
        if(!QFileInfo(exe).isFile()||!exe.endsWith(".exe",Qt::CaseInsensitive)){warn("请选择本机已安装的应用程序。");return;}
        s.setValue(key,exe);
    }
    if(!currentFile(current())||!QProcess::startDetached(exe,{QDir::toNativeSeparators(current().path)})){
        warn("文件已变化或无法启动 "+name+"。");return;
    }
    note("已发送原片到 "+name+"，请在应用中确认打开或导入。");
}
void Window::reveal(){
    if(!valid())return;
#ifdef Q_OS_WIN
    auto exe=qEnvironmentVariable("SystemRoot")+"/explorer.exe";
    if(QProcess::startDetached(exe,{"/select,",QDir::toNativeSeparators(current().path)}))return;
#endif
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}
void Window::copy(bool filtered,bool ratings){
    if(busy||!complete||folder.isEmpty())return;
    QList<Photo> items;
    if(filtered){
        if(single()&&dirty)showGrid();
        for(int i:std::as_const(album.rows))items<<album.photos.at(i);
    } else {
        for(const auto& p:std::as_const(album.photos))if(p.kept&&(!single()||matches(p)))items<<p;
    }
    if(items.isEmpty()){warn("没有可拷贝的照片。请先保留图片或调整筛选。");return;}
    int count=0;for(const auto& p:std::as_const(items))count+=1+!p.jpeg.isEmpty();
    QString prompt=QString("选择目标目录  ·  %1 组，%2 个文件").arg(items.size()).arg(count);
    auto dest=QFileDialog::getExistingDirectory(this,prompt);if(dest.isEmpty())return;
    bool existing=single()&&!filtered;
    if(!existing){
        bool ok=false;auto label=QInputDialog::getText(this,ratings?"导出副本及星级":"拷卡",
            QString("新建文件夹，拷贝 %1 组照片（%2 个文件）").arg(items.size()).arg(count),
            QLineEdit::Normal,"RawLens-"+QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss"),&ok).trimmed();
        if(!ok)return;
        if(label.isEmpty()||label=="."||label==".."||label.contains('/')||label.contains('\\')||label.contains(':')){warn("文件夹名称无效。");return;}
        dest=QDir(dest).filePath(label);
    }
    tool([this,items,dest,ratings,existing](Progress report){
        QString error;copyPhotos(items,dest,ratings,error,&cancel,report,existing);return error;
    },[this,dest,count](QString error){
        if(!error.isEmpty())warn(error);else if(cancel.load())note("拷贝已停止，请核对目标文件夹。");
        else note(QString("已拷贝并核验 %1 个文件    %2").arg(count).arg(dest));
    });
}
void Window::trash(bool bulk){
    if(single()||busy||!valid()||!complete)return;
    QList<Photo> items;int count=0;
    if(bulk){
        if(filter->currentIndex()!=0){warn("请先切换到「全部照片」核对清理范围。");return;}
        for(int i:std::as_const(album.rows)){
            const auto& p=album.photos.at(i);
            if(p.raw==current().raw && canTrash(p))items<<p;
        }
    }else if(canTrash(current()))items<<current();
    if(items.isEmpty()){warn("没有可清理的照片。已保留、加锁或有星级保护的照片均会跳过。");return;}
    for(const auto& p:std::as_const(items))count+=1+!p.jpeg.isEmpty();
    QString text=QString("%1\n%2 组，合计 %3 个文件。合并显示的 JPG 将一同移走，XMP 留在原处。\n\n")
        .arg(QDir::toNativeSeparators(folder)).arg(items.size()).arg(count);
    for(int i=0;i<qMin(5,int(items.size()));++i)text+=items[i].name+"\n";
    if(items.size()>5)text+="…\n";
    if(bulk&&!confirm(this,"清理未保留的照片",text+"已跳过有星、加锁和已保留照片。请先备份。","继续核对"))return;
    if(!confirm(this,bulk?"再次确认批量清理":"删除图片",text+"将移动原片。仅支持本机固定盘的回收站，失败时已移动的文件不会自动还原。","移到回收站"))return;
    jobs.clear();
    tool([this,items](Progress report){
        QString error;trashPhotos(items,error,&cancel,report);return error;
    },[this](QString error){if(!error.isEmpty())warn(error);open(folder);});
}
bool Window::eventFilter(QObject* o,QEvent* event){
    // Strip activates the thumbnail on release. Avoid selecting and recentering it
    // on press, which would move a different thumbnail under the pointer.
    if(o==film->viewport() && (event->type()==QEvent::MouseButtonPress||event->type()==QEvent::MouseButtonDblClick)){
        if(static_cast<QMouseEvent*>(event)->button()==Qt::LeftButton)film->setFocus(Qt::MouseFocusReason);
        return true;
    }
    if(event->type()==QEvent::Resize){
        if(o==canvas && previousButton && nextButton){
            previousButton->move(12,(canvas->height()-34)/2);nextButton->move(canvas->width()-46,(canvas->height()-34)/2);
        }else if(o==grid->viewport())emptyGrid->setGeometry(grid->viewport()->rect());
    }
    if(event->type()!=QEvent::KeyPress)return QMainWindow::eventFilter(o,event);
    auto k=static_cast<QKeyEvent*>(event);auto key=k->key();
    if(k->modifiers()&(Qt::ControlModifier|Qt::AltModifier|Qt::MetaModifier))return false;
    if(key==Qt::Key_Return||key==Qt::Key_Enter||key==Qt::Key_Escape){if(single())showGrid();else view(cursor);return true;}
    if(key==Qt::Key_Space){if(!k->isAutoRepeat())mark(cursor,-2);return true;}
    if(key>=Qt::Key_0&&key<=Qt::Key_5){if(!k->isAutoRepeat())mark(cursor,key-Qt::Key_0);return true;}
    if(!single())return false;
    switch(key){
        case Qt::Key_Left:case Qt::Key_Up:step(-1);break;
        case Qt::Key_Right:case Qt::Key_Down:step(1);break;
        case Qt::Key_Home:view(0);break;
        case Qt::Key_End:view(album.rowCount()-1);break;
        case Qt::Key_Z:canvas->actual();break;
        case Qt::Key_F:canvas->reset();break;
        case Qt::Key_I:info->trigger();break;
        case Qt::Key_L:gain();break;
        case Qt::Key_S:sharp->setValue(sharp->value()?0:lastSharp);break;
        case Qt::Key_Plus:case Qt::Key_Equal:canvas->zoom(1.25);break;
        case Qt::Key_Minus:canvas->zoom(.8);break;
        default:return false;
    }
    return true;
}
void Window::dragEnterEvent(QDragEnterEvent* e){
    if(!busy && e->mimeData()->hasUrls()&&e->mimeData()->urls().first().isLocalFile())e->acceptProposedAction();
}
void Window::dropEvent(QDropEvent* e){
    const auto list=e->mimeData()->urls();if(!busy&&!list.isEmpty()){e->acceptProposedAction();open(list.first().toLocalFile());}
}
void Window::closeEvent(QCloseEvent* e){
    if(busy){cancel.store(1);note("正在安全停止操作，完成后请再次关闭。");e->ignore();return;}
    e->accept();
}
static bool testWindowsReleases(){
    auto entry=[](QString tag,QString name,bool draft=false,bool preview=false,QString state="uploaded",int size=100){
        const QJsonObject asset{{"name",name},{"state",state},{"size",size}};
        return QJsonObject{{"tag_name",tag},{"draft",draft},{"prerelease",preview},{"assets",QJsonArray{asset}}};
    };
    const QString cpu="RawLens-3.9.0-Windows-x64-CPU.zip";
    const auto mac=entry("v3.9.0","RawLens-3.9.0-arm64.dmg");
    auto shared=mac;
    auto assets=mac.value("assets").toArray();
    for(const QString backend:{"CPU","CUDA"}){
        const QString name="RawLens-3.9.0-preview.1-Windows-x64-"+backend+".zip";
        assets.append(QJsonObject{{"name",name},{"state","uploaded"},{"size",100}});
    }
    shared["assets"]=assets;
    if(!windowsRelease({shared},"CPU").version.isNull() || !windowsRelease({shared},"CUDA").version.isNull())return false;
    assets.append(entry("v3.9.0",cpu).value("assets").toArray().first());
    shared["assets"]=assets;
    if(windowsRelease({shared},"CPU").tag!="v3.9.0" || !windowsRelease({shared},"CUDA").version.isNull())return false;
    const QJsonArray invalid{mac,entry("v3.9.0-preview.1",cpu),entry("v3.9.0",cpu,true),
        entry("v3.9.0",cpu,false,true),entry("v3.9.0",cpu,false,false,"open"),
        entry("v3.9.0",cpu,false,false,"uploaded",0),entry("v3.9.1",cpu)};
    if(!windowsRelease(invalid,"CPU").version.isNull())return false;
    const auto cuda=entry("v3.9.1","RawLens-3.9.1-Windows-x64-CUDA.zip");
    if(!windowsRelease({mac,cuda},"CPU").version.isNull())return false;
    const QJsonArray mixed{cuda,mac,entry("v3.9.0",cpu),entry("v3.10.0","RawLens-3.10.0-Windows-x64-CPU.zip"),
                           entry("v3.8.0","RawLens-3.8.0-Windows-x64-CPU.zip")};
    return windowsRelease(mixed,"CPU").tag=="v3.10.0" && windowsRelease(mixed,"CUDA").tag=="v3.9.1";
}
int Window::selfTest(const QString& output){
    // Windows GUI builds may lack stderr. The CTest wrapper also collects a per-run log.
    QFile log(qEnvironmentVariable("RAWLENS_TEST_LOG"));
    if(!log.fileName().isEmpty())log.open(QIODevice::WriteOnly|QIODevice::Truncate|QIODevice::Text);
    auto report=[&](const QString& line){
        const auto message=line.toUtf8()+"\n";
        if(log.isOpen()){log.write(message);log.flush();}
        qInfo().noquote()<<line;
    };
    report(QString("Desktop self-test Qt %1, platform %2, scale %3, font %4")
           .arg(qVersion(),QGuiApplication::platformName()).arg(devicePixelRatioF()).arg(fontInfo().family()));
    auto fail=[&](int code,int line,const char* check){
        report(QString("FAILED %1 (%2) Window.cpp:%3").arg(code).arg(check).arg(line));
        QString context;
        QDebug(&context).nospace()<<"size="<<size()<<" active="<<isActiveWindow()<<" page="<<stack->currentIndex()
            <<" rows="<<album.rowCount()<<" current="<<cursor<<" filmCurrent="<<film->currentIndex().row()
            <<" scanned="<<complete<<" menuVisible="<<appMenu->isVisible()<<" frame="<<bool(frame)
            <<" grid="<<grid->viewport()->size()<<" cell="<<grid->gridSize()<<" film="<<film->viewport()->size()
            <<" inspector="<<scroll->viewport()->size()<<" horizontalOverflow="<<scroll->horizontalScrollBar()->maximum()
            <<" lens="<<metadata.at(1)->size()<<" lensHeightHint="<<metadata.at(1)->heightForWidth(metadata.at(1)->width())
            <<" encodingVisible="<<encodingBadge->isVisible();
        report(context);return code;
    };

    if(!testWindowsReleases())return fail(14,__LINE__,"release selection");
    const auto installed=stableVersion(RL_APP_VERSION);
    const auto stable=stableVersion("v" RL_APP_VERSION);
    const QVersionNumber next(installed.majorVersion()+1,0,0);
    if(installed.isNull() || stable!=installed || !stableVersion("v" RL_APP_VERSION "-preview.1").isNull()
       || !offersUpdate(stable,installed,true) || offersUpdate(stable,installed,false)
       || !offersUpdate(next,installed,false) || offersUpdate(installed,next,true))return fail(13,__LINE__,"update logic");
    QTemporaryDir data;
    if(!data.isValid())return fail(2,__LINE__,"temporary directory");
    auto wait=[](auto pred){
        QElapsedTimer timer;timer.start();
        while(timer.elapsed()<18000){
            QApplication::processEvents(QEventLoop::AllEvents,20);
            if(pred())return true;
            QThread::msleep(5);
        }
        return false;
    };
    auto shot=[this,&output](QString name){
        QApplication::processEvents();
        return output.isEmpty()||grab().save(QDir(output).filePath(name+".png"));
    };
    auto visibleIn=[&](QWidget* child,QWidget* parent){
        const QRect bounds(child->mapTo(parent,QPoint()),child->size());
        if(child->isVisible()&&!bounds.isEmpty()&&parent->rect().contains(bounds))return true;
        QString description;
        QDebug(&description)<<"control"<<child->objectName()<<child->accessibleName()<<"visible"<<child->isVisible()
                            <<"bounds"<<bounds<<"parent"<<parent->size();
        report(description);return false;
    };
    auto key=[](QWidget* target,int code){
        QKeyEvent press(QEvent::KeyPress,code,Qt::NoModifier),release(QEvent::KeyRelease,code,Qt::NoModifier);
        QApplication::sendEvent(target,&press);QApplication::sendEvent(target,&release);
    };
    auto narrow=[&](const QString& name,auto check){
        const QSize old=size();resize(900,600);QApplication::processEvents();
        bool ok=width()==900 && height()==600 && check() && shot(name+"-narrow");
        if(!ok)report(QString("%1 narrow size %2 x %3").arg(name).arg(width()).arg(height()));
        resize(old);QApplication::processEvents();return ok;
    };
    if(!narrow("home",[&]{return visibleIn(home->choose,home)&&visibleIn(home->check,home)&&visibleIn(home->more,home)&&
        visibleIn(home->rescan,home)&&home->choose->menu()&&home->more->menu();}))return fail(16,__LINE__,"home layout");
    activateWindow();home->choose->setFocus();QApplication::processEvents();
    key(home->choose,Qt::Key_F10);
    if(!appMenu->isVisible()||!appMenu->activeAction())return fail(31,__LINE__,"F10 app menu");
    appMenu->close();QApplication::processEvents();
    QImage scene(resource("Sunrise.png"));
    if(scene.isNull()||!shot("home"))return fail(3,__LINE__,"home artwork or capture");
    // The optional screenshot fixture uses only bundled artwork and its own temporary ratings.
    QDir photos(data.filePath("日照金山"));
    if(!photos.mkpath("."))return fail(4,__LINE__,"photo fixture");
    const int total=output.isEmpty()?9:24;
    QImage evening(resource("Afterglow.png"));if(evening.isNull())return fail(4,__LINE__,"photo fixture");
    for(int i=0;i<total;++i){
        const QImage& im=i%2?evening:scene;
        if(!im.save(photos.filePath(QString("DSC%1.jpg").arg(i,5,10,QChar('0')))))return fail(4,__LINE__,"photo fixture");
    }
    open(photos.path());
    if(!wait([&]{return !busy;})||!complete||album.rowCount()!=total)return fail(5,__LINE__,"initial scan");
    if(!single()||cursor!=0)return fail(15,__LINE__,"initial selection");
    showGrid();mark(1,4);mark(1,-2);mark(2,3);mark(5,5);
    filter->setCurrentIndex(4);if(album.rowCount()!=2)return fail(6,__LINE__,"four star filter");
    filter->setCurrentIndex(1);if(album.rowCount()!=1||!current().kept||current().rating!=4)return fail(7,__LINE__,"kept filter");
    filter->setCurrentIndex(0);
    if(!output.isEmpty()){
        for(int i:{6,11,15,19,22}){mark(i,i%2?5:4);mark(i,-2);}
        pick(11);
    }
    if(!wait([&]{
        bool ready=true;
        for(const auto& p:std::as_const(album.photos))if(jobs.thumb(p).isNull())ready=false;
        return ready;
    })||!shot("grid"))return fail(8,__LINE__,"thumbnail decoding");
    if(!narrow("grid",[&]{return visibleIn(clean,gallery)&&visibleIn(remove,gallery)&&
        visibleIn(save,top)&&visibleIn(showSingle,top)&&visibleIn(more,top);}))return fail(17,__LINE__,"grid layout");
    if(grid->width()>=1260 && grid->visualRect(album.index(5)).top()!=grid->visualRect(album.index(0)).top())return fail(12,__LINE__,"grid columns");
    view(1);step(1);step(1);step(-1);
    if(!wait([&]{return bool(frame);})||cursor!=2||frame->image.size()!=scene.size())return fail(9,__LINE__,"single preview");
    if(!shot("single"))return fail(10,__LINE__,"single capture");
    canvas->actual();canvas->reset();
    if(!narrow("single",[&]{return visibleIn(keepButton,panel)&&visibleIn(controls,panel)&&
        visibleIn(film,viewer)&&visibleIn(focusChip,canvas)&&visibleIn(previousButton,canvas)&&
        visibleIn(nextButton,canvas)&&visibleIn(infoButton,top)&&visibleIn(zoom,top)&&
        panel->width()==342&&filmBar->height()==92&&film->height()==78&&canvas->width()>=500;}))return fail(18,__LINE__,"single layout");
    for(auto b:{more,save,infoButton,ratingMenu,keepButton,copyButton})
        if(b->focusPolicy()!=Qt::TabFocus)return fail(32,__LINE__,"Tab navigation");
    auto inSync=[this]{return valid()&&film->currentIndex().row()==cursor&&file->text()==current().name;};
    for(int code:{Qt::Key_PageDown,Qt::Key_PageUp}){
        key(film,code);if(!inSync())return fail(33,__LINE__,"film keyboard selection");
    }
    film->setCurrentIndex(album.index(0));if(!inSync()||cursor!=0)return fail(34,__LINE__,"film direct selection");
    auto clip=film->viewport();
    const QPoint pos=film->visualRect(album.index(3)).center();
    if(!clip->rect().contains(pos))return fail(35,__LINE__,"film click geometry");
    for(auto button:{Qt::RightButton,Qt::LeftButton}){
        QMouseEvent press(QEvent::MouseButtonPress,pos,clip->mapToGlobal(pos),button,button,Qt::NoModifier);
        QMouseEvent release(QEvent::MouseButtonRelease,pos,clip->mapToGlobal(pos),button,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(clip,&press);if(cursor!=0||!inSync())return fail(36,__LINE__,"film press");
        QApplication::sendEvent(clip,&release);if(cursor!=(button==Qt::LeftButton?3:0)||!inSync())return fail(37,__LINE__,"film release");
    }
    view(2);if(!wait([&]{return bool(frame);}))return fail(38,__LINE__,"restore current frame");
    info->setChecked(false);QApplication::processEvents();
    if(panel->isVisible()||!visibleIn(keepButton,compact)||!visibleIn(controls,compact)||
       !narrow("compact",[&]{return visibleIn(keepButton,compact)&&visibleIn(controls,compact);}))return fail(19,__LINE__,"compact layout");
    info->setChecked(true);QApplication::processEvents();
    if(!visibleIn(keepButton,panel)||compact->isVisible())return fail(20,__LINE__,"restore sidebar");
    const int before=keptTotal;keepButton->click();
    if(!current().kept||keptTotal!=before+1||!keepButton->property("kept").toBool())return fail(21,__LINE__,"keep");
    keepButton->click();
    if(current().kept||keptTotal!=before||!keepButton->isEnabled())return fail(22,__LINE__,"unkeep");
    focus->setChecked(false);if(focusChip->isVisible()||canvas->showPoints)return fail(23,__LINE__,"hide AF");
    focus->setChecked(true);
    // A toolbar filter must switch the displayed image, including the no-results path.
    filter->setCurrentIndex(1);
    if(!single()||!valid()||!current().kept||!wait([&]{return bool(frame);}))return fail(24,__LINE__,"filter selection");
    filter->setCurrentIndex(5);
    if(single()||valid()||album.rowCount()!=0||!emptyGrid->isVisible())return fail(25,__LINE__,"empty grid");
    filter->setCurrentIndex(0);
    open(photos.filePath("DSC00001.jpg"));
    if(!wait([&]{return !busy&&single()&&frame;})||cursor!=1||!current().kept||current().rating!=4)return fail(11,__LINE__,"file reopen and persisted ratings");
    // Exercise RAW-only inspector layout with synthetic fields, without requiring a camera file.
    frame=std::make_shared<Frame>(*frame);
    frame->raw=true;frame->gain=1.25f;
    frame->details={"Test body","200–600 mm F5.6–6.3 G OSS + 1.4× Teleconverter","2025:01:02 03:04:05",
                    "600 mm","ƒ/6.3","1/1000 s","12800","14 bit","无损压缩"};
    refreshDetails(false);refresh();QApplication::processEvents();
    QApplication::sendPostedEvents(nullptr,QEvent::LayoutRequest);
    // The short badge is optional when the platform's fallback font is wider.
    // The full compression value must remain visible in the scrollable metadata card.
    if(!rawTools->isVisible()||!lockGain->isEnabled()||
       encodingBadge->text()!=frame->details.encoding||!metadata[4]->isVisible()||metadata[4]->text()!=frame->details.encoding||
       iso->text()!="12800"||metadata[1]->text()!=frame->details.lens||
       scroll->horizontalScrollBar()->maximum()>0||metadata[1]->height()<metadata[1]->heightForWidth(metadata[1]->width()))return fail(26,__LINE__,"RAW inspector");
    if(!scene.save(photos.filePath("other.png")))return fail(27,__LINE__,"PNG fixture");
    open(photos.path());
    if(!wait([&]{return !busy&&single()&&frame;})||!format->isVisible()||rawTools->isVisible())return fail(28,__LINE__,"mixed folder");
    format->setCurrentIndex(3);
    if(!single()||album.rowCount()!=1||current().name!="other.png"||keptScope!=0)return fail(29,__LINE__,"other formats");
    format->setCurrentIndex(2);
    if(!single()||album.rowCount()!=total||keptScope!=before)return fail(30,__LINE__,"JPG filter");
    return 0;
}
}
