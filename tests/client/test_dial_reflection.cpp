// Opt-in desktop OpenGL regression. No window, network, backend or screenshot files.
// The first 160 poses intentionally match the original diagnostic sweep, including
// zero-based pose 40 (one bad reflection texel, 10,279 black output pixels).
#include "../../src/client/FleetStage3D/dial_renderer.h"
#include "../../src/client/FleetStage3D/stage_frame.h"

#include <QFontDatabase>
#include <QGuiApplication>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions_3_3_Core>
#include <QSurfaceFormat>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef Q_OS_WIN
extern "C" {
__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

namespace {
using GL = QOpenGLFunctions_3_3_Core;
constexpr int width = 1600, height = 824;
constexpr int originalFrames = 160;
constexpr int blackLimit = 50;
constexpr float pi = 3.14159265f;

StageFrame fixture()
{
    // Synthetic device-major data. Exercise all ten models, the history
    // tower, alarms and completion dots without shipping a UI recording.
    StageFrame f;
    f.size = QSize(width,height);
    f.preview = true;
    f.now = 1798353000000.;
    f.dt = .016f;
    f.tier = 3;
    f.morph = 1;
    for (int i = 0; i < 100; ++i) {
        auto &d = f.devices[i];
        d.model = i % 10;
        d.color = QVector3D(.3f + .06f * (i % 11), .4f + .05f * (i % 9), .8f - .04f * (i % 13));
        d.state = i % 17 == 0 ? 4 : i % 7 == 0 ? 1 : 2;
        d.fault = d.state == 4 ? 8 : 0;
        d.severity = d.fault ? 2 : 0;
        d.unacked = d.fault ? 1 : 0;
        d.progress = float((i * 37) % 97 + 1) / 100.f;
        for (int y = 0; y < 144; ++y) {
            const int phase = (i * 7 + y) % 41;
            f.raster[i * 144 + y] = phase < 5 ? phase : 2;
            f.finishes[i * 144 + y] = phase == 40;
            if (phase == 40) ++f.completed[y / 6];
        }
    }
    return f;
}

void pose(StageFrame &f, int index, bool orbit)
{
    const bool pullback = !orbit && index < 60;
    const float d = pullback ? 49.f + index*.46f : 48.f + float((index*31)%70)*.45f;
    const float az = orbit ? index*pi/180.f : pullback ? .56f : float(index-60)*.077f+.56f;
    const float el = pullback ? .32f : .15f + float((index*19)%41)*.014f;
    const QVector3D center(0,1.366072f,0);
    f.distance = d;
    f.azimuth = az;
    f.elevation = el;
    f.fov = .418879f;
    f.time = 10+index/60.f;
    f.eye = center + d*QVector3D(std::sin(az)*std::cos(el),std::sin(el),std::cos(az)*std::cos(el));
    f.view.setToIdentity();
    f.view.lookAt(f.eye,center,QVector3D(-std::sin(el)*std::sin(az),std::cos(el),-std::sin(el)*std::cos(az)));
    f.inverseView = f.view.inverted();
    f.projection.setToIdentity();
    f.projection.perspective(f.fov*180/pi,float(width)/height,std::max(.08f,.03f*d),d+75);
    f.projection(0,2) = -.155f;
    f.vp = f.projection*f.view;
}

void checkGl(GL &gl, const char *phase)
{
    const auto error = gl.glGetError();
    if (error != GL_NO_ERROR)
        throw std::runtime_error(QString("OpenGL error 0x%1 during %2")
            .arg(error,0,16).arg(QString::fromLatin1(phase)).toStdString());
}

struct Findings {
    int nan{}, infinity{}, black{};
    const char *pass{"output"};
    int firstLevel{-1}, x{-1}, y{-1}, channel{-1};
    bool failed() const { return nan || infinity || black > blackLimit; }
};

class Sweep {
public:
    explicit Sweep(GL &functions) : gl(functions), target(QSize(width,height))
    {
        if (!target.isValid()) throw std::runtime_error("Cannot create offscreen dial framebuffer");
        QString error;
        if (!dial.initialize(error)) throw std::runtime_error(error.toStdString());
        checkGl(gl,"dial initialization");
    }

    void series(StageFrame &f, bool orbit)
    {
        const int count = orbit ? 360 : originalFrames;
        for (int i = 0; i < count; ++i) {
            pose(f,i,orbit);
            dial.render(f,target.handle());
            checkGl(gl,"dial render");
            Findings result;
            // The stage binds these textures to the last pass. Validate all
            // four channels before tone mapping can mask non-finite inputs.
            inspectTexture(result, GL_TEXTURE6, "reflection", 5, !orbit);
            inspectTexture(result, GL_TEXTURE9, "hdr", 0);
            inspectTexture(result, GL_TEXTURE10, "bloom", 0);
            inspectOutput(result);
            ++frames;
            worstBlack = std::max(worstBlack, result.black);
            nanCount += result.nan;
            infCount += result.infinity;
            if (result.nan || result.infinity) ++nonfiniteFrames;
            if (result.black > blackLimit) ++blackFrames;
            const bool repro = !orbit && i==40;
            if (repro) reproPassed = !result.failed();
            if (!result.failed()) continue;
            ++failures;
            if (failures <= 8 || repro) {
                std::fprintf(stderr,
                    "%s %d tier=%d theme=%s pose=(%.5f,%.5f,%.5f) NaN=%d Inf=%d "
                    "pass=%s firstLevel=%d xy=(%d,%d) channel=%c black=%d\n",
                    orbit ? "degree" : "frame",i,f.tier,f.k==0 ? "night" : "day",
                    f.distance,f.azimuth,f.elevation,result.nan,result.infinity,result.pass,result.firstLevel,
                    result.x,result.y,result.channel<0 ? '-' : "RGBA"[result.channel],result.black);
            }
        }
    }

    int summary() const
    {
        std::printf("Dial reflection: GPU=%s frames=%d frame40=%s nonfiniteFrames=%d "
                    "NaN=%lld Inf=%lld blackFrames=%d worstBlack=%d failures=%d\n",
            reinterpret_cast<const char *>(gl.glGetString(GL_RENDERER)),frames,
            reproPassed ? "pass" : "fail",nonfiniteFrames,nanCount,infCount,blackFrames,worstBlack,failures);
        return !reproPassed || failures ? 1 : 0;
    }

private:
    GL &gl;
    QOpenGLFramebufferObject target;
    DialRenderer dial;
    std::vector<quint16> pixels;
    static constexpr int left = width/10, roiWidth = width*8/10, roiHeight = height/2;
    std::vector<unsigned char> output = std::vector<unsigned char>(roiWidth*roiHeight*4);
    int frames{}, failures{}, nonfiniteFrames{}, blackFrames{}, worstBlack{};
    long long nanCount{}, infCount{};
    bool reproPassed{};

    void inspectTexture(Findings &result, GLenum unit, const char *name,
                        int lastLevel, bool original = false)
    {
        gl.glActiveTexture(unit);
        GLint texture = 0;
        gl.glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture);
        if (!texture) throw std::runtime_error(std::string("Missing texture for ") + name);
        for (int level = 0; level <= lastLevel; ++level) {
            GLint w = 0, h = 0, format = 0;
            gl.glGetTexLevelParameteriv(GL_TEXTURE_2D,level,GL_TEXTURE_WIDTH,&w);
            gl.glGetTexLevelParameteriv(GL_TEXTURE_2D,level,GL_TEXTURE_HEIGHT,&h);
            gl.glGetTexLevelParameteriv(GL_TEXTURE_2D,level,GL_TEXTURE_INTERNAL_FORMAT,&format);
            if (w<=0 || h<=0 || w>width || h>height || format!=GL_RGBA16F)
                throw std::runtime_error(std::string("Invalid RGBA16F surface for ") + name);
            if (original && !level && (w!=1200 || h!=618))
                throw std::runtime_error("The original repro requires a 1200x618 reflection");
            const int values = w*h*4;
            if (int(pixels.size()) < values) pixels.resize(values);
            gl.glGetTexImage(GL_TEXTURE_2D,level,GL_RGBA,GL_HALF_FLOAT,pixels.data());
            checkGl(gl,name);
            for (int j = 0; j < values; ++j) {
                // IEEE binary16, both signs. Inspect the stored exponent and
                // significand directly, including alpha (reflection height).
                const auto bits = pixels[j];
                if ((bits & 0x7c00) != 0x7c00) continue;
                if (bits & 0x03ff) ++result.nan;
                else ++result.infinity;
                if (result.firstLevel < 0) {
                    result.pass = name;
                    result.firstLevel = level;
                    result.x = j/4 % w;
                    result.y = h-1 - j/4/w;
                    result.channel = j%4;
                }
            }
        }
        gl.glActiveTexture(GL_TEXTURE0);
    }

    void inspectOutput(Findings &result)
    {
        // Match the original sweep's black-pixel threshold in the lower
        // central 80% of the image. OpenGL starts at the bottom scanline.
        gl.glBindFramebuffer(GL_READ_FRAMEBUFFER,target.handle());
        gl.glReadBuffer(GL_COLOR_ATTACHMENT0);
        gl.glReadPixels(left,0,roiWidth,roiHeight,GL_RGBA,GL_UNSIGNED_BYTE,output.data());
        checkGl(gl,"visible output readback");
        for (int i = 0; i < roiWidth*roiHeight*4; i += 4)
            if (!(output[i] | output[i+1] | output[i+2])) ++result.black;
    }
};
} // namespace

int main(int argc, char **argv)
{
    QSurfaceFormat format;
    format.setVersion(3,3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    format.setRenderableType(QSurfaceFormat::OpenGL);
    QSurfaceFormat::setDefaultFormat(format);
    QGuiApplication app(argc,argv);
    const auto args = app.arguments();
    const bool extended = args.size()==2 && args.at(1)=="--extended";
    if (args.size()!=1 && !extended) {
        std::fprintf(stderr,"Usage: %s [--extended]\n",argv[0]);
        return 2;
    }
    try {
        if (QFontDatabase::addApplicationFont(":/console/FleetUi/fonts/FleetLatin.ttf") < 0)
            throw std::runtime_error("Cannot load the dial label font");
        QOpenGLContext context;
        context.setFormat(format);
        if (!context.create() || context.isOpenGLES())
            throw std::runtime_error("Desktop OpenGL context unavailable");
        QOffscreenSurface surface;
        surface.setFormat(context.format());
        surface.create();
        if (!surface.isValid() || !context.makeCurrent(&surface))
            throw std::runtime_error("Cannot activate offscreen OpenGL surface");
        GL gl;
        if (!gl.initializeOpenGLFunctions()) throw std::runtime_error("OpenGL 3.3 Core unavailable");
        auto frame = fixture();
        Sweep test(gl);
        test.series(frame,false);
        if (extended) {
            // One pass per theme and quality level, one sample per degree.
            for (int tier = 0; tier < 4; ++tier) for (int daylight = 0; daylight < 2; ++daylight) {
                frame.tier = tier;
                frame.k = float(daylight);
                test.series(frame,true);
            }
        }
        return test.summary();
    } catch (const std::exception &e) {
        std::fprintf(stderr,"Dial reflection test failed: %s\n",e.what());
        return 2;
    }
}
