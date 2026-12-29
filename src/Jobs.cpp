// SPDX-License-Identifier: GPL-3.0-only
#include "Jobs.h"
#include <QSysInfo>
#include <QThread>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
namespace lens {
static QString sourceKey(const Photo& p) {
    return p.path + "|" + QString::number(p.bytes) + "|" + QString::number(p.modified);
}
static QString developmentKey(const Photo& p,const alder::Options& a,bool system) {
    return sourceKey(p)+QString("|%1:%2:%3:%4:%5:%6:%7").arg(a.exposureEV,0,'f',2)
        .arg(a.sharpenAmount).arg(a.luma).arg(a.chroma).arg(a.cuda).arg(a.lockedGain,0,'g',9).arg(system);
}
static bool spareMemory() {
#ifdef Q_OS_WIN
    MEMORYSTATUSEX state{};state.dwLength=sizeof(state);
    return GlobalMemoryStatusEx(&state) && state.ullAvailPhys>2600ull*1024*1024;
#else
    return true;
#endif
}
Jobs::Jobs() {
    previewPool.setMaxThreadCount(qBound(2,QThread::idealThreadCount()/3,4));
    renderPool.setMaxThreadCount(1);
    debounce.setSingleShot(true);
    connect(&debounce,&QTimer::timeout,this,[this]{next();});
}
Jobs::~Jobs(){clear();renderPool.waitForDone();previewPool.waitForDone();}
void Jobs::leave(){
    if(working) working->stop->store(1);
    wanted.clear();shown.clear();currentLarge.clear();plan.clear();debounce.stop();
}
void Jobs::clear(){
    leave();++generation;
    small.clear();waiting.clear();invalid.clear();
    images.clear();developed.clear();
    renderPool.start([this]{sensor={};});
}
QImage Jobs::thumb(const Photo& p,int edge) {
    QString id=sourceKey(p)+"|"+p.jpeg+"|"+QString::number(edge);
    if(auto im=images.object(id)) return *im;
    if(waiting.contains(id) || invalid.contains(id)) return {};
    waiting.insert(id);
    if(small.size()>=90) {waiting.remove(small.front().id);small.pop_front();}
    small.push_back({p,edge,id});
    pump();
    return {};
}
void Jobs::pump() {
    while(!small.empty() && active<previewPool.maxThreadCount()) {
        Small s=std::move(small.back());small.pop_back();
        ++active;
        previewPool.start([this,s,gen=generation] {
            QImage image=preview(s.photo,s.edge);
            QMetaObject::invokeMethod(this,[this,gen,s,image]{
                --active;
                if(gen==generation) {
                    waiting.remove(s.id);
                    if(image.isNull())invalid.insert(s.id);
                    else images.insert(s.id,new QImage(image),int(image.sizeInBytes()/1024)+1);
                    if(changed)changed(s.photo.path,s.edge);
                }
                pump();
            },Qt::QueuedConnection);
        });
    }
}
void Jobs::select(const Photo& p,const QList<Photo>& neighbors,alder::Options options,bool system,int delay){
    wanted=developmentKey(p,options,system);
    shown.clear();debounce.stop();plan.clear();
    if(!spareMemory())developed.clear();
    auto enqueue=[&](const Photo& row){
        auto id=developmentKey(row,options,system);
        plan.push_back({id,row,options,system,std::make_shared<std::atomic<int>>(0)});
    };
    if(working && working->id!=wanted) working->stop->store(1);
    if(!working || working->stop->load() || working->id!=wanted) enqueue(p);
    int index=0;
    for(const auto& neighbor:neighbors) {
        if(index++==0) thumb(neighbor,1728);
        if(!spareMemory() || (slow.isValid() && slow.elapsed()<2200)) break;
        if(!developed.contains(developmentKey(neighbor,options,system))) enqueue(neighbor);
    }
    if(delay>0 && !developed.contains(wanted))debounce.start(delay);
    else next();
}
void Jobs::next(){
    if(working || debounce.isActive() || plan.empty())return;
    if(plan.front().id!=wanted && (!spareMemory() || (slow.isValid()&&slow.elapsed()<2200))) {plan.clear();return;}
    working=std::make_shared<Work>(std::move(plan.front()));plan.pop_front();
    auto task=working;
    Display hit;
    if(auto entry=developed.object(task->id))hit=*entry;
    renderPool.start([this,task,hit] {
        Display frame;
        if(!task->stop->load()) {
            if(hit) {if(currentFile(task->p)) frame=hit;}
            else {
                auto settings=task->options;settings.cancel=task->stop.get();
                frame=render(task->p,settings,task->system,sensor);
            }
        }
        QMetaObject::invokeMethod(this,[this,task,frame,cached=!!hit]{
            working.reset();
            if(!task->stop->load()) {
                if(frame && !cached) {
                    if(frame->decodeMs>100) slow.restart();
                    if(spareMemory()) developed.insert(task->id,new Display(frame),int(frame->image.sizeInBytes()/1024)+1);
                }
                if(task->id==wanted && ready) {shown=task->id;ready(frame,cached);}
            }
            next();
        },Qt::QueuedConnection);
    });
}
}
