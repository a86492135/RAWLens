// SPDX-License-Identifier: GPL-3.0-only
#include "Window.h"
#include "AppVersion.h"
int main(int argc,char** argv){
    QApplication app(argc,argv);
    auto args=app.arguments();
    const bool test=args.value(1)=="--self-test";
    std::unique_ptr<QTemporaryDir> temp;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    if(test){
        temp=std::make_unique<QTemporaryDir>();if(!temp->isValid())return 1;
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp->path());
        QSettings::setPath(QSettings::IniFormat,QSettings::SystemScope,temp->path());
    }
    app.setOrganizationName("RawLens");app.setApplicationName("RawLens");app.setApplicationVersion(RL_DISPLAY_VERSION);
    app.setStyle("Fusion");
    QFont font=app.font();
#ifdef Q_OS_WIN
    font.setFamily("Microsoft YaHei UI");
#else
    font.setFamily("PingFang SC");
#endif
    font.setPixelSize(13);app.setFont(font);
    QPalette pal;
    pal.setColor(QPalette::Window,QColor("#101319"));pal.setColor(QPalette::WindowText,Qt::white);
    pal.setColor(QPalette::Base,QColor("#101319"));pal.setColor(QPalette::Text,Qt::white);
    pal.setColor(QPalette::Button,QColor("#282d34"));pal.setColor(QPalette::ButtonText,Qt::white);
    pal.setColor(QPalette::Highlight,QColor("#1f78f7"));pal.setColor(QPalette::HighlightedText,Qt::white);
    app.setPalette(pal);
    app.setStyleSheet(R"(
        QStatusBar { background:#191d27; color:#c9d3e6; }
        QStatusBar::item { border:0; }
        QMenu { padding:6px; background:#22262e; border:1px solid #414753; }
        QMenu::item { padding:7px 24px; border-radius:5px; }
        QMenu::item:selected { background:#1f78f7; }
        QMenu::separator { height:1px; background:#414753; margin:4px 7px; }
        QToolTip { background:#252a32; color:white; padding:6px; }
        QPushButton,QComboBox,QDoubleSpinBox { border:1px solid transparent; padding:4px 10px; border-radius:7px; background:#292c32; }
        QPushButton:hover,QComboBox:hover { background:#3b4048; }
        QPushButton:pressed { background:#12171d; }
        QPushButton:disabled { color:#7f8691; }
        QPushButton#tool,QPushButton#star,QPushButton#rateMenu,QPushButton#gain { padding:0; background:transparent; border:none; }
        QPushButton#tool:checked { background:rgba(255,150,30,34); }
        QPushButton#tool:hover,QPushButton#rateMenu:hover,QPushButton#star:hover,QPushButton#gain:hover { background:rgba(255,255,255,24); }
        QPushButton#tool:pressed,QPushButton#star:pressed { background:rgba(255,255,255,44); }
        QPushButton#tool::menu-indicator,QPushButton#rateMenu::menu-indicator { width:0; height:0; }
        QPushButton#single,QPushButton#grid { padding:0; border-radius:13px; background:#1f78f7; font-size:12px; font-weight:500; }
        QPushButton#grid { background:#282b30; }
        QPushButton#single:hover,QPushButton#grid:hover { background:#3986f7; }
        QPushButton#single:disabled { background:#253c60; }
        QPushButton#drive { background:#4de8c4; color:#101319; font-weight:600; font-size:12px; border-radius:14px; padding:0 12px; }
        QPushButton#drive:hover { background:#80f1d6; }
        QPushButton#drive:disabled { background:#16302f; border:1px solid #275e53; color:#49bfa6; }
        QPushButton#size { padding:0; background:transparent; font-size:12px; border-radius:5px; }
        QPushButton#size:hover { background:#383c43; }
        QPushButton#size:checked { background:#53575d; color:white; }
        QPushButton#arrow { background:rgba(0,0,0,122); border:1px solid rgba(255,255,255,56); padding:0; border-radius:17px; }
        QPushButton#arrow:hover { background:rgba(0,0,0,189);border-color:rgba(255,255,255,122); }
        QPushButton#zoom { background:#1a1e24; font-size:12px; font-weight:600; border:1px solid #464a51; padding:0; border-radius:12px; }
        QPushButton#zoom:hover { background:#303641; }
        QPushButton#danger { color:white; background:#ee423f; padding:5px 12px; font-weight:500; border-radius:13px; }
        QPushButton#danger:hover { background:#ff615e; }
        QPushButton#danger:disabled { color:#ee8281; background:#3a2428; }
        QPushButton#keep { color:white; background:#1f78f7; padding:0; font-size:14px; font-weight:600; border-radius:20px; }
        QPushButton#keep:hover { background:#3988ff; }
        QPushButton#keep[kept="true"] { background:#087366; }
        QPushButton#keep[kept="true"]:hover { background:#0c8b78; }
        QPushButton#keep:disabled { background:#324462; color:#afbcd0; }
        QPushButton#rateMenu { font-size:11px; }
        QPushButton#ps,QPushButton#lr { font-size:13px; font-weight:700; border-radius:6px; padding:0; background:#001c3b; color:#40c2ff; border:1px solid #325472; }
        QPushButton#ps:hover,QPushButton#lr:hover { background:#003962; }
        QPushButton#gain { text-align:left; padding-left:1px; padding-right:1px; }
        QPushButton#toggle { border-radius:9px; padding:0; background:#545968; color:#fff; }
        QPushButton#toggle:checked { background:#31c8ae; }
        QComboBox { padding:3px 9px; background:#23262b; font-size:12px; border-radius:6px; }
        QComboBox QAbstractItemView { background:#252a32; padding:5px; }
        QDoubleSpinBox { background:rgba(0,0,0,45); border:1px solid rgba(255,255,255,48); }
        QDoubleSpinBox:focus { border-color:#2982ff; }
        QSlider::groove:horizontal { height:4px; border-radius:2px; background:#565b68; }
        QSlider::sub-page:horizontal { background:#54d7bf; border-radius:2px; }
        QSlider::handle:horizontal { width:13px; margin:-5px 0; border-radius:6px; background:white; }
        QScrollBar:vertical { width:8px; background:transparent; }
        QScrollBar::handle:vertical { min-height:28px; border-radius:4px; background:rgba(255,255,255,55); }
        QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical { height:0; }
        QScrollBar::add-page:vertical,QScrollBar::sub-page:vertical { background:transparent; }
    )");
    lens::Window w;
    w.show();
    if(test)return w.selfTest(args.value(2));
    if(args.size()>1)w.open(args.at(1));
    return app.exec();
}
