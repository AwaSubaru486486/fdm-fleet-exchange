#include "stage_graphics.h"
#include <QGuiApplication>
#include <QQuickFramebufferObject>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions_3_3_Core>
#include <QQuickOpenGLUtils>
#include <QTimer>
#include <QImage>
#include <QThread>

FLEET_GPU_PREFERENCE
using namespace fdm::client;

class Probe final : public QQuickFramebufferObject {
public:
    class Painter final : public Renderer, protected QOpenGLFunctions_3_3_Core {
        void render() override {
            if (!initializeOpenGLFunctions()) qFatal("No 3.3 Core");
            const auto size = framebufferObject()->size();
            glBindFramebuffer(GL_FRAMEBUFFER,framebufferObject()->handle());
            glViewport(0,0,size.width(),size.height());
            glDisable(GL_SCISSOR_TEST);
            glClearColor(1,0,0,1);
            glClear(GL_COLOR_BUFFER_BIT);
            glEnable(GL_SCISSOR_TEST);
            glScissor(0,size.height()/2,size.width(),size.height()/2);
            glClearColor(0,1,0,1);
            glClear(GL_COLOR_BUFFER_BIT);
            glDisable(GL_SCISSOR_TEST);
            static bool logged = false;
            if (!logged) {
                qInfo() << "FBO" << size << "renderer" << reinterpret_cast<const char*>(glGetString(GL_RENDERER))
                        << "GL" << reinterpret_cast<const char*>(glGetString(GL_VERSION));
                logged = true;
            }
            QQuickOpenGLUtils::resetOpenGLState();
        }
    };
    Renderer *createRenderer() const override {return new Painter;}
};

int main(int argc,char **argv)
{
    QGuiApplication app(argc,argv);
    if (selectGraphics(false)) return 3;
    QQuickWindow window;
    guardRenderErrors(&window,false);
    window.resize(320,180);
    Probe probe;
    probe.setSize(QSizeF(320,180));
    probe.setMirrorVertically(true);
    probe.setParentItem(window.contentItem());
    window.show();
    QTimer::singleShot(700,&window,[&] {
        const auto img=window.grabWindow();
        if(img.isNull()){app.exit(4);return;}
        const auto top=img.pixelColor(img.width()/2,img.height()/4);
        const auto bottom=img.pixelColor(img.width()/2,img.height()*3/4);
        qInfo() << "DPR" << window.devicePixelRatio() << "physical output" << img.size() << top << bottom;
        app.exit(top.green()>240 && bottom.red()>240 ? 0 : 5);
    });
    return app.exec();
}
