// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Views.h"
namespace lens {
class Window final:public QMainWindow {
    Album album;
    Jobs jobs;
    QThreadPool files;
    std::atomic<int> cancel{0};
    QString folder,previous,preferred;
    int cursor=-1,direction=1,lastSharp=65;
    bool busy=false,dirty=false,complete=false;
    Display frame;
    alder::Options options;
    QStackedWidget* stack=new QStackedWidget;
    Home* home=new Home;
    QWidget *gallery=new QWidget,*viewer=new QWidget;
    Strip *grid=new Strip(album,jobs,false),*film=new Strip(album,jobs,true);
    Canvas* canvas=new Canvas;
    QScrollArea* panel=new QScrollArea;
    Histogram* hist=new Histogram;
    QComboBox *format=new QComboBox,*filter=new QComboBox;
    QCheckBox *merge=new QCheckBox("JPG+RAW"),*luma=new QCheckBox("亮度降噪"),*chroma=new QCheckBox("彩噪抑制");
    QDoubleSpinBox* ev=new QDoubleSpinBox;
    QSlider* sharp=new QSlider(Qt::Horizontal);
    QLabel *counter=new QLabel,*file=new QLabel,*summary=new QLabel,*detail=new QLabel,*engine=new QLabel,*zoom=new QLabel,*amount=new QLabel;
    QPushButton *save,*remove,*clean,*keepButton,*lockGain;
    QList<QPushButton*> stars;
    QAction *useWic,*useGPU,*focus,*info;
    QProgressBar *bar=new QProgressBar;
    QPushButton *stop=new QPushButton("取消");
    QShortcut *custom=nullptr;
    bool single()const{return stack->currentWidget()==viewer;}
    bool valid() const{return cursor>=0 && cursor<album.rowCount();}
    Photo& current(){return album.photos[album.rows[cursor]];}
    void choose(bool image=false,QString start={});
    void disks();
    void buildGrid();
    void buildViewer();
    void menu();
    void refilter();
    bool matches(const Photo& p)const;
    void showGrid();
    void pick(int row);
    void view(int row);
    void request(int delay=0);
    void display(Display frame,bool cached);
    void refresh();
    void mark(int row,int value);
    void step(int by);
    void gain();
    void shortcut(QString text);
    void adobe(bool lightroom);
    void reveal();
    void copy(bool filtered=false,bool ratings=false);
    void trash(bool bulk);
    void tool(std::function<QString(Progress)> work,std::function<void(QString)> done);
    void note(QString text){statusBar()->showMessage(text,5500);}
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
