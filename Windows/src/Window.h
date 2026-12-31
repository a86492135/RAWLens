// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Views.h"
namespace lens {
class Window final:public QMainWindow {
    Album album;
    Jobs jobs;
    QThreadPool files,volumes;
    std::atomic<int> cancel{0};
    QString folder,previous,preferred;
    int cursor=-1,direction=1,lastSharp=65;
    int keptTotal=0,keptScope=0,cleanableRaw=0,cleanableOther=0;
    bool busy=false,dirty=false,complete=false;
    Display frame;
    alder::Options options;
    QStackedWidget* stack=new QStackedWidget;
    Home* home=new Home;
    QWidget *gallery=new QWidget,*viewer=new QWidget,*top=new QWidget;
    QWidget *gridTools=new QWidget,*singleTools=new QWidget,*gridHeading=new QWidget,*singleHeading=new QWidget;
    Strip *grid=new Strip(album,jobs,false),*film=new Strip(album,jobs,true);
    Canvas* canvas=new Canvas;
    QWidget *panel=nullptr,*filmBar=nullptr,*controls=new QWidget,*compact=new QWidget,*footer=new QWidget;
    QBoxLayout *controlRow=nullptr;
    QWidget *focusChip=new QWidget(canvas),*rawTools=new QWidget,*timings=new QWidget;
    QScrollArea* scroll=new QScrollArea;
    Histogram* hist=new Histogram;
    QComboBox *format=new QComboBox,*filter=new QComboBox;
    QDoubleSpinBox* ev=new QDoubleSpinBox;
    QSlider* sharp=new QSlider(Qt::Horizontal);
    QLabel *counter,*file,*summary,*detail,*engine,*amount,*focusStatus,*folderName,*folderCount,*gridFile;
    QLabel *filmFilter,*filmCount,*filmKept,*typeBadge,*encodingBadge,*engineBadge,*sizeBadge,*bitsBadge,*timing,*rawCost;
    QLabel *gainValue,*gainState;
    QLabel *focal,*aperture,*shutter,*iso,*emptyGrid=new QLabel(grid->viewport());
    QList<QLabel*> metadata;
    QList<QPushButton*> stars;
    QPushButton *save,*remove,*clean,*keepButton,*lockGain,*toggleSharp,*zoom,*more,*showSingle;
    QPushButton *ratingMenu,*sendPS,*sendLR,*copyButton,*revealButton,*afButton,*infoButton;
    QPushButton *previousButton,*nextButton,*focusZoom,*minusEV,*plusEV;
    QLabel* keepKey;
    QMenu *appMenu=new QMenu(this),*settings=nullptr,*ratings=nullptr;
    QAction *useWic,*useGPU,*focus,*info,*merge,*luma,*chroma,*prefetch,*showHistogram,*restoreRating;
    QProgressBar *bar=new QProgressBar;
    QPushButton *stop=new QPushButton("取消");
    QShortcut *custom=nullptr;
    bool single()const{return stack->currentWidget()==viewer;}
    bool valid() const{return cursor>=0 && cursor<album.rowCount();}
    Photo& current(){return album.photos[album.rows[cursor]];}
    void choose(bool image=false,QString start={});
    void disks();
    void buildTop();
    void buildGrid();
    void buildViewer();
    void buildInspector();
    void buildActions();
    void setInfo(bool on);
    void showHome();
    void menu();
    void switchPage(QWidget* page);
    void refilter();
    void recount();
    bool matches(const Photo& p)const;
    void showGrid();
    void pick(int row);
    void view(int row);
    void request(int delay=0);
    void display(Display frame,bool cached);
    void refresh();
    void refreshDetails(bool cached);
    void mark(int row,int value);
    void step(int by);
    void gain();
    void shortcut(QString text);
    void adobe(bool lightroom);
    void reveal();
    void copy(bool filtered=false,bool ratings=false);
    void trash(bool bulk);
    void tool(std::function<QString(Progress)> work,std::function<void(QString)> done);
    void note(QString text);
    void warn(const QString& text);
    void dropEvent(QDropEvent*) override;
    void dragEnterEvent(QDragEnterEvent*) override;
    void closeEvent(QCloseEvent*) override;
    bool eventFilter(QObject*,QEvent*) override;
public:
    Window();
    ~Window() override;
    void open(QString path);
    int selfTest(const QString& output);
};
}
