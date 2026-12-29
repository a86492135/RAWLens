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
    font.setPixelSize(14);app.setFont(font);
    QPalette pal;
    pal.setColor(QPalette::Window,QColor("#13161b"));pal.setColor(QPalette::WindowText,Qt::white);
    pal.setColor(QPalette::Base,QColor("#15181e"));pal.setColor(QPalette::Text,Qt::white);
    pal.setColor(QPalette::Button,QColor("#282d34"));pal.setColor(QPalette::ButtonText,Qt::white);
    pal.setColor(QPalette::Highlight,QColor("#207667"));pal.setColor(QPalette::HighlightedText,Qt::white);
    app.setPalette(pal);
    app.setStyleSheet(R"(
        QMenuBar,QStatusBar { background:#101216; color:#acb6c3; }
        QMenuBar::item { padding:6px 13px; }
        QMenuBar::item:selected, QMenu::item:selected { background:#33514e; }
        QMenu { padding:6px; background:#22262e; border:1px solid #414753; }
        QMenu::item { padding:7px 24px; }
        QToolTip { background:#252a32; color:white; padding:6px; }
        QPushButton,QComboBox,QDoubleSpinBox { border:1px solid #353b44; padding:7px 12px; border-radius:8px; background:#252931; }
        QPushButton:hover,QComboBox:hover { background:#353c45; }
        QPushButton:pressed { background:#12171d; }
        QPushButton#primary { background:#94eed8; color:#0d302e; font-weight:600; border-color:transparent; padding-left:21px; padding-right:21px; }
        QPushButton#primary:hover { background:#bcf9e9; }
        QPushButton#danger { color:#ff9398; background:#361f26; border-color:#502b33; }
        QPushButton#danger:hover { background:#532c35; }
        QPushButton#star { border:none; background:transparent; padding:2px; font-size:22px; }
        QPushButton:disabled,QPushButton#primary:disabled,QPushButton#danger:disabled { color:#77808c; background:#1c2128; border-color:#272c32; }
        QComboBox { padding-right:24px; }
        QComboBox QAbstractItemView { padding:5px; }
        QScrollArea,QListView { background:#13161b; }
        QWidget#panel { background:#1c2026; border-radius:11px; }
        QSlider::groove:horizontal { height:4px; border-radius:2px; background:#414954; }
        QSlider::sub-page:horizontal { background:#8de3ce; border-radius:2px; }
        QSlider::handle:horizontal { width:14px; margin:-5px 0; border-radius:7px; background:#e1f9f4; }
    )");
    lens::Window w;
    w.show();
    if(test)return w.selfTest(args.value(2));
    if(args.size()>1)w.open(args.at(1));
    return app.exec();
}
