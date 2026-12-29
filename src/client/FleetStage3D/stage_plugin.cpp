#include "stage_frame.h"
#include "hall_renderer.h"
#include "dial_renderer.h"
#include <QQuickFramebufferObject>
#include <QQuickOpenGLUtils>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions_3_3_Core>
#include <QOpenGLShaderProgram>
#include <QQmlExtensionPlugin>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QDateTime>
#include <QtQml/qqml.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace {
struct StageState {
    StageFrame frame;
    float blend{};
    int quality{};
    bool changing{}, standalone{}, throttled{};
};
void setCamera(StageFrame &s, const QVariantList &cam, float aspect, float shift, bool dial)
{
    const QVector3D target(cam[0].toFloat(),cam[1].toFloat(),cam[2].toFloat());
    const float dist = s.distance = std::exp(cam[3].toFloat());
    const float az = s.azimuth = cam[4].toFloat();
    const float el = s.elevation = cam[5].toFloat();
    s.fov=cam[6].toFloat();
    s.dof=cam[7].toFloat();
    const float ca=std::cos(az),sa=std::sin(az),ce=std::cos(el),se=std::sin(el);
    const QVector3D x(ca,0,-sa), y(-se*sa,ce,-se*ca), z(sa*ce,se,ca*ce);
    s.eye=target+dist*z;
    s.view.setRow(0,QVector4D(x,-QVector3D::dotProduct(x,s.eye)));
    s.view.setRow(1,QVector4D(y,-QVector3D::dotProduct(y,s.eye)));
    s.view.setRow(2,QVector4D(z,-QVector3D::dotProduct(z,s.eye)));
    s.inverseView=s.view.inverted();
    const float n=dial?std::max(.08f,.03f*dist):std::max(.05f,.02f*dist);
    const float f=dist+(dial?75:60), t=std::tan(.5f*s.fov);
    s.projection=QMatrix4x4(1/(aspect*t),0,-shift,0, 0,1/t,0,0,
                            0,0,(f+n)/(n-f),2*f*n/(n-f), 0,0,-1,0);
    s.vp=s.projection*s.view;
}
void loadPreview(StageFrame &s)
{
    QFile file(":/stage/preview.json");
    if(!file.open(QIODevice::ReadOnly)) return;
    const auto obj=QJsonDocument::fromJson(file.readAll()).object();
    const auto devices=obj["machines"].toArray();
    const auto raster=obj["raster"].toArray(), finishes=obj["finishes"].toArray();
    if(devices.size()!=100 || raster.size()!=14400 || finishes.size()!=14400) return;
    for(int i=0;i<100;i++){
        const auto d=devices[i].toArray();
        s.devices[i].model=d[0].toInt(-1);
        s.devices[i].color=QVector3D(d[1].toDouble(),d[2].toDouble(),d[3].toDouble());
    }
    for(int i=0;i<14400;i++){
        s.raster[i]=raster[i].toInt();
        s.finishes[i]=finishes[i].toInt();
    }
    for(const auto &row : obj["hours"].toArray()){
        const auto a=row.toArray();
        const int hr=QDateTime::fromMSecsSinceEpoch(a[0].toInteger()).time().hour();
        if(hr>=0 && hr<24) s.completed[hr]=a[1].toInt();
    }
}
}

class StageSurface : public QQuickFramebufferObject {
    Q_OBJECT
public:
    StageState state;
    StageSurface() {setMirrorVertically(true);}
    Renderer *createRenderer() const override;
    // The QML ListModel stays on the GUI thread. Copy it only on telemetry changes.
    Q_INVOKABLE void devices(const QVariantList &rows,int revision,bool preview) {
        auto &s=state.frame;
        if(rows.size()!=100)return;
        if(preview && !s.preview)loadPreview(s);
        s.preview=preview;
        s.revision=revision;
        for(int i=0;i<100;++i){
            auto &d=s.devices[i];
            const auto a=rows[i].toList();
            if(a.size()!=11)continue;
            d.state=a[0].toInt(); d.fault=a[1].toInt(); d.unacked=a[2].toInt(); d.severity=a[3].toInt();
            d.offline=a[4].toBool(); d.stale=a[5].toBool();
            d.progress=std::clamp(a[6].toFloat(),0.f,1.f);
            d.fan=a[7].toFloat(); d.filament=a[8].toFloat(); d.hotend=a[9].toFloat(); d.bed=a[10].toFloat();
            if(!preview)d.model=-1; // The public contract has no part geometry.
        }
        update();
    }
    Q_INVOKABLE void occlusion(const QVariantList &hidden) {
        for(auto &d:state.frame.devices)d.hidden=false;
        for(const auto &id:hidden)if(id.toInt()>=1&&id.toInt()<=100)
            state.frame.devices[id.toInt()-1].hidden=true;
    }
    Q_INVOKABLE void present(const QVariantList &cam, const QVariantMap &c) {
        if(cam.size()!=8||width()<1||height()<1)return;
        auto &s=state.frame;
        state.blend=c.value("blend").toFloat();
        state.quality=c.value("quality").toInt();
        state.changing=c.value("changing").toBool();
        state.standalone=c.value("standalone").toBool();
        state.throttled=c.value("throttled").toBool();
        setCamera(s,cam,width()/height(),c.value("shift").toFloat(),state.blend>=1);
        s.opening=std::clamp(c.value("opening",1.).toFloat(),0.f,1.f);
        s.k=c.value("k").toFloat(); s.morph=c.value("morph").toFloat();
        s.focus=c.value("focus").toInt(); s.selected=c.value("selected").toInt();
        s.hovered=c.value("hovered").toInt(); s.doorId=c.value("doorId").toInt();
        s.door=c.value("door").toFloat(); s.spoolId=c.value("spoolId").toInt();
        s.spool=c.value("spool").toFloat(); s.bedId=c.value("bedId").toInt();
        s.bedSerial=c.value("bedSerial").toInt(); s.now=c.value("now").toDouble();
        s.animated=c.value("animated").toBool(); s.towerCol=c.value("col",-1).toInt();
        s.towerRow=c.value("row",-1).toInt(); s.pinned=c.value("pinned").toBool();
        update();
    }
signals:
    void frameReady(const QString &renderer, int tier);
    void measured(int fps, int tier, double scale);
    void unavailable(const QString &reason);
};
class StagePainter final : public QQuickFramebufferObject::Renderer, protected QOpenGLFunctions_3_3_Core {
    StageState state_;
    StageSurface *owner_=nullptr;
    std::unique_ptr<HallRenderer> hall_;
    std::unique_ptr<DialRenderer> dial_;
    QOpenGLShaderProgram mix_;
    GLuint vao_{}, tex_[2]{}, fbo_[2]{};
    QSize scratch_, msaaSize_;
    GLuint msaa_{}, color_{}, depth_{};
    QMatrix4x4 handoffView_;
    float handoffK_{-1};
    int handoffRevision_{-1};
    bool mixing_{};
    // The HDR passes are sequential. At 2400x1236, sharing this attachment
    // pair avoids a second 136 MiB allocation without reducing any samples.
    void configureMsaa(StageFrame &s) {
        if(s.tier!=3 || state_.standalone)return;
        if(!msaa_){
            glGenFramebuffers(1,&msaa_);
            glGenRenderbuffers(1,&color_);
            glGenRenderbuffers(1,&depth_);
        }
        if(msaaSize_!=s.size){
            glBindFramebuffer(GL_FRAMEBUFFER,msaa_);
            int samples=0;
            glGetIntegerv(GL_MAX_SAMPLES,&samples);
            auto configure=[&](GLuint buffer,GLenum format,GLenum attachment) {
                glBindRenderbuffer(GL_RENDERBUFFER,buffer);
                glRenderbufferStorageMultisample(GL_RENDERBUFFER,std::min(4,samples),format,s.size.width(),s.size.height());
                glFramebufferRenderbuffer(GL_FRAMEBUFFER,attachment,GL_RENDERBUFFER,buffer);
            };
            configure(color_,GL_RGBA16F,GL_COLOR_ATTACHMENT0);
            configure(depth_,GL_DEPTH_COMPONENT24,GL_DEPTH_ATTACHMENT);
            if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)
                throw std::runtime_error("Incomplete shared HDR framebuffer");
            msaaSize_=s.size;
        }
        s.sharedMsaa=msaa_;
    }
    QString gpu_;
    bool failed_{},ready_{},discrete_{};
    int autoTier_=1, frames_=0, slow_=0, fast_=0;
    float autoScale_=1, seconds_=0, ema_=0;
    QElapsedTimer timer_,period_;
    qint64 last_=0;
    void synchronize(QQuickFramebufferObject *item) override {
        owner_=static_cast<StageSurface *>(item);
        state_=owner_->state;
    }
    void createMix() {
        if(!mix_.addShaderFromSourceCode(QOpenGLShader::Vertex,R"(#version 330 core
out vec2 uv;
void main(){uv=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(uv*2.-1.,0.,1.);})")
          || !mix_.addShaderFromSourceCode(QOpenGLShader::Fragment,R"(#version 330 core
in vec2 uv;
out vec4 pixel;
uniform sampler2D hallTex,dialTex;
uniform float weight;
void main(){pixel=vec4(mix(texture(hallTex,uv).rgb,texture(dialTex,uv).rgb,weight),1.);})")
          || !mix_.link()) throw std::runtime_error(mix_.log().toStdString());
        glGenVertexArrays(1,&vao_);
        glGenFramebuffers(2,fbo_);
        glGenTextures(2,tex_);
    }
    void reserve(const QSize &sz) {
        if(scratch_==sz)return;
        glActiveTexture(GL_TEXTURE0);
        for(int i=0;i<2;++i){
            glBindTexture(GL_TEXTURE_2D,tex_[i]);
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,sz.width(),sz.height(),0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glBindFramebuffer(GL_FRAMEBUFFER,fbo_[i]);
            glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,tex_[i],0);
            if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)
                throw std::runtime_error("Incomplete scene handoff framebuffer");
        }
        scratch_=sz;
    }
    void composite(unsigned target, float w) {
        glDisable(GL_DEPTH_TEST);glDisable(GL_CULL_FACE);glDisable(GL_BLEND);glDisable(GL_SCISSOR_TEST);
        glBindFramebuffer(GL_FRAMEBUFFER,target);
        glViewport(0,0,scratch_.width(),scratch_.height());
        glBindVertexArray(vao_);
        mix_.bind();
        for(int i=0;i<2;i++){
            glActiveTexture(GL_TEXTURE0+i);glBindSampler(i,0);glBindTexture(GL_TEXTURE_2D,tex_[i]);
        }
        mix_.setUniformValue("hallTex",0); mix_.setUniformValue("dialTex",1);
        mix_.setUniformValue("weight",w);
        glDrawArrays(GL_TRIANGLES,0,3);
        mix_.release();
    }
    void setup() {
        gpu_=QString::fromLatin1(reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
        discrete_=gpu_.contains("NVIDIA",Qt::CaseInsensitive)||gpu_.contains("Radeon RX",Qt::CaseInsensitive)
            ||gpu_.contains("Arc A",Qt::CaseInsensitive);
        autoTier_=discrete_?3:1;
        qInfo().noquote()<<"GL_RENDERER="<<gpu_<<"GL_VERSION="<<reinterpret_cast<const char*>(glGetString(GL_VERSION));
        glPixelStorei(GL_UNPACK_ALIGNMENT,1);
        QString error;
        if(!state_.standalone){
            createMix();
            hall_=std::make_unique<HallRenderer>();
            if(!hall_->initialize(error))throw std::runtime_error(error.toStdString());
        }
        dial_=std::make_unique<DialRenderer>();
        if(!dial_->initialize(error))
            throw std::runtime_error(error.toStdString());
        timer_.start();
    }
    void pace(float ms) {
        if(state_.throttled||state_.quality||state_.changing||ms>125||ms<=0){slow_=fast_=0;return;}
        ema_=ema_==0?ms:std::lerp(ema_,ms,.06f);
        slow_=ema_>21 ? slow_+1:0;
        fast_=ema_<11.5f ? fast_+1:0;
        if(slow_>=60){
            if(autoTier_==3)autoTier_=2;
            else if(autoScale_>.75f)autoScale_-=.1f;
            else if(autoTier_>0){autoTier_--;autoScale_=.9f;}
        } else if(fast_>260) {
            if(autoScale_<.99f)autoScale_=std::min(1.f,autoScale_+.1f);
            else if(autoTier_<(discrete_?3:2))autoTier_++;
        } else return;
        slow_=fast_=0;ema_=0;
    }
    void draw() {
        if(!ready_)setup();
        auto &s=state_.frame;
        const qint64 tick=timer_.nsecsElapsed();
        const float delta=last_ ? (tick-last_)/1e9f : 0.f;
        last_=tick;
        pace(delta*1000);
        s.dt=std::min(delta,.07f);
        seconds_+=s.animated?s.dt:0.f;
        s.time=seconds_;
        s.tier=state_.quality?std::clamp(state_.quality-1,0,3):autoTier_;
        s.scale=state_.quality?1:autoScale_;
        s.size=framebufferObject()->size();
        configureMsaa(s);
        const GLuint qtTarget=framebufferObject()->handle();
        const float w=state_.blend;
        // The two scenes coexist only for a short dissolve at the shared top pose.
        // Warm both pipelines before the fixed-camera drawing is revealed.
        if(!state_.standalone && ((w>0 && w<1)||!ready_)){
            const bool dirty=!mixing_ || scratch_!=s.size || handoffK_!=s.k ||
                             handoffRevision_!=s.revision || handoffView_!=s.vp;
            reserve(s.size);
            // While the camera is locked overhead, retain the hall plate
            // unless the theme, telemetry, viewport or pose has changed.
            if(dirty)hall_->render(s,fbo_[0]);
            handoffK_=s.k;handoffRevision_=s.revision;handoffView_=s.vp;
            dial_->render(s,fbo_[1]);
            composite(qtTarget,w);
            mixing_=ready_;
        }else{
            mixing_=false;
            if(w>=1||state_.standalone)dial_->render(s,qtTarget);
            else hall_->render(s,qtTarget);
        }
        if(!ready_){
            const auto err=glGetError();
            if(err!=GL_NO_ERROR)throw std::runtime_error("OpenGL initialization error "+std::to_string(err));
            ready_=true;
            period_.start();
            qInfo()<<"Stage ready at"<<s.size<<"tier"<<s.tier;
            QMetaObject::invokeMethod(owner_,[item=owner_,gpu=gpu_,tier=s.tier]{emit item->frameReady(gpu,tier);},Qt::QueuedConnection);
        }else{
            ++frames_;
            if(period_.elapsed()>=1000){
                const int fps=qRound(1000.*frames_/period_.restart());
                frames_=0;
                QMetaObject::invokeMethod(owner_,[item=owner_,fps,tier=s.tier,scale=s.scale]{
                    emit item->measured(fps,tier,scale);
                },Qt::QueuedConnection);
            }
        }
    }
    void render() override {
        if(!failed_){
            const bool initialized=initializeOpenGLFunctions();
            try {
                if(!initialized) throw std::runtime_error("OpenGL 3.3 Core not available");
                glDisable(GL_SCISSOR_TEST); glDisable(GL_STENCIL_TEST);
                glDisable(GL_FRAMEBUFFER_SRGB); glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
                glPixelStorei(GL_UNPACK_ALIGNMENT,1);
                draw();
            }catch(const std::exception &e){
                failed_=true;
                const auto msg=QString::fromUtf8(e.what());
                qCritical().noquote()<<"FleetStage3D:"<<msg;
                QMetaObject::invokeMethod(owner_,[item=owner_,msg]{emit item->unavailable(msg);},Qt::QueuedConnection);
            }
            if(initialized){
                glBindFramebuffer(GL_FRAMEBUFFER,framebufferObject()->handle());
                for(unsigned u=0;u<16;++u)glBindSampler(u,0);
                glPixelStorei(GL_UNPACK_ALIGNMENT,4);
                glBindVertexArray(0);glUseProgram(0);glActiveTexture(GL_TEXTURE0);
            }
        }
        QQuickOpenGLUtils::resetOpenGLState();
    }
public:
    ~StagePainter() override {
        if(vao_ && QOpenGLContext::currentContext()){
            glDeleteFramebuffers(1,&msaa_);
            glDeleteRenderbuffers(1,&color_);
            glDeleteRenderbuffers(1,&depth_);
            glDeleteVertexArrays(1,&vao_);
            glDeleteFramebuffers(2,fbo_);
            glDeleteTextures(2,tex_);
        }
    }
};
QQuickFramebufferObject::Renderer *StageSurface::createRenderer() const {return new StagePainter;}

class FleetStagePlugin final : public QQmlExtensionPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QQmlExtensionInterface_iid)
public:
    void registerTypes(const char *uri) override {
        qmlRegisterType<StageSurface>(uri,1,0,"StageSurface");
    }
};
#include "stage_plugin.moc"
