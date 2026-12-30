// SPDX-License-Identifier: GPL-3.0-only
#include "Window.h"
#include "AppVersion.h"
#include "EngineVersions.h"
#include <QtNetwork>
namespace lens {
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
QLabel* title(QVBoxLayout* v,QString text){
    auto h=new QLabel(text);h->setStyleSheet("font-weight:600;color:#e4e8ef");v->addWidget(h);return h;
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
    setWindowTitle("RawLens  /  Windows");setWindowIcon(QIcon(resource("RawLens.png")));
    setAcceptDrops(true);setMinimumSize(900,600);resize(1300,838);
    files.setMaxThreadCount(1);QSettings prefs;
    options.sharpenAmount=qBound(0,prefs.value("sharp",65).toInt(),120);
    if(options.sharpenAmount)lastSharp=options.sharpenAmount;
    options.exposureEV=qBound(-1.,prefs.value("ev",0.).toDouble(),1.);
    options.luma=prefs.value("luma",true).toBool();options.chroma=prefs.value("chroma",true).toBool();
    options.cuda=prefs.value("gpu",true).toBool();
    setCentralWidget(stack);
    for(auto w:{static_cast<QWidget*>(home),gallery,viewer})stack->addWidget(w);
    connect(home->open,&QPushButton::clicked,this,[this]{choose();});
    connect(home->file,&QPushButton::clicked,this,[this]{choose(true);});
    bar->setFixedSize(190,14);statusBar()->setSizeGripEnabled(false);
    statusBar()->addPermanentWidget(bar);statusBar()->addPermanentWidget(stop);
    bar->hide();stop->hide();statusBar()->hide();
    connect(stop,&QPushButton::clicked,this,[this]{cancel.store(1);stop->setEnabled(false);note("正在停止…");});
    menu();buildGrid();buildViewer();disks();
    jobs.changed=[this](QString path,int edge){
        if(edge==432){(single()?film:grid)->viewport()->update();return;}
        if(single() && valid() && !frame && current().path==path){
            QImage im=jobs.thumb(current(),1728);if(!im.isNull())canvas->display(im,{},true);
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
Window::~Window(){cancel.store(1);files.waitForDone();jobs.leave();}
void Window::disks(){
    auto row=new QHBoxLayout;home->disks->addLayout(row);
    button(row,"浏览磁盘",[this]{choose(false,QDir::rootPath());});row->addStretch();
    // Drive discovery can block on disconnected SMB mounts.
    files.start([this]{
        QList<QPair<QString,QString>> drives;
        for(const auto& d:QStorageInfo::mountedVolumes()){
            if(!d.isValid()||!d.isReady()||d.bytesTotal()<=0)continue;
            drives.append({d.rootPath(),shortName(d.displayName(),16)});
            if(drives.size()==4)break;
        }
        QMetaObject::invokeMethod(this,[this,drives]{
            auto row=static_cast<QHBoxLayout*>(home->disks->itemAt(0)->layout());
            delete row->takeAt(row->count()-1);
            for(auto d:drives)button(row,d.second,[this,d]{choose(false,d.first);})->setToolTip(d.first);
            row->addStretch();
        },Qt::QueuedConnection);
    });
}
void Window::buildGrid(){
    auto v=layoutFor(gallery,14);auto row=line(v);
    button(row,"‹  首页",[this]{
        if(busy)return;
        jobs.clear();album.reset({});album.photos.clear();cursor=-1;folder.clear();frame.reset();hist->data.reset();canvas->display({});
        stack->setCurrentWidget(home);statusBar()->hide();setWindowTitle("RawLens  /  Windows");
    });
    button(row,"打开文件夹",[this]{choose();});
    format->addItems({"全部格式","仅 RAW","仅 JPG","其他图片"});
    filter->addItems({"全部照片","已保留","未保留","已评分","四星及以上","已加锁","未评分","一星","二星","三星","四星","五星"});
    for(auto c:{format,filter}){row->addWidget(c);connect(c,&QComboBox::currentIndexChanged,this,[this]{if(!busy)refilter();});}
    merge->setToolTip("合并的照片归入 RAW，拷贝时同时包含 JPG。单独看 JPG 时请取消勾选。");
    merge->setChecked(QSettings().value("merge",true).toBool());row->addWidget(merge);
    connect(merge,&QCheckBox::clicked,this,[this](bool on){QSettings().setValue("merge",on);if(!folder.isEmpty())open(folder);});
    row->addStretch();auto size=new QSlider(Qt::Horizontal);size->setRange(160,385);size->setValue(230);size->setFixedWidth(94);
    size->setToolTip("缩略图尺寸");row->addWidget(size);connect(size,&QSlider::valueChanged,grid,&Strip::columns);
    button(row,"单张",[this]{view(cursor);});
    v->addWidget(grid,1);auto foot=line(v);foot->addWidget(summary);foot->addStretch();
    remove=button(foot,"删除图片…",[this]{trash(false);},"danger");
    clean=button(foot,"清理未保留 RAW…",[this]{trash(true);},"danger");
    button(foot,"拷贝筛选结果…",[this]{copy(true);});
    save=button(foot,"一键拷卡",[this]{copy();},"primary");
    for(auto w:{remove,clean}) w->setToolTip("只允许将未保留、未加锁且没有星级保护的照片移至回收站");
}
void Window::buildViewer(){
    auto v=layoutFor(viewer,10);auto head=line(v);
    button(head,"‹  网格",[this]{showGrid();});
    button(head,"←",[this]{step(-1);});button(head,"→",[this]{step(1);});
    head->addWidget(counter);head->addSpacing(6);file->setTextFormat(Qt::PlainText);head->addWidget(file);head->addStretch();
    head->addWidget(zoom);
    button(head,"适应",[this]{canvas->reset();});button(head,"1:1",[this]{canvas->actual();});
    button(head,"对焦点",[this]{focus->trigger();});button(head,"信息  I",[this]{info->trigger();});
    canvas->zoomText=[this](QString s){zoom->setText(s);};
    auto main=line(v);main->addWidget(canvas,1);main->addWidget(panel);
    panel->setFixedWidth(272);panel->setWidgetResizable(true);panel->setFrameShape(QFrame::NoFrame);
    panel->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto area=new QWidget;area->setObjectName("panel");panel->setWidget(area);
    auto rail=layoutFor(area,14);rail->addWidget(hist);
    for(auto t:{detail,engine}){
        t->setWordWrap(true);t->setTextFormat(Qt::PlainText);t->setStyleSheet("color:#b3bdc8;font-size:12px;");
        t->setTextInteractionFlags(Qt::TextSelectableByMouse);rail->addWidget(t);
    }
    title(rail,"显影与预览");
    auto exposure=line(rail);exposure->addWidget(new QLabel("曝光"));exposure->addStretch();
    ev->setRange(-1,1);ev->setSingleStep(.1);ev->setDecimals(2);ev->setSuffix(" EV");ev->setKeyboardTracking(false);
    ev->setValue(options.exposureEV);ev->setMinimumWidth(116);exposure->addWidget(ev);
    connect(ev,&QDoubleSpinBox::valueChanged,this,[this](double value){
        options.exposureEV=value;QSettings().setValue("ev",value);request(80);
    });
    auto strength=line(rail);strength->addWidget(new QLabel("捕获锐化"));strength->addStretch();strength->addWidget(amount);
    sharp->setRange(0,120);sharp->setValue(options.sharpenAmount);rail->addWidget(sharp);amount->setNum(sharp->value());
    auto apply=[this]{options.sharpenAmount=sharp->value();if(sharp->value())lastSharp=sharp->value();
        QSettings().setValue("sharp",sharp->value());request(60);};
    connect(sharp,&QSlider::valueChanged,this,[this,apply](int n){amount->setNum(n);if(!sharp->isSliderDown())apply();});
    connect(sharp,&QSlider::sliderReleased,this,apply);
    auto noise=line(rail);luma->setChecked(options.luma);chroma->setChecked(options.chroma);
    for(auto c:{luma,chroma}){
        noise->addWidget(c);
        connect(c,&QCheckBox::toggled,this,[this]{
            QSettings s;s.setValue("luma",options.luma=luma->isChecked());s.setValue("chroma",options.chroma=chroma->isChecked());request(50);
        });
    }
    auto gainRow=line(rail);
    lockGain=button(gainRow,"锁定增益",[this]{gain();});
    button(gainRow,"重置",[this]{
        options.lockedGain=0;lockGain->setText("锁定增益");
        ev->setValue(0);sharp->setValue(65);luma->setChecked(true);chroma->setChecked(true);request(60);
    });
    rail->addStretch();
    auto editors=line(rail);
    button(editors,"导入 PS",[this]{adobe(false);});button(editors,"Lightroom",[this]{adobe(true);});
    auto rating=line(rail);
    for(int i=1;i<=5;i++){
        auto star=button(rating,"★",[this,i]{mark(cursor,i);},"star");stars.append(star);star->setToolTip(QString("%1 星").arg(i));
    }
    keepButton=button(rail,"保留图片",[this]{mark(cursor,-2);},"primary");keepButton->setFixedHeight(42);
    panel->setVisible(info->isChecked());canvas->showPoints=focus->isChecked();
    for(auto b:viewer->findChildren<QPushButton*>())b->setFocusPolicy(Qt::NoFocus);
    for(auto b:{luma,chroma})b->setFocusPolicy(Qt::NoFocus);
    sharp->setFocusPolicy(Qt::NoFocus);
    connect(ev,&QDoubleSpinBox::editingFinished,this,[this]{if(single()&&ev->hasFocus())film->setFocus();});
    v->addWidget(film);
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
    auto f=menuBar()->addMenu("文件");
    add(f,"打开照片…","Ctrl+O",[this]{choose(true);});
    add(f,"打开文件夹…","Ctrl+Shift+O",[this]{choose();});
    auto recent=f->addMenu("最近打开的文件夹");
    connect(recent,&QMenu::aboutToShow,this,[this,recent]{
        recent->clear();
        const auto paths=QSettings().value("folders").toStringList();
        for(const auto& path:paths)recent->addAction(QDir::toNativeSeparators(path),this,[this,path]{open(path);});
        recent->addSeparator();
        recent->addAction("清除记录",this,[]{QSettings().remove("folders");})->setEnabled(!paths.isEmpty());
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
    auto v=menuBar()->addMenu("查看");
    add(v,"网格 / 单张","Ctrl+2",[this]{if(single())showGrid();else view(cursor);});
    add(v,"实际像素","Ctrl+1",[this]{canvas->actual();});
    add(v,"适应窗口","Ctrl+0",[this]{canvas->reset();});
    focus=toggle(v,"显示相机对焦点","Ctrl+J","focus",false,[this](bool on){
        canvas->showPoints=on;canvas->update();
        if(on&&single()&&frame&&frame->focus.empty())note("此照片没有可用的对焦点记录");});
    add(v,"放大到首个对焦点","Ctrl+Shift+J",[this]{
        if(!single()||!frame||frame->focus.empty()){note("未找到对焦点记录");return;}
        focus->setChecked(true);canvas->actual(true);});
    info=toggle(v,"显示信息栏","Ctrl+I","info",true,[this](bool on){panel->setVisible(on);});
    add(v,"全屏","F11",[this]{if(isFullScreen())showNormal();else showFullScreen();});
    auto edit=menuBar()->addMenu("照片");
    add(edit,"保留 / 取消保留","Space",[this]{mark(cursor,-2);});
    add(edit,"恢复文件评分","",[this]{mark(cursor,-1);});
    add(edit,"删除图片…","Delete",[this]{trash(false);});
    add(edit,"保留快捷键…","",[this]{
        QStringList keys;for(char c='A';c<='Z';++c)if(!QString("ZFILS").contains(QChar(c)))keys<<QString(QChar(c));
        bool ok=false;auto key=QInputDialog::getItem(this,"保留快捷键","选择一个字母，空格键始终可用",keys,
            std::max(0,int(keys.indexOf(QSettings().value("keepKey","Q").toString()))),false,&ok);
        if(ok)shortcut(key);});
    auto dev=menuBar()->addMenu("显影");
    useGPU=toggle(dev,"优先使用 NVIDIA CUDA","","gpu",true,[this](bool on){options.cuda=on;request();});
#if !RAWLENS_CUDA
    {QSignalBlocker block(useGPU);useGPU->setChecked(false);}options.cuda=false;useGPU->setEnabled(false);useGPU->setText("CUDA 未编入此版本");
#endif
    useWic=toggle(dev,"优先使用 Windows RAW 解码器","","wic",false,[this](bool){request();});
    add(dev,"切换捕获锐化","",[this]{sharp->setValue(sharp->value()?0:lastSharp);});
    add(dev,"锁定 / 释放场景增益","",[this]{gain();});
    auto help=menuBar()->addMenu("帮助");
    add(help,"选片快捷键","F1",[this]{QMessageBox::information(this,"快速上手",
        "拖入文件夹，点缩略图进入单张，点文件名选择。左上圆圈切换保留。\n\n"
        "1–5 评星，0 清星，空格保留，Ctrl+E 拷贝已保留照片。\n"
        "方向键或胶片条滚轮翻图，主图滚轮缩放，Z 实际像素，F 适应窗口。\n"
        "I 信息栏，S 锐化，L 锁定增益，Ctrl+J 对焦点，Ctrl+2 切换网格。\n\n"
        "拷卡保留原片。需要带上本机星级时，使用「导出筛选结果及星级」。");});
    add(help,"检查更新…","",[this]{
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
}
void Window::shortcut(QString key){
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
    busy=true;cancel.store(0);stop->setEnabled(true);bar->setRange(0,0);bar->show();stop->show();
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
            refresh();done(msg);
        },Qt::QueuedConnection);
    });
}
void Window::open(QString path){
    if(busy||path.isEmpty())return;
    QFileInfo input(path);
    const bool one=input.isFile(); if(!input.exists()||input.canonicalFilePath().isEmpty()){warn("找不到文件，请检查磁盘。");return;}
    preferred=one?input.canonicalFilePath():QString();
    previous=one?QString():valid()&&input.canonicalFilePath()==folder?current().path:QString();
    folder=one?input.canonicalPath():input.canonicalFilePath();
    if(folder.isEmpty()){warn("没有找到照片文件夹。");return;}
    jobs.clear();hist->data.reset();frame.reset();canvas->display({});dirty=false;complete=false;
    options.lockedGain=0;lockGain->setText("锁定增益");stack->setCurrentWidget(gallery);statusBar()->show();
    cursor=-1;album.reset({});album.photos.clear();format->setCurrentIndex(0);filter->setCurrentIndex(0);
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
    },[this](QString error){
        complete=error.isEmpty()&&!cancel.load();
        if(complete&&album.rowCount()){
            QSettings s;auto recent=s.value("folders").toStringList();
            recent.removeAll(folder);recent.prepend(folder);s.setValue("folders",recent.mid(0,8));
        }
        if(complete)note(album.rowCount()?QString("已读取 %1 张照片").arg(album.rowCount()):QString("当前目录没有可识别的照片"));
        else note(cancel.load()?"已取消扫描。按 F5 重新读取后可操作文件。":error);
        auto target=preferred.isEmpty()?previous:preferred;
        if(!target.isEmpty()&&!single()){
            int r=0;for(;r<album.rowCount();++r)if(album.at(r).path==target || album.at(r).jpeg==target)break;
            if(r<album.rowCount()){if(!preferred.isEmpty())view(r);else pick(r);}
            else if(!preferred.isEmpty())note("此文件无法作为照片打开");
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
    album.reset(std::move(rows));dirty=false;
    if(album.rowCount())pick(qMax(0,row));else {cursor=-1;refresh();}
}
void Window::pick(int r){
    if(r<0||r>=album.rowCount())return;
    cursor=r;auto s=single()?film:grid;
    auto idx=album.index(r);s->setCurrentIndex(idx);
    s->scrollTo(idx,single()?QAbstractItemView::PositionAtCenter:QAbstractItemView::EnsureVisible);refresh();
}
void Window::showGrid(){
    if(!single())return;
    jobs.leave();stack->setCurrentWidget(gallery);grid->setFocus();frame.reset();hist->data.reset();canvas->display({});
    if(dirty)refilter();else pick(cursor);
}
void Window::view(int r){
    if(r<0||r>=album.rowCount())return;
    bool advance=single();if(advance && cursor==r)return;
    direction=r<cursor?-1:1;stack->setCurrentWidget(viewer);
    frame.reset();hist->data.reset();hist->update();engine->clear();detail->clear();pick(r);film->setFocus();
    auto im=jobs.thumb(current(),1728);if(im.isNull())im=jobs.thumb(current());
    canvas->display(im,{},true);request(advance?45:0);
}
void Window::step(int by){
    if(valid())view(qBound(0,cursor+by,album.rowCount()-1));
}
void Window::request(int delay){
    if(!single()||!valid())return;
    QList<Photo> next;
    for(int d:{direction,-direction})if(cursor+d>=0 && cursor+d<album.rowCount())next<<album.at(cursor+d);
    canvas->message=frame?"正在更新显影…":"预览  ·  正在读取全尺寸…";canvas->update();
    jobs.select(current(),next,options,useWic->isChecked(),delay);
}
void Window::display(Display result,bool cached){
    frame=std::move(result);hist->data=frame;hist->update();
    if(!frame){
        canvas->message="仅预览  ·  未能显影，请检查格式、文件或 Windows RAW 扩展";canvas->update();
        engine->setText("全尺寸图像不可用");refresh();return;
    }
    canvas->message={};canvas->display(frame->image,frame->focus);
    QString size=QString("%1 × %2     %3 MB").arg(frame->image.width()).arg(frame->image.height()).arg(current().bytes/1048576.,0,'f',1);
    detail->setText(size+"\n"+frame->details);
    QString line=frame->decoder;
    if(frame->raw)line+="\n"+(frame->cuda?QString("CUDA  "):QString("CPU  "))+frame->device;
    line+=cached?"\n命中缓存":QString("\n全尺寸 %1 ms").arg(frame->decodeMs,0,'f',1);
    if(!cached && frame->unpackMs>0)line+=QString("   解包 %1 ms").arg(frame->unpackMs,0,'f',1);
    engine->setText(line);engine->setToolTip(frame->note);refresh();
}
void Window::refresh(){
    const bool active=valid()&&!busy&&complete;
    save->setEnabled(!busy&&complete&&!album.photos.isEmpty());
    remove->setEnabled(active&&canTrash(current()));
    clean->setEnabled(active&&filter->currentIndex()==0);
    clean->setText(valid()&&!current().raw?"清理未保留图片…":"清理未保留 RAW…");
    if(!single()){
        if(!busy){
            int kept=0;for(const auto& p:std::as_const(album.photos))kept+=p.kept;
            summary->setText(QString("%1 / %2 张    ·    已保留 %3").arg(album.rowCount()).arg(album.photos.size()).arg(kept));
        }
        return;
    }
    if(!valid())return;
    const auto& p=current();
    file->setText(shortName(p.name,25)+(p.locked?"  ·  已锁":"")+(p.jpeg.isEmpty()?"":"  ·  JPG+RAW"));
    file->setToolTip(p.path);counter->setText(QString("%1 / %2").arg(cursor+1).arg(album.rowCount()));
    keepButton->setText(p.kept?"✓  已保留":"保留图片");keepButton->setEnabled(active);
    int n=0;for(auto star:stars){
        star->setEnabled(active);star->setStyleSheet(++n<=p.rating?"color:#ffcd6f":"color:#68727e");
    }
    bool raw=frame&&frame->raw;
    ev->setEnabled(raw);sharp->setEnabled(raw);luma->setEnabled(raw);chroma->setEnabled(raw);lockGain->setEnabled(raw||options.lockedGain>0);
}
void Window::mark(int row,int value){
    if(busy||!complete||row<0||row>=album.rowCount())return;
    auto& p=album.photos[album.rows[row]];QString error;
    bool ok=value==-2?setKept(p,!p.kept,error):setRating(p,p.rating==value?0:value,error);
    if(!ok){warn(error);return;}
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
    lockGain->setText(options.lockedGain>0?"释放增益":"锁定增益");request();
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
    if(event->type()!=QEvent::KeyPress)return QMainWindow::eventFilter(o,event);
    auto k=static_cast<QKeyEvent*>(event);auto key=k->key();
    if(k->modifiers()&(Qt::ControlModifier|Qt::AltModifier|Qt::MetaModifier))return false;
    if(key==Qt::Key_Return||key==Qt::Key_Enter||key==Qt::Key_Escape){if(single())showGrid();else view(cursor);return true;}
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
    if(!testWindowsReleases())return 14;
    const auto installed=stableVersion(RL_APP_VERSION);
    const auto stable=stableVersion("v" RL_APP_VERSION);
    const QVersionNumber next(installed.majorVersion()+1,0,0);
    if(installed.isNull() || stable!=installed || !stableVersion("v" RL_APP_VERSION "-preview.1").isNull()
       || !offersUpdate(stable,installed,true) || offersUpdate(stable,installed,false)
       || !offersUpdate(next,installed,false) || offersUpdate(installed,next,true))return 13;
    QTemporaryDir data;
    if(!data.isValid())return 2;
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
    QImage scene(resource("Sunrise.png"));
    if(scene.isNull()||!shot("home"))return 3;
    for(int i=0;i<9;++i){
        QImage im=i%2?QImage(resource("Afterglow.png")):scene;
        if(!im.save(data.filePath(QString("DSC0000%1.jpg").arg(i))))return 4;
    }
    open(data.path());
    if(!wait([&]{return !busy;})||!complete||album.rowCount()!=9)return 5;
    mark(1,4);mark(1,-2);mark(2,3);mark(5,5);
    filter->setCurrentIndex(4);if(album.rowCount()!=2)return 6;
    filter->setCurrentIndex(1);if(album.rowCount()!=1||!current().kept||current().rating!=4)return 7;
    filter->setCurrentIndex(0);if(!wait([&]{return !jobs.thumb(current()).isNull();})||!shot("grid"))return 8;
    if(grid->visualRect(album.index(4)).top()!=grid->visualRect(album.index(0)).top() && grid->width()>1210)return 12;
    view(1);step(1);step(1);step(-1);
    if(!wait([&]{return bool(frame);})||cursor!=2||frame->image.size()!=scene.size())return 9;
    canvas->actual();canvas->reset();
    if(!shot("single"))return 10;
    showGrid();open(data.filePath("DSC00001.jpg"));
    if(!wait([&]{return !busy&&single()&&frame;})||cursor!=1||!current().kept||current().rating!=4)return 11;
    return 0;
}
}
