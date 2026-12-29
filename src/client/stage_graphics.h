#pragma once

#include "fleet_window_frame.h"

#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QQuickWindow>
#include <QSurfaceFormat>
#include <QDebug>
#include <QCoreApplication>
#include <QProcess>

#if defined(Q_OS_WIN)
#define FLEET_GPU_PREFERENCE \
    extern "C" { \
        __declspec(dllexport) unsigned long NvOptimusEnablement = 0x00000001; \
        __declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1; \
    }
#else
#define FLEET_GPU_PREFERENCE
#endif

namespace fdm::client {
inline QSurfaceFormat stageFormat()
{
    QSurfaceFormat fmt;
    fmt.setRenderableType(QSurfaceFormat::OpenGL);
    fmt.setVersion(3, 3);
    fmt.setProfile(QSurfaceFormat::CoreProfile);
    fmt.setSwapInterval(1);
    fmt.setDepthBufferSize(24);
    fmt.setStencilBufferSize(8);
    return fmt;
}

inline bool stageSupported()
{
    const auto requested = stageFormat();
    QOpenGLContext probe;
    probe.setFormat(requested);
    if (!probe.create() || probe.isOpenGLES()) return false;
    const auto actual = probe.format();
    if (actual.version() < qMakePair(3, 3) || actual.profile() != QSurfaceFormat::CoreProfile)
        return false;
    QOffscreenSurface surface;
    surface.setFormat(actual);
    surface.create();
    if (!surface.isValid() || !probe.makeCurrent(&surface)) return false;
    auto *gl = probe.functions();
    const auto *renderer = gl->glGetString(GL_RENDERER);
    qInfo() << "OpenGL preflight" << actual.majorVersion() << actual.minorVersion()
            << reinterpret_cast<const char *>(renderer);
    const bool valid = renderer != nullptr;
    probe.doneCurrent();
    return valid;
}

// Always run before the first Quick window. In safe mode even the probe is skipped.
inline bool selectGraphics(bool safe)
{
    if (!safe && !stageSupported()) {
        qWarning() << "OpenGL 3.3 Core unavailable, using software 2D";
        safe = true;
    }
    if (!safe) QSurfaceFormat::setDefaultFormat(stageFormat());
    QQuickWindow::setGraphicsApi(safe ? QSGRendererInterface::Software : QSGRendererInterface::OpenGL);
    return safe;
}

// The standalone hardware probe uses a plain QQuickWindow, with no client UI.
inline void guardRenderErrors(QQuickWindow *window, bool safe)
{
    QObject::connect(window, &QQuickWindow::sceneGraphError, window,
        [safe](QQuickWindow::SceneGraphError, const QString &message) {
            qCritical() << "Scene graph initialization failed" << message;
            QCoreApplication::exit(safe ? 2 : 73);
        }, Qt::QueuedConnection);
}

inline void guardSceneGraph(QQuickWindow *window, bool safe)
{
    guardRenderErrors(window, safe);
    installFleetWindowFrame(window);
}

// The Quick backend is fixed after the first window. Restart at most once,
// after the owner has released its controller and completed shutdown.
inline int restartSafe()
{
    auto args = QCoreApplication::arguments().mid(1);
    args.removeAll("--auto-start");
    if (args.contains("--safe-2d") || args.contains("--self-test")) return 2;
    args << "--safe-2d";
    return QProcess::startDetached(QCoreApplication::applicationFilePath(), args) ? 0 : 2;
}
}
