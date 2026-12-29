#include "dial_renderer.h"
#include "dial_scene.h"

#include <QFontMetricsF>
#include <QImage>
#include <QOpenGLContext>
#include <QOpenGLFunctions_3_3_Core>
#include <QPainter>
#include <QtEndian>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace fleet_dial {
enum Pass { Main, Pre, Reflection, Shadow };
enum Shader { Machine, Print, Tube, Prop, Stone, Tower, Floor, Glass, Splat,
              Ambient, Blur, Down, Up, Defocus, DefocusBlur, Final, ShaderCount };
constexpr const char *ShaderNames[] = {"machine","print","tube","prop","stone","tower","floor",
    "glass","splat","ao","blur","down","up","dof","dofb","final"};
constexpr const char *Definitions[] = {"", "#define P_PRE\n", "#define P_REFL\n", "#define P_SHADOW\n"};
constexpr std::pair<const char *,int> Units[] = {
    {"uPrn",0},{"uModel",1},{"uShC",2},{"uShD",3},{"uAO",4},{"uFL",5},{"uRefl",6},
    {"uAtlas",7},{"uTow",8},{"uTex",9},{"uTex2",10},{"uBloom",10},{"uDof",11}
};
struct Program {
    GLuint id{};
    GLint par{-1}, par2{-1}, matrix{-1}, emi{-1}, hollow{-1}, cap{-1}, dir{-1};
    GLint glow{-1}, pick{-1}, hours{-1}, taps{-1};
    int revision{-1}, samples{-1};
    std::vector<std::pair<GLint,int>> pigments;
};
struct Range { int count{}; quintptr offset{}; };
struct Mesh {
    GLuint vao{};
    std::array<Range,3> lod{};
};
struct Target {
    GLuint fbo{}, tex{}, z{}, color{};
    int w{}, h{};
};
enum Part { Stand, Ring, Beam, Head, Core, Halo, Cable, PartCount };
constexpr const char *PartNames[] = {"fr","ring","beam","head","core","halo","cable"};
struct GantryPart { Mesh mesh; QMatrix4x4 transform; V emission{1,1,1}; };

class Renderer : protected QOpenGLFunctions_3_3_Core {
public:
    bool initialize(QString &error);
    void render(const StageFrame &frame, GLuint targetFbo);
    ~Renderer();
private:
    Scene scene;
    std::array<std::array<Program,4>, ShaderCount> programs{};
    GLuint frameUbo{}, comparison{}, empty{}, poolBuf{}, poolVao{};
    GLuint prn{}, model{}, labels{}, raster{};
    Mesh machineHi, machineLo, stone, wall, cap, capLo, tower, towerCap, glass, tube, floor;
    std::array<GantryPart,PartCount> parts{};
    std::vector<GLuint> buffers, arrays;
    Target hdr, pre, ao, ao2, reflection, dof, dof2, multisample, shadow, pool;
    std::vector<Target> bloom;
    QSize extent;
    int tier{-1}, shadowAge{99}, maxSamples{}, maxTextureSize{};
    bool initialized{}, hideHalo{};
    QMatrix4x4 lightVP;
    float shadowRadius{};

    void programsInit();
    void link(Shader shader, Pass pass, const QByteArray &prefix);
    Program &use(Shader shader, Pass pass = Main);
    GLuint vao();
    GLuint buffer(GLenum type, GLsizeiptr n, const void *data, GLenum usage = GL_STATIC_DRAW);
    void attribute(int index, int size, int stride, int offset);
    Mesh mesh(const QString &name);
    template<class X, class Y>
    Mesh grid(int width, int height, X mx, Y my, std::initializer_list<int> steps = {1});
    void geometry();
    void textures();
    GLuint texture(int w, int h, GLenum format, GLenum channels, GLenum type, GLenum filter,
                   const void *data = nullptr);
    void bind(int unit, GLuint id, GLenum type = GL_TEXTURE_2D);
    void allocate(Target &t, int w, int h, bool depth = false, bool mip = false, bool eightBit = false);
    void release(Target &t);
    void releaseSized();
    void resize(const StageFrame &frame);
    void updateGantry(const StageFrame &f);
    void setFrame(const StageFrame &f, int w, int h, float mirrored = 0);
    void drawGeometry(const StageFrame &frame, Pass pass);
    void drawMesh(const Mesh &mesh, int level = 0, int instances = 1);
    void destination(const Target &t);
    void clear(V color, float alpha);
    void fullScreen();
    void lights(const StageFrame &f);
    void ambientPass(const StageFrame &f);
    void finish(const StageFrame &f, GLuint targetFbo);
};

void Renderer::link(Shader shader, Pass pass, const QByteArray &prefix)
{
    auto &p = programs[shader][pass];
    const QString stem = QString::fromLatin1(ShaderNames[shader]);
    p.id = glCreateProgram();
    for (const GLenum kind : {GL_VERTEX_SHADER, GL_FRAGMENT_SHADER}) {
        auto code = prefix + Definitions[pass] + asset(stem + (kind==GL_VERTEX_SHADER ? ".vert" : ".frag"));
        if(shader==Defocus && kind==GL_FRAGMENT_SHADER){
            code.replace("i<28;","i<(uTaps==64?64:28);");
            code.replace("/28.", "/float(uTaps==64?64:28)");
        }
        const auto source = code.constData();
        const auto stage = glCreateShader(kind);
        glShaderSource(stage,1,&source,nullptr);
        glCompileShader(stage);
        glAttachShader(p.id,stage);
        glDeleteShader(stage);
    }
    glLinkProgram(p.id);
}

void Renderer::programsInit()
{
    // Submit all 35 original shader/pass pairs before waiting for a link.
    // Desktop GLSL 3.30 shares a loop bound uniform across quality settings
    // so that changing the shadow sample count won't recompile programs.
    const auto prefix = asset("frame.glsl") + "\nuniform int uTaps;\n#define TAPS uTaps\n";
    for (int s = 0; s < ShaderCount; ++s) {
        const int count = s < Floor ? 4 : s == Floor ? 2 : 1;
        for (int pass = 0; pass < count; ++pass) link(Shader(s),Pass(pass),prefix);
    }
    for (int s = 0; s < ShaderCount; ++s) for (int r = 0; r < 4; ++r) {
        auto &p = programs[s][r];
        if (!p.id) continue;
        int linked = 0;
        glGetProgramiv(p.id,GL_LINK_STATUS,&linked);
        if (!linked) {
            char log[4096]{};
            glGetProgramInfoLog(p.id,sizeof log,nullptr,log);
            QByteArray message = QByteArray("Dial shader ") + ShaderNames[s] + "/" + QByteArray::number(r) + ": " + log;
            GLuint stages[2]{};
            GLsizei n{};
            glGetAttachedShaders(p.id,2,&n,stages);
            for (int j = 0; j < n; ++j) {
                glGetShaderInfoLog(stages[j],sizeof log,nullptr,log);
                message += log;
            }
            throw std::runtime_error(message.constData());
        }
        glUseProgram(p.id);
        const auto block = glGetUniformBlockIndex(p.id,"Frame");
        if (block != GL_INVALID_INDEX) glUniformBlockBinding(p.id,block,0);
        auto loc = [&](const char *name) { return glGetUniformLocation(p.id,name); };
        for (const auto &[name,unit] : Units) glUniform1i(loc(name),unit);
        for (int j = 0; j < int(scene.colors.size()); ++j) {
            const int n = loc(scene.colors[j].name.constData());
            if (n >= 0) p.pigments.emplace_back(n,j);
        }
        p.par = loc("uPar"); p.par2 = loc("uPar2"); p.matrix = loc("uM");
        p.emi = loc("uEmi"); p.hollow = loc("uHollow[0]"); p.cap = loc("uCap");
        p.dir = loc("uDir"); p.glow = loc("uGlow"); p.pick = loc("uPick");
        p.hours = loc("uHr[0]"); p.taps = loc("uTaps");
        if (p.hollow >= 0) glUniform1fv(p.hollow,16,scene.hollow.data());
        GLuint stages[2]{};
        GLsizei n{};
        glGetAttachedShaders(p.id,2,&n,stages);
        for (int j = 0; j < n; ++j) glDetachShader(p.id,stages[j]);
    }
}

Program &Renderer::use(Shader shader, Pass pass)
{
    auto &p = programs[shader][pass];
    glUseProgram(p.id);
    if (p.revision != scene.paletteRevision) {
        p.revision = scene.paletteRevision;
        for (const auto &[location,index] : p.pigments) {
            const auto &v = scene.colors[index].value;
            glUniform3f(location,v.x(),v.y(),v.z());
        }
    }
    const int taps = shader==Defocus && tier==3 ? 64 : tier ? 12 : 6;
    if (p.taps >= 0 && p.samples != taps) {
        glUniform1i(p.taps,taps);
        p.samples = taps;
    }
    return p;
}

GLuint Renderer::vao()
{
    GLuint name{};
    glGenVertexArrays(1,&name);
    arrays.push_back(name);
    glBindVertexArray(name);
    return name;
}
GLuint Renderer::buffer(GLenum type, GLsizeiptr n, const void *data, GLenum usage)
{
    GLuint name{};
    glGenBuffers(1,&name);
    buffers.push_back(name);
    glBindBuffer(type,name);
    glBufferData(type,n,data,usage);
    return name;
}
void Renderer::attribute(int index, int size, int stride, int offset)
{
    glEnableVertexAttribArray(index);
    glVertexAttribPointer(index,size,GL_FLOAT,GL_FALSE,stride*4,reinterpret_cast<void *>(quintptr(offset*4)));
}
Mesh Renderer::mesh(const QString &name)
{
    const auto raw = qUncompress(asset(name + ".mesh"));
    const int bytes = raw.size() >= 4 ? int(qFromLittleEndian<quint32>(raw.constData())) : 0;
    if (bytes <= 0 || bytes%48 || bytes+4 >= raw.size() || (raw.size()-4-bytes)%12)
        throw std::runtime_error(("Invalid dial mesh " + name).toStdString());
    Mesh m;
    m.vao = vao();
    buffer(GL_ARRAY_BUFFER,bytes,raw.constData()+4);
    attribute(0,3,12,0); attribute(1,3,12,3); attribute(2,4,12,6); attribute(3,2,12,10);
    m.lod[0].count = int((raw.size()-4-bytes)/4);
    buffer(GL_ELEMENT_ARRAY_BUFFER,m.lod[0].count*4,raw.constData()+4+bytes);
    return m;
}

template<class X, class Y>
Mesh Renderer::grid(int w, int h, X mx, Y my, std::initializer_list<int> steps)
{
    Mesh m;
    std::vector<float> vertices;
    vertices.reserve((w+1)*(h+1)*2);
    for (int j = 0; j <= h; ++j) for (int i = 0; i <= w; ++i) {
        vertices.push_back(mx(i));
        vertices.push_back(my(j));
    }
    std::vector<GLuint> indices;
    indices.reserve(w*h*8);
    int level = 0;
    for (int step : steps) {
        const size_t first = indices.size();
        for (int j = 0; j < h; j += step) for (int i = 0; i < w; i += step) {
            const GLuint a = j*(w+1)+i, b = a+step, c = a+step*(w+1), d = c+step;
            indices.insert(indices.end(),{a,c,b,b,c,d});
        }
        m.lod[level++] = {int(indices.size()-first),quintptr(first*4)};
    }
    m.vao = vao();
    buffer(GL_ARRAY_BUFFER,GLsizeiptr(vertices.size()*4),vertices.data());
    attribute(0,2,2,0);
    buffer(GL_ELEMENT_ARRAY_BUFFER,GLsizeiptr(indices.size()*4),indices.data());
    return m;
}
void Renderer::geometry()
{
    machineHi = mesh("hi");
    machineLo = mesh("lo");
    stone = mesh("stone");
    for (int i = 0; i < PartCount; ++i) parts[i].mesh = mesh(PartNames[i]);
    auto id = [](int x) { return float(x); };
    // Eight segments per station, with extra samples on the fillets.  Every
    // other sample still describes the two shoulders and crown on low tiers.
    auto column = [](int x) {
        constexpr float u[]{0,.045f,.115f,.25f,.5f,.75f,.885f,.955f};
        return float(x / 8) + u[x % 8];
    };
    auto ndc = [](int x) { return 2.f*x-1; };
    wall = grid(160,64,id,[](int y){return float(std::min(y,63));},{1,2,4});
    cap = grid(160,6,id,[](int y){constexpr float v[]{0,.4f,.7f,.86f,.93f,.98f,1};return v[y];});
    capLo = grid(40,3,[](int x){return float(x*4);},
                 [](int y){constexpr float v[]{0,.86f,.93f,1};return v[y];});
    tube = grid(16,4,[](int x){return x/16.f;},[](int y){return y/4.f*Tau;});
    floor = grid(1,1,ndc,ndc);
    // Separate the crown of each deposited layer from both of its seams.
    tower = grid(DeviceCount*8,Layers*2,column,[](int y){return y/float(Layers*2);},{1,2,4});
    towerCap = grid(DeviceCount*8,1,column,id);
    std::vector<float> panes;
    for (const int sign : {-1,1}) for (const int uv : {0,1,3,0,3,2}) {
        const float u = uv%2, v = uv/2;
        const float z = sign < 0 ? -.46f+.92f*u : .46f-.92f*u;
        panes.insert(panes.end(),{sign*.541f,.225f+.96f*v,z,float(sign),0,0,u,v});
    }
    glass.vao = vao();
    buffer(GL_ARRAY_BUFFER,GLsizeiptr(panes.size()*4),panes.data());
    attribute(0,3,8,0); attribute(1,3,8,3); attribute(2,2,8,6);

    constexpr float quad[] = {-1,-1,1,-1,-1,1,1,1};
    poolVao = vao();
    buffer(GL_ARRAY_BUFFER,sizeof quad,quad);
    attribute(0,2,2,0);
    poolBuf = buffer(GL_ARRAY_BUFFER,512*32,nullptr,GL_DYNAMIC_DRAW);
    attribute(1,4,8,0); attribute(2,4,8,4);
    glVertexAttribDivisor(1,1);
    glVertexAttribDivisor(2,1);
    empty = vao();
    frameUbo = buffer(GL_UNIFORM_BUFFER,100*sizeof(float),nullptr,GL_DYNAMIC_DRAW);
}

void Renderer::bind(int unit, GLuint id, GLenum type)
{
    glActiveTexture(GL_TEXTURE0+unit);
    glBindTexture(type,id);
}
GLuint Renderer::texture(int w, int h, GLenum format, GLenum channels, GLenum type, GLenum filter, const void *data)
{
    GLuint tex{};
    glGenTextures(1,&tex);
    bind(15,tex);
    glTexImage2D(GL_TEXTURE_2D,0,format,w,h,0,channels,type,data);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,filter);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,filter==GL_LINEAR_MIPMAP_LINEAR ? GL_LINEAR : filter);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    return tex;
}
void Renderer::textures()
{
    prn = texture(12,100,GL_RGBA32F,GL_RGBA,GL_FLOAT,GL_NEAREST);
    raster = texture(100,144,GL_RGBA8,GL_RGBA,GL_UNSIGNED_BYTE,GL_NEAREST);
    glGenTextures(1,&model);
    bind(1,model,GL_TEXTURE_2D_ARRAY);
    glTexImage3D(GL_TEXTURE_2D_ARRAY,0,GL_RGBA32F,160,64,10,0,GL_RGBA,GL_FLOAT,scene.contours.data());
    glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MAG_FILTER,GL_NEAREST);

    // Match the prototype's one-time Archivo atlas. The source's unflipped
    // Canvas upload places the top scanline at texture coordinate y = 0.
    QImage atlas(2048,1040,QImage::Format_Grayscale8);
    atlas.fill(0);
    QPainter painter(&atlas);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setPen(Qt::white);
    QFont font(QStringLiteral("Fleet Latin"));
    font.setPixelSize(74);
    font.setVariableAxis(QFont::Tag("wght"),560);
    font.setLetterSpacing(QFont::AbsoluteSpacing,4);
    painter.setFont(font);
    const QFontMetricsF metrics(font);
    for (int i = 0; i < 124; ++i) {
        const auto label = i<100 ? QString::number(i+1).rightJustified(3,'0') : QString::number(i-100);
        const double x = (i%10+.5)*204.8+2-metrics.horizontalAdvance(label)*.5;
        painter.drawText(QPointF(x,i/10*80+67),label);
    }
    painter.end();
    labels = texture(2048,1040,GL_R8,GL_RED,GL_UNSIGNED_BYTE,GL_LINEAR_MIPMAP_LINEAR,atlas.constBits());
    glGenerateMipmap(GL_TEXTURE_2D);
    if (QOpenGLContext::currentContext()->hasExtension("GL_EXT_texture_filter_anisotropic")) {
        GLfloat maxAnisotropy = 1;
        glGetFloatv(0x84FF,&maxAnisotropy);
        glTexParameterf(GL_TEXTURE_2D,0x84FE,std::min(maxAnisotropy,16.f));
    }
    glGenSamplers(1,&comparison);
    glSamplerParameteri(comparison,GL_TEXTURE_COMPARE_MODE,GL_COMPARE_REF_TO_TEXTURE);
    glSamplerParameteri(comparison,GL_TEXTURE_COMPARE_FUNC,GL_LEQUAL);
    glSamplerParameteri(comparison,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glSamplerParameteri(comparison,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glSamplerParameteri(comparison,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glSamplerParameteri(comparison,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    allocate(pool,384,384);
}

void Renderer::allocate(Target &t, int w, int h, bool depth, bool mip, bool eightBit)
{
    t.w = std::max(w,2); t.h = std::max(h,2);
    t.tex = texture(t.w,t.h,eightBit ? GL_RGBA8 : GL_RGBA16F,GL_RGBA,
                    eightBit ? GL_UNSIGNED_BYTE : GL_HALF_FLOAT,mip ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glGenFramebuffers(1,&t.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER,t.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,t.tex,0);
    if (depth) {
        glGenRenderbuffers(1,&t.z);
        glBindRenderbuffer(GL_RENDERBUFFER,t.z);
        glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT24,t.w,t.h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,t.z);
    }
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        throw std::runtime_error("Incomplete dial color framebuffer");
}
void Renderer::release(Target &t)
{
    if (t.fbo) glDeleteFramebuffers(1,&t.fbo);
    if (t.tex) glDeleteTextures(1,&t.tex);
    if (t.color) glDeleteRenderbuffers(1,&t.color);
    if (t.z) glDeleteRenderbuffers(1,&t.z);
    t = {};
}
void Renderer::releaseSized()
{
    if(!multisample.color) multisample={}; // borrowed from StagePainter
    for (auto *t : {&hdr,&pre,&ao,&ao2,&reflection,&dof,&dof2,&multisample}) release(*t);
    for (auto &t : bloom) release(t);
    bloom.clear();
}
void Renderer::resize(const StageFrame &f)
{
    const int quality = std::clamp(f.tier,0,3);
    const auto &q = scene.budgets[quality];
    const int width = std::max(1,f.size.width()), height = std::max(1,f.size.height());
    const float k = quality==3 ? 1.f : std::min(1.f,std::sqrt(float(q.pixels)/width/height))*f.scale;
    const int w = std::clamp(qRound(width*k),16,maxTextureSize), h = std::clamp(qRound(height*k),16,maxTextureSize);
    if (tier == quality && extent == QSize(w,h)) return;
    releaseSized();
    tier = quality;
    extent = QSize(w,h);
    allocate(hdr,w,h,true);
    if (q.ao) {
        allocate(pre,w/2,h/2,true);
        allocate(ao2,w/2,h/2,false,false,true);
    }
    allocate(ao,w/2,h/2,false,false,true);
    const float ratio=quality==3?.75f:q.reflection;
    allocate(reflection,int(ratio*w),int(ratio*h),true,true);
    if (q.dof) {
        allocate(dof,w/2,h/2);
        allocate(dof2,w/2,h/2);
    }
    const int samples = std::min(q.samples,maxSamples);
    if (f.sharedMsaa) {
        multisample.fbo=f.sharedMsaa;
        multisample.w=w;
        multisample.h=h;
    } else if (samples > 1) {
        auto &t = multisample;
        t.w = w; t.h = h;
        glGenFramebuffers(1,&t.fbo);
        glBindFramebuffer(GL_FRAMEBUFFER,t.fbo);
        auto renderbuffer = [&](GLuint &id, GLenum type, GLenum attachment) {
            glGenRenderbuffers(1,&id);
            glBindRenderbuffer(GL_RENDERBUFFER,id);
            glRenderbufferStorageMultisample(GL_RENDERBUFFER,samples,type,w,h);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER,attachment,GL_RENDERBUFFER,id);
        };
        renderbuffer(t.color,GL_RGBA16F,GL_COLOR_ATTACHMENT0);
        renderbuffer(t.z,GL_DEPTH_COMPONENT24,GL_DEPTH_ATTACHMENT);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) release(t);
    }
    for (int i = 1; i <= 6 && w > (6<<i) && h > (6<<i); ++i) {
        bloom.emplace_back();
        allocate(bloom.back(),w>>i,h>>i);
    }
    const int shadowSize = std::min(maxTextureSize,q.shadowSize);
    if (shadow.w != shadowSize) {
        release(shadow);
        shadow.w = shadow.h = shadowSize;
        shadow.tex = texture(shadowSize,shadowSize,GL_DEPTH_COMPONENT24,GL_DEPTH_COMPONENT,GL_UNSIGNED_INT,GL_NEAREST);
        glGenFramebuffers(1,&shadow.fbo);
        glBindFramebuffer(GL_FRAMEBUFFER,shadow.fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,shadow.tex,0);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            throw std::runtime_error("Incomplete dial shadow framebuffer");
    }
    shadowAge = 99;
}

void Renderer::updateGantry(const StageFrame &f)
{
    const float y = TowerBase*rise(2.8f,f.morph), top = y+scene.growth*TowerHeight;
    const float radius = 1.5f*(.96f+.27f*std::cos(4.7f*scene.growth-.9f)), span = 2.72f-radius;
    const float lamp = scene.lampK, corePower = std::lerp(5.5f,3.f,f.k)*lamp;
    auto transform = [&](Part part,float offset) -> QMatrix4x4 & {
        auto &m = parts[part].transform;
        m.setToIdentity();
        m.translate(0,offset,0);
        return m;
    };
    transform(Stand,y).scale(1,std::max(.01f,scene.growth),1);
    transform(Ring,top+.34f);
    auto &arm = transform(Beam,top+.42f);
    arm.rotate(-f.time*360/26,0,1,0);
    arm.translate(radius+span/2-.06f,0,0);
    arm.scale(span,1,1);
    auto &head = transform(Head,top+.012f);
    head.rotate(-f.time*360/26,0,1,0);
    head.translate(radius,0,0);
    transform(Core,y).scale(1,std::max(.05f,scene.growth*TowerHeight-.25f),1);
    parts[Core].emission = V(1,.92f,.8f)*corePower;
    parts[Halo].emission = V(1,1,1)*(scene.look.halo*lamp);
    parts[Cable].transform = transform(Halo,9.15f+5*(1-lamp));
    hideHalo = lamp<.01f || f.elevation>1.35f;
}

void Renderer::setFrame(const StageFrame &f, int w, int h, float mirrored)
{
    // This layout is the std140 Frame block in frame.glsl, four matrices
    // followed by nine vec4 slots. Update resolution for each pass.
    const auto &s = scene;
    const float power = s.look.lamp*s.lampK;
    float data[100];
    std::copy_n(f.vp.constData(),16,data);
    std::copy_n(f.view.constData(),16,data+16);
    std::copy_n(f.projection.constData(),16,data+32);
    std::copy_n(lightVP.constData(),16,data+48);
    const float rest[] = {
        f.eye.x(),f.eye.y(),f.eye.z(),std::fmod(f.time,3600.f),
        s.light.x(),s.light.y(),s.light.z(),s.look.key,
        float(w),float(h),1.f/w,1.f/h,
        s.look.amb,s.look.spec,mirrored,f.k,
        1.f/shadow.w,.5f/shadowRadius,46,.012f+shadowRadius*.0016f,
        power,power*.68f,power*.38f,TowerBase+s.growth*TowerHeight,
        s.seconds,.5f,s.hour,s.lampK,
        s.growth,TowerHeight,TowerBase,f.morph,
        s.key.x(),s.key.y(),s.key.z(),0
    };
    static_assert(sizeof(rest)==36*sizeof(float));
    std::copy_n(rest,36,data+64);
    glBindBuffer(GL_UNIFORM_BUFFER,frameUbo);
    glBufferSubData(GL_UNIFORM_BUFFER,0,sizeof data,data);
}

void Renderer::drawMesh(const Mesh &m, int level, int instances)
{
    const auto &lod = m.lod[level];
    glBindVertexArray(m.vao);
    glDrawElementsInstanced(GL_TRIANGLES,lod.count,GL_UNSIGNED_INT,reinterpret_cast<const void *>(lod.offset),instances);
}
void Renderer::drawGeometry(const StageFrame &f, Pass pass)
{
    const bool main = pass==Main, mirror = pass==Reflection, close = main && f.distance<11;
    glEnable(GL_CULL_FACE);
    glCullFace(mirror ? GL_FRONT : GL_BACK);
    use(Machine,pass);
    drawMesh(close ? machineHi : machineLo,0,DeviceCount);
    if (f.morph > .02f) {
        use(Stone,pass);
        drawMesh(stone);
    }
    if (scene.growth > .01f) {
        const auto &p = use(Prop,pass);
        for (int i = 0; i < PartCount; ++i) {
            if ((i>=Halo && (hideHalo || (!main && !mirror))) || (i==Ring && pass==Shadow)) continue;
            const auto &part = parts[i];
            const auto &e = part.emission;
            glUniformMatrix4fv(p.matrix,1,GL_FALSE,part.transform.constData());
            glUniform3f(p.emi,e.x(),e.y(),e.z());
            drawMesh(part.mesh);
        }
    }
    glDisable(GL_CULL_FACE);
    if (main || pass==Pre) {
        use(Tube,pass);
        drawMesh(tube,0,DeviceCount);
    }
    const auto &print = use(Print,pass);
    glUniform1f(print.cap,0);
    drawMesh(wall,close ? 0 : main ? 1 : 2,DeviceCount);
    glUniform1f(print.cap,1);
    drawMesh(close ? cap : capLo,0,DeviceCount);
    if (scene.growth > .004f) {
        const auto &p = use(Tower,pass);
        glUniform1f(p.glow,scene.look.glow*scene.lampK);
        glUniform4f(p.pick,float(f.towerCol),float(f.towerRow),
                    f.towerCol>=0 && f.towerRow>=0 ? 1.f : 0.f,0);
        glUniform1f(p.cap,0);
        drawMesh(tower,main ? (tier ? 0 : 1) : 2);
        glUniform1f(p.cap,1);
        drawMesh(towerCap);
    }
    if (main || pass==Pre) {
        const auto &p = use(Floor,pass);
        if (main) glUniform1fv(p.hours,24,scene.hours.data());
        drawMesh(floor);
    }
}

void Renderer::destination(const Target &t)
{
    glBindFramebuffer(GL_FRAMEBUFFER,t.fbo);
    glViewport(0,0,t.w,t.h);
}
void Renderer::clear(V color, float alpha)
{
    glClearColor(color.x(),color.y(),color.z(),alpha);
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
}
void Renderer::fullScreen()
{
    glBindVertexArray(empty);
    glDrawArrays(GL_TRIANGLES,0,3);
}

void Renderer::lights(const StageFrame &f)
{
    destination(pool);
    clear({},1);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE,GL_ONE);
    if (!scene.pools.empty()) {
        use(Splat);
        glBindVertexArray(poolVao);
        glBindBuffer(GL_ARRAY_BUFFER,poolBuf);
        glBufferSubData(GL_ARRAY_BUFFER,0,GLsizeiptr(scene.pools.size()*32),scene.pools.data());
        glDrawArraysInstanced(GL_TRIANGLE_STRIP,0,4,int(scene.pools.size()));
    }
    glDisable(GL_BLEND);
    bind(5,pool.tex);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    if (++shadowAge >= scene.budgets[tier].every || (f.morph>0 && f.morph<1)) {
        shadowAge = 0;
        shadowRadius = std::clamp(f.distance*.42f,2.6f,14.2f);
        const V center = shadowRadius>12 ? V(0,1.6f,0) : f.eye-f.inverseView.column(2).toVector3D()*f.distance;
        lightVP.setToIdentity();
        lightVP.ortho(-shadowRadius,shadowRadius,-shadowRadius,shadowRadius,0,46);
        lightVP.lookAt(center+scene.light*23,center,V(0,1,0));
        setFrame(f,shadow.w,shadow.h);
        destination(shadow);
        glClear(GL_DEPTH_BUFFER_BIT);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(1.5f,2);
        drawGeometry(f,Shadow);
        glDisable(GL_POLYGON_OFFSET_FILL);
    }
    bind(2,shadow.tex);
    bind(3,shadow.tex);
}
void Renderer::ambientPass(const StageFrame &f)
{
    if (scene.budgets[tier].ao) {
        setFrame(f,pre.w,pre.h);
        destination(pre);
        clear({},0);
        drawGeometry(f,Pre);
        glDisable(GL_DEPTH_TEST);
        destination(ao);
        bind(9,pre.tex);
        use(Ambient);
        fullScreen();
        const auto &p = use(Blur);
        bind(10,pre.tex);
        destination(ao2);
        bind(9,ao.tex);
        glUniform2f(p.dir,1.f/pre.w,0);
        fullScreen();
        destination(ao);
        bind(9,ao2.tex);
        glUniform2f(p.dir,0,1.f/pre.h);
        fullScreen();
        glEnable(GL_DEPTH_TEST);
    } else {
        destination(ao);
        clear(V(1,1,1),1);
    }
    bind(4,ao.tex);
}

void Renderer::finish(const StageFrame &f, GLuint targetFbo)
{
    const float depth = scene.budgets[tier].dof ? f.dof : 0;
    if (depth > .01f) {
        setFrame(f,dof.w,dof.h);
        destination(dof);
        bind(9,hdr.tex);
        // The tower shot targets the axis of a hollow vessel. Focus on the
        // visible wall and retain background bokeh during the camera move.
        const V target = f.eye - f.inverseView.column(2).toVector3D()*f.distance;
        const float facingTower = (1.f-smooth(.35f,2.1f,std::hypot(target.x(),target.z())))
                                 *smooth(TowerBase-1,TowerBase+.4f,target.y())*scene.lampK;
        glUniform4f(use(Defocus).par,std::max(.1f,f.distance-1.24f*facingTower),
                    depth*.055f,.015f,.55f+facingTower*.54f);
        fullScreen();
        destination(dof2);
        bind(9,dof.tex);
        use(DefocusBlur);
        fullScreen();
    }
    const auto &down = use(Down);
    const Target *src = &hdr;
    for (const auto &dst : bloom) {
        destination(dst);
        bind(9,src->tex);
        glUniform3f(down.par,1.f/src->w,1.f/src->h,src==&hdr ? 1.f : 0.f);
        fullScreen();
        src = &dst;
    }
    const auto &up = use(Up);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE,GL_ONE);
    for (int i = int(bloom.size())-1; i > 0; --i) {
        destination(bloom[i-1]);
        bind(9,bloom[i].tex);
        glUniform3f(up.par,1.f/bloom[i].w,1.f/bloom[i].h,.92f);
        fullScreen();
    }
    glDisable(GL_BLEND);
    setFrame(f,hdr.w,hdr.h);
    glBindFramebuffer(GL_FRAMEBUFFER,targetFbo);
    glViewport(0,0,f.size.width(),f.size.height());
    bind(9,hdr.tex);
    bind(10,bloom.front().tex);
    bind(11,depth>.01f ? dof2.tex : hdr.tex);
    const auto &k = scene.look;
    const auto &p = use(Final);
    glUniform4f(p.par,k.exposure,k.bloom,k.vignette,k.grain);
    glUniform4f(p.par2,depth,k.saturation,k.contrast,0);
    fullScreen();
}

void Renderer::render(const StageFrame &f, GLuint targetFbo)
{
    if (f.size.isEmpty()) return;
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_FRAMEBUFFER_SRGB);
    glDisable(GL_BLEND);
    glEnable(GL_MULTISAMPLE);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    glDepthMask(GL_TRUE);
    glClearDepth(1);
    glFrontFace(GL_CCW);
    glBlendEquation(GL_FUNC_ADD);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
    glPixelStorei(GL_UNPACK_ALIGNMENT,1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
    for (int i = 0; i < 12; ++i) glBindSampler(i,i==2 ? comparison : 0);
    glBindBufferBase(GL_UNIFORM_BUFFER,0,frameUbo);
    resize(f);
    scene.update(f);
    updateGantry(f);
    bind(0,prn);
    glTexSubImage2D(GL_TEXTURE_2D,0,0,0,12,100,GL_RGBA,GL_FLOAT,scene.printers.data());
    bind(1,model,GL_TEXTURE_2D_ARRAY);
    bind(7,labels);
    bind(8,raster);
    if (scene.towerDirty) {
        glTexSubImage2D(GL_TEXTURE_2D,0,0,0,100,144,GL_RGBA,GL_UNSIGNED_BYTE,scene.tower.data());
        scene.towerDirty = false;
    }

    lights(f);
    ambientPass(f);
    setFrame(f,reflection.w,reflection.h,1);
    destination(reflection);
    clear(scene.background*.25f,4);
    drawGeometry(f,Reflection);
    bind(6,reflection.tex);
    glGenerateMipmap(GL_TEXTURE_2D);

    setFrame(f,hdr.w,hdr.h);
    destination(multisample.fbo ? multisample : hdr);
    clear(scene.background,60);
    drawGeometry(f,Main);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE,GL_ONE,GL_ZERO,GL_ONE);
    glDepthMask(GL_FALSE);
    use(Glass);
    glBindVertexArray(glass.vao);
    glDrawArraysInstanced(GL_TRIANGLES,0,12,DeviceCount);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glDisable(GL_DEPTH_TEST);
    if (multisample.fbo) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER,multisample.fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,hdr.fbo);
        glBlitFramebuffer(0,0,hdr.w,hdr.h,0,0,hdr.w,hdr.h,GL_COLOR_BUFFER_BIT,GL_NEAREST);
    }
    finish(f,targetFbo);
    glBindSampler(2,0);
    glBindBufferBase(GL_UNIFORM_BUFFER,0,0);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER,0);
    glActiveTexture(GL_TEXTURE0);
    glUseProgram(0);
}

bool Renderer::initialize(QString &error)
{
    if (initialized) return true;
    if (!initializeOpenGLFunctions()) {
        error = QStringLiteral("OpenGL 3.3 Core is unavailable for the dial.");
        return false;
    }
    initialized = true;
    glGetIntegerv(GL_MAX_SAMPLES,&maxSamples);
    glGetIntegerv(GL_MAX_TEXTURE_SIZE,&maxTextureSize);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
    glPixelStorei(GL_UNPACK_ALIGNMENT,1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
    scene.initialize();
    programsInit();
    geometry();
    textures();
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER,0);
    glUseProgram(0);
    return true;
}
Renderer::~Renderer()
{
    if (!initialized || !QOpenGLContext::currentContext()) return;
    releaseSized();
    release(shadow);
    release(pool);
    const GLuint ids[] = {prn,model,labels,raster};
    glDeleteTextures(4,ids);
    glDeleteSamplers(1,&comparison);
    glDeleteVertexArrays(int(arrays.size()),arrays.data());
    glDeleteBuffers(int(buffers.size()),buffers.data());
    for (auto &row : programs) for (auto &p : row) if (p.id) glDeleteProgram(p.id);
}
} // namespace fleet_dial

struct DialRenderer::Impl : fleet_dial::Renderer {};
DialRenderer::DialRenderer() = default;
DialRenderer::~DialRenderer() = default;
bool DialRenderer::initialize(QString &error)
{
    if (renderer_) return true;
    auto instance = std::make_unique<Impl>();
    if (!instance->initialize(error)) return false;
    renderer_ = std::move(instance);
    return true;
}
void DialRenderer::render(const StageFrame &frame, unsigned targetFbo)
{
    renderer_->render(frame,targetFbo);
}
