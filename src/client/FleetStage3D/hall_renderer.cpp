#include "hall_renderer.h"
#include "hall_devices.h"

#include <QFile>
#include <QFontMetricsF>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QOpenGLContext>
#include <QOpenGLFunctions_3_3_Core>
#include <QPainter>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>

namespace fleet_hall {
namespace {
enum Unit {
    Prn, Model, ShadowCompare, ShadowDepth, AO, Pool, Reflection, EnvDay, EnvNight,
    ProbeDay, ProbeNight, Chamber, FloorDay, FloorNight, Digit, Foot, Tex, Tex2, Bloom, Dof,
    UnitCount
};
constexpr const char *uniforms[UnitCount]={
    "uPrn","uModel","uShC","uShD","uAO","uPool","uRefl","uEnvD","uEnvN","uPrbD",
    "uPrbN","uCham","uFlD","uFlN","uDigit","uFoot","uTex","uTex2","uBloom","uDof"
};
enum class Pass { Main, Pre, Reflection, Shadow };
constexpr const char *passNames[]={"main","pre","refl","shadow"};
struct Quality {
    int pixels, samples, taps;
    float reflection, fog, threshold;
    bool ao, dof;
};
constexpr Quality levels[]={
    {900000,2,6,0,0,150,false,false},
    {1600000,4,12,.34f,.22f,90,true,true},
    {2600000,4,18,.50f,.25f,64,true,true},
    {0,4,26,.75f,.30f,40,true,true}
};
struct Mesh {
    GLuint vao{};
    GLsizei count{};
    size_t offset{};
};
struct HallSection {
    Mesh mesh;
    QVector3D center;
    QVector3D extent;
};
struct Target {
    int w{},h{};
    GLuint fbo{},texture{},color{},depth{};
};
struct Program {
    GLuint id{},vert{},frag{};
    GLint par{-1},par2{-1},cap{-1},iv{-1},evp{-1},dir{-1},opening{-1};
};
struct Look {
    float sun{}, led{}, sky{}, exposure{}, bloom{}, vignette{}, grain{}, sat{};
    void mix(float k,float elevation)
    {
        sun=1.7f*k*k*(1-.72f*smooth(Tau*66/360,Tau*88/360,elevation));
        led=std::lerp(46.f,62.f,k); sky=std::lerp(2.7f,1.f,k);
        exposure=2.5f*std::pow(1.12f/2.5f,k);
        bloom=std::lerp(.06f,.045f,k); vignette=std::lerp(.40f,.24f,k);
        grain=std::lerp(.016f,.010f,k); sat=std::lerp(1.04f,1.08f,k);
    }
};
[[noreturn]] void fail(const std::string &reason)
{
    throw std::runtime_error("Hall: "+reason);
}
QByteArray read(const std::string &name, qsizetype expected=-1)
{
    QFile file(QStringLiteral(":/stage/hall/")+QString::fromStdString(name));
    if (!file.open(QIODevice::ReadOnly)) fail("missing "+name);
    auto data=file.readAll();
    if (data.isEmpty() || (expected>=0 && data.size()!=expected)) fail("incorrect size "+name);
    return data;
}
template<size_t N>
std::array<float,N> floats(QJsonValue value)
{
    const auto a=value.toArray();
    if (a.size()!=qsizetype(N)) fail("invalid numeric metadata");
    std::array<float,N> result{};
    for (size_t i=0;i<N;++i) result[i]=float(a.at(i).toDouble());
    return result;
}

// Invert the film curve to match the UI canvas after grading.
QVector3D ungrade(float k, const Look &look, const std::array<float,4> &curve)
{
    const QVector3D night(.0070f,.0060f,.0052f), day(.723f,.701f,.651f);
    const QVector3D sh(std::lerp(.965f,.955f,k),1,std::lerp(1.045f,1.065f,k));
    const QVector3D hi(std::lerp(1.045f,1.05f,k),1,std::lerp(.92f,.90f,k));
    const QVector3D lift(std::lerp(.0040f,.0050f,k),std::lerp(.0044f,.0052f,k),std::lerp(.0058f,.0056f,k));
    const QVector3D weights(.2126f,.7152f,.0722f);
    QVector3D dest;
    for (int c=0;c<3;++c) dest[c]=std::pow(std::lerp(std::pow(night[c],1/2.2f),std::pow(day[c],1/2.2f),k),2.2f);
    auto value=dest;
    for (int i=0;i<60;++i) {
        auto q=value*look.exposure;
        const float l=QVector3D::dotProduct(q,weights);
        for (int c=0;c<3;++c) {
            const float z=std::pow(std::max(0.f,std::lerp(q[c],l,.10f)),curve[0]);
            q[c]=z/(std::pow(z,curve[1])*curve[2]+curve[3]);
        }
        const float y=QVector3D::dotProduct(q,weights);
        const float w=smooth(.02f,.62f,y);
        for (int c=0;c<3;++c) {
            const float a=y+(q[c]*std::lerp(sh[c],hi[c],w)-y)*look.sat;
            const float g=a*(1-lift[c])+lift[c];
            value[c]=std::clamp(value[c]*std::pow(dest[c]/std::max(1e-5f,g),.8f),1e-6f,60.f);
        }
    }
    return value;
}
QImage digits()
{
    QImage image(1280,256,QImage::Format_Grayscale8);
    image.fill(0);
    QPainter p(&image);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.setPen(Qt::white);
    QFont font(QStringLiteral("Fleet Latin"));
    font.setPixelSize(340);
    font.setWeight(QFont::DemiBold);
    font.setHintingPreference(QFont::PreferNoHinting);
    p.setFont(font);
    const QFontMetricsF metrics(font);
    const auto width=std::max(1.,metrics.horizontalAdvance(QStringLiteral("0")));
    for (int i=0;i<10;++i) {
        const auto number=QString::number(i);
        p.save();
        p.translate(i*128+64,250);
        p.scale(std::min(1.,122./width),1);
        p.drawText(QPointF(-metrics.horizontalAdvance(number)/2,0),number);
        p.restore();
    }
    p.end();
    return image;
}
} // namespace

class Renderer final : protected QOpenGLFunctions_3_3_Core {
public:
    ~Renderer();
    void initialize();
    void render(const StageFrame &frame, GLuint output);
private:
    bool initialized_{}, envReady_{};
    int tier_{-1}, maxTexture_{}, maxSamples_{}, maxRenderbuffer_{};
    Quality quality_{};
    Look look_;
    float previousK_{-1}, sunDiameter_{}, sunRange_{}, anisotropy_{};
    std::array<float,3> sun_{};
    std::array<float,16> sunVP_{};
    std::array<float,4> curve_{};
    QVector3D bg_;
    Devices devices_;
    QJsonObject metadata_;
    std::map<std::string,Program,std::less<>> programs_;
    struct ScenePrograms { const Program *mach{}, *deck{}, *print{}, *hall{}, *floor{}, *tube{}; };
    std::array<ScenePrograms,4> passes_{};
    std::vector<GLuint> vaos_,buffers_,textures_;
    std::array<GLuint,UnitCount> unitTextures_{};
    GLuint sampler_{}, uniformBuffer_{}, instanceBuffer_{}, emptyVao_{}, poolVao_{}, poolBuffer_{};
    Mesh hi_,lo_,glass_,hall_,roof_,lights_,deck_,floor_,tube_;
    std::vector<HallSection> sections_;
    std::vector<GLsizei> sectionCounts_;
    std::vector<const void *> sectionOffsets_;
    // Only the lower-resolution, view-dependent auxiliary passes may be
    // reused. Main geometry, live print heads, highlights and the UI remain
    // full rate. Any camera/input or lighting change invalidates this cache.
    struct AuxiliaryView {
        QMatrix4x4 vp;
        int revision{-1}, selection{}, hovered{}, doorId{}, bedSerial{};
        float daylight{}, door{}, age{};
        bool valid{};
    } auxiliary_;
    std::array<Mesh,4> wall_{},cap_{};
    Target pool_,shadow_,hdr_,ms_,pre_,ao_,ao2_,refl_,fog_,fog2_,comp_,dof_,dof2_;
    std::array<Target,6> bloom_{};
    int bloomCount_{};
    GLuint captureFbo_{},captureDepth_{};

    void buildPrograms();
    void configure(Program &p);
    const Program &use(const char *name);
    void buildMeshes();
    GLuint vao();
    GLuint buffer(GLenum type,GLsizeiptr size,const void *data,GLenum usage=GL_STATIC_DRAW);
    void attribute(GLuint index,GLint size,int stride,size_t offset,GLenum type=GL_FLOAT);
    Mesh mesh(const std::string &key,bool ao=false);
    std::array<Mesh,4> grid(int w,int h,std::initializer_list<std::pair<int,int>> steps,bool tube=false);
    void buildTextures();
    GLuint texture(GLenum type,GLint filter);
    void bind(Unit unit,GLuint id,GLenum type=GL_TEXTURE_2D);
    void bindStatic();
    void restore(GLuint output);
    void freeTarget(Target &t);
    void freeTransient();
    void target(Target &t,int w,int h,bool depth=false,bool mip=false,bool normalized=false,bool nearest=false);
    void resize(const StageFrame &frame);
    void checkTarget(const char *name);
    void into(const Target &t);
    void frameBlock(const StageFrame &f,const Target &t,bool noAO=false,bool noRefl=false,int capture=-1);
    void draw(const Mesh &mesh,int count=-1,int list=0,int start=0);
    void drawHall(const StageFrame &frame,Pass pass);
    void fullscreen();
    void scene(const StageFrame &f,Pass pass);
    void captureEnvironment(const StageFrame &f);
    void renderShadow(const StageFrame &f);
    void renderPool(const StageFrame &f);
    void renderDepth(const StageFrame &f);
    void renderColor(const StageFrame &f);
    void post(const StageFrame &f,GLuint output,bool refreshFog);
    void blur(const Target &source,const Target &scratch,float radius);
    void check(const char *step);
};

void Renderer::initialize()
{
    if (!initializeOpenGLFunctions()) fail("OpenGL 3.3 Core unavailable");
    initialized_=true;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE,&maxTexture_);
    glGetIntegerv(GL_MAX_SAMPLES,&maxSamples_);
    glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE,&maxRenderbuffer_);
    GLint units=0;
    glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&units);
    if (units<32 || maxTexture_<1280) fail("insufficient texture limits");
    if (QOpenGLContext::currentContext()->hasExtension("GL_EXT_texture_filter_anisotropic"))
        glGetFloatv(0x84FF,&anisotropy_);
    glPixelStorei(GL_UNPACK_ALIGNMENT,1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
    metadata_=QJsonDocument::fromJson(read("meta.json")).object();
    const auto matrix=metadata_["sunMatrix"].toObject();
    sunVP_=floats<16>(matrix["VP"]);
    sun_=floats<3>(metadata_["sun"]);
    curve_=floats<4>(metadata_["curve"]);
    sunDiameter_=float(matrix["d"].toDouble());
    sunRange_=float(matrix["range"].toDouble());
    if (sunDiameter_<=0 || sunRange_<=0) fail("invalid sunlight matrix");
    auto &profiles=devices_.profiles;
    const auto models=metadata_["models"].toArray();
    profiles.count=int(models.size());
    if (profiles.count<=0 || profiles.count>MaxProfiles) fail("invalid contour metadata");
    for (const auto &entry : models) {
        const auto m=entry.toObject();
        const int i=m["k"].toInt(-1);
        if (i<0 || i>=profiles.count) fail("invalid contour index");
        profiles.heights[i]=float(m["height"].toDouble());
        profiles.hardness[i]=float(m["hard"].toDouble());
        profiles.hollow[i]=m["hollow"].toBool()?1.f:0.f;
    }
    profiles.table.resize(Columns*Rows*MaxProfiles*4);
    const auto bytes=profiles.table.size()*sizeof(float);
    const auto contours=read("model.bin",bytes);
    std::memcpy(profiles.table.data(),contours.constData(),bytes);
    uniformBuffer_=buffer(GL_UNIFORM_BUFFER,96*sizeof(float),nullptr,GL_DYNAMIC_DRAW);
    buildPrograms();
    check("initialization");
}

void Renderer::buildPrograms()
{
    // Submit all variants before checking link status. Let the driver compile
    // while static mesh buffers and baked maps are being uploaded.
    auto compile=[&](GLenum type,const std::string &path) {
        const auto source=read(path);
        const char *text=source.constData();
        const auto id=glCreateShader(type);
        glShaderSource(id,1,&text,nullptr);
        glCompileShader(id);
        return id;
    };
    auto submit=[&](const std::string &name,const std::string &pass) {
        const auto key=name+"."+pass;
        auto &p=programs_[key];
        p.id=glCreateProgram();
        p.vert=compile(GL_VERTEX_SHADER,(pass=="ultra"?name+".main":key)+".vert");
        p.frag=compile(GL_FRAGMENT_SHADER,key+".frag");
        glAttachShader(p.id,p.vert);
        glAttachShader(p.id,p.frag);
        glLinkProgram(p.id);
    };
    for (const auto &entry : metadata_["programs"].toArray()) {
        const auto item=entry.toArray();
        submit(item.at(0).toString().toStdString(),item.at(1).toString().toStdString());
    }
    submit("fog","ultra");
    submit("dof","ultra");
    buildMeshes();
    buildTextures();

    for (auto &[key,p] : programs_) {
        GLint ok=0;
        glGetProgramiv(p.id,GL_LINK_STATUS,&ok);
        if (!ok) {
            std::string msg=key;
            char log[2048]{};
            for (const GLuint shader : {p.vert,p.frag}) {
                glGetShaderInfoLog(shader,sizeof(log),nullptr,log);
                msg+=log;
            }
            glGetProgramInfoLog(p.id,sizeof(log),nullptr,log);
            fail(msg+log);
        }
        for (const GLuint shader : {p.vert,p.frag}) {
            glDetachShader(p.id,shader);
            glDeleteShader(shader);
        }
        p.vert=p.frag=0;
        configure(p);
    }
    for (size_t i=0;i<passes_.size();++i) {
        auto get=[&](const char *n) { return &programs_.at(std::string(n)+"."+passNames[i]); };
        passes_[i]={get("mach"),get("deck"),get("print"),get("hall"),
                    i<2?get("floor"):nullptr,i<2?get("tube"):nullptr};
    }
    glUseProgram(0);
}

void Renderer::configure(Program &p)
{
    glUseProgram(p.id);
    const GLuint block=glGetUniformBlockIndex(p.id,"Frame");
    if (block!=GL_INVALID_INDEX) {
        GLint size=0;
        glGetActiveUniformBlockiv(p.id,block,GL_UNIFORM_BLOCK_DATA_SIZE,&size);
        if (size!=384) fail("incompatible Frame layout");
        glUniformBlockBinding(p.id,block,0);
    }
    const auto loc=[&](const char *name) { return glGetUniformLocation(p.id,name); };
    for (int i=0;i<UnitCount;++i) glUniform1i(loc(uniforms[i]),i);
    const auto hall=metadata_["hall"].toObject(),machine=metadata_["machine"].toObject();
    const auto probe=hall["probe"].toObject(), floor=hall["floor"].toObject();
    glUniform4f(loc("uBake"),probe["sd"].toDouble(),probe["sn"].toDouble(),0,0);
    glUniform4f(loc("uFlS"),floor["sd"].toDouble(),floor["sn"].toDouble(),0,0);
    glUniform1f(loc("uChamS"),machine["chamber"].toObject()["s"].toDouble());
    glUniform1f(loc("uFootS"),machine["foot"].toObject()["s"].toDouble());
    float zones[16]{};
    for (int i=0;i<4;++i) { zones[i*4]=zoneX(i); zones[i*4+1]=zoneZ(i); }
    glUniform4fv(loc("uZones[0]"),4,zones);
    glUniform4f(loc("uZDim"),6.21f,4.21f,0,0);
    glUniform4f(loc("uPitch"),PitchX,PitchZ,.66f,.44f);
    glUniform1fv(loc("uHollow[0]"),MaxProfiles,devices_.profiles.hollow.data());
    glUniform3fv(loc("uStock[0]"),8,floats<24>(metadata_["stock"]).data());
    glUniform4fv(loc("uCrv"),1,curve_.data());
    p.par=loc("uPar"); p.par2=loc("uPar2"); p.cap=loc("uCap");
    p.iv=loc("uIV"); p.evp=loc("uEVP"); p.dir=loc("uDir");
    p.opening=loc("uOpening");
}
const Program &Renderer::use(const char *name)
{
    const auto &p=programs_.find(name)->second;
    glUseProgram(p.id);
    return p;
}

GLuint Renderer::vao()
{
    GLuint id;
    glGenVertexArrays(1,&id);
    vaos_.push_back(id);
    glBindVertexArray(id);
    return id;
}
GLuint Renderer::buffer(GLenum type, GLsizeiptr size, const void *data, GLenum usage)
{
    GLuint id;
    glGenBuffers(1,&id);
    buffers_.push_back(id);
    glBindBuffer(type,id);
    glBufferData(type,size,data,usage);
    return id;
}
void Renderer::attribute(GLuint index,GLint size,int stride,size_t offset,GLenum type)
{
    glEnableVertexAttribArray(index);
    glVertexAttribPointer(index,size,type,type==GL_UNSIGNED_BYTE,stride,reinterpret_cast<const void *>(offset));
}
Mesh Renderer::mesh(const std::string &key,bool ao)
{
    const auto vertices=read(key+".vbo"),indices=read(key+".ibo");
    if (vertices.size()%40 || indices.size()%12) fail("corrupt "+key+" mesh");
    const auto id=vao();
    buffer(GL_ARRAY_BUFFER,vertices.size(),vertices.constData());
    attribute(0,3,40,0); attribute(1,3,40,12); attribute(2,4,40,24);
    if (ao) {
        const auto values=read(key+".ao",vertices.size()/40);
        buffer(GL_ARRAY_BUFFER,values.size(),values.constData());
        attribute(3,1,1,0,GL_UNSIGNED_BYTE);
    }
    buffer(GL_ELEMENT_ARRAY_BUFFER,indices.size(),indices.constData());
    return {id,GLsizei(indices.size()/4),0};
}
std::array<Mesh,4> Renderer::grid(int w,int h,std::initializer_list<std::pair<int,int>> steps,bool tube)
{
    constexpr float fractions[]={0,.4f,.7f,.86f,.93f,.98f,1};
    std::vector<float> vertices;
    vertices.reserve((w+1)*(h+1)*2);
    for (int j=0;j<=h;++j) for (int i=0;i<=w;++i) {
        vertices.push_back(tube?float(i)/w:float(i));
        vertices.push_back(tube?Tau*j/h:h==6?fractions[j]:float(j));
    }
    const auto id=vao();
    buffer(GL_ARRAY_BUFFER,vertices.size()*sizeof(float),vertices.data());
    attribute(0,2,8,0);
    std::vector<GLuint> indices;
    std::array<Mesh,4> result{};
    int level=0;
    for (const auto &[sx,sy] : steps) {
        const size_t from=indices.size();
        for (int j=0;j<h;j+=sy) for (int i=0;i<w;i+=sx) {
            const GLuint a=j*(w+1)+i, b=a+sx, c=std::min(j+sy,h)*(w+1)+i, d=c+sx;
            indices.insert(indices.end(),{a,c,b,b,c,d});
        }
        result[level++]={id,GLsizei(indices.size()-from),from*sizeof(GLuint)};
    }
    buffer(GL_ELEMENT_ARRAY_BUFFER,indices.size()*sizeof(GLuint),indices.data());
    return result;
}
void Renderer::buildMeshes()
{
    hi_=mesh("hi",true); lo_=mesh("lo",true); glass_=mesh("glass");
    hall_=mesh("hall"); roof_=mesh("roof"); lights_=mesh("lights"); deck_=mesh("deck"); floor_=mesh("floor");
    // Additional work bays share the hall's VAO. Store contiguous index
    // ranges once and keep the complete mesh for shadows and reflections.
    const auto parts=metadata_["perimeter"].toArray();
    if(!parts.isEmpty()) {
        int first=parts.first().toObject()["first"].toInt(-1);
        if(first<=0 || first>hall_.count || first%3)fail("invalid perimeter base");
        for(const auto &part : parts) {
            const auto map=part.toObject();
            const auto a=floats<3>(map["min"]), b=floats<3>(map["max"]);
            const QVector3D lo(a[0],a[1],a[2]),hi(b[0],b[1],b[2]);
            const int count=map["count"].toInt();
            if(map["first"].toInt(-1)!=first || count<=0 || count%3 || count>hall_.count-first)
                fail("invalid perimeter range");
            sections_.push_back({{hall_.vao,count,size_t(first)*sizeof(GLuint)},(lo+hi)*.5f,(hi-lo)*.5f});
            first+=count;
        }
        if(first!=hall_.count)fail("incomplete perimeter coverage");
        sectionCounts_.reserve(sections_.size()+1);
        sectionOffsets_.reserve(sections_.size()+1);
    }
    wall_=grid(Columns,Rows-1,{{1,1},{2,2},{4,3},{8,7}});
    cap_=grid(Columns,6,{{1,1},{2,1},{4,2},{8,3}});
    tube_=grid(40,6,{{1,1}},true)[0];
    instanceBuffer_=buffer(GL_ARRAY_BUFFER,sizeof(devices_.instances),nullptr,GL_DYNAMIC_DRAW);
    emptyVao_=vao();
    poolVao_=vao();
    constexpr float quad[]={-1,-1,1,-1,-1,1,1,1};
    buffer(GL_ARRAY_BUFFER,sizeof(quad),quad);
    attribute(0,2,8,0);
    poolBuffer_=buffer(GL_ARRAY_BUFFER,sizeof(devices_.pool),nullptr,GL_DYNAMIC_DRAW);
    attribute(1,4,32,0); attribute(2,4,32,16);
    glVertexAttribDivisor(1,1); glVertexAttribDivisor(2,1);
    glBindVertexArray(0);
    check("meshes");
}

GLuint Renderer::texture(GLenum type,GLint filter)
{
    GLuint id;
    glGenTextures(1,&id);
    textures_.push_back(id);
    glActiveTexture(GL_TEXTURE31);
    glBindTexture(type,id);
    glTexParameteri(type,GL_TEXTURE_MIN_FILTER,filter);
    glTexParameteri(type,GL_TEXTURE_MAG_FILTER,filter==GL_NEAREST?GL_NEAREST:GL_LINEAR);
    glTexParameteri(type,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(type,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    if (type!=GL_TEXTURE_2D) glTexParameteri(type,GL_TEXTURE_WRAP_R,GL_CLAMP_TO_EDGE);
    return id;
}
void Renderer::bind(Unit unit,GLuint id,GLenum type)
{
    glActiveTexture(GL_TEXTURE0+unit);
    glBindTexture(type,id);
}
void Renderer::buildTextures()
{
    const auto hall=metadata_["hall"].toObject(),machine=metadata_["machine"].toObject();
    unitTextures_[Prn]=texture(GL_TEXTURE_2D,GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,DevicePixels,Count,0,GL_RGBA,GL_FLOAT,nullptr);
    unitTextures_[Model]=texture(GL_TEXTURE_2D_ARRAY,GL_NEAREST);
    glTexImage3D(GL_TEXTURE_2D_ARRAY,0,GL_RGBA32F,Columns,Rows,MaxProfiles,0,
                 GL_RGBA,GL_FLOAT,devices_.profiles.table.data());
    const auto dims=hall["probe"].toObject()["n"].toArray();
    const int nx=dims.at(0).toInt(),ny=dims.at(1).toInt()*6,nz=dims.at(2).toInt();
    const int chamber=machine["chamber"].toObject()["n"].toInt();
    const int foot=machine["foot"].toObject()["n"].toInt();
    for (auto unit : {ProbeDay,ProbeNight}) {
        const auto data=read(unit==ProbeDay?"prbD.bin":"prbN.bin",nx*ny*nz*3);
        unitTextures_[unit]=texture(GL_TEXTURE_3D,GL_LINEAR);
        glTexImage3D(GL_TEXTURE_3D,0,GL_RGB8,nx,ny,nz,0,GL_RGB,GL_UNSIGNED_BYTE,data.constData());
    }
    unitTextures_[Chamber]=texture(GL_TEXTURE_3D,GL_LINEAR);
    glTexImage3D(GL_TEXTURE_3D,0,GL_RG8,chamber,chamber*6,chamber,0,GL_RG,GL_UNSIGNED_BYTE,
                 read("cham.bin",chamber*chamber*chamber*12).constData());
    unitTextures_[Foot]=texture(GL_TEXTURE_2D,GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D,0,GL_R8,foot,foot,0,GL_RED,GL_UNSIGNED_BYTE,read("foot.bin",foot*foot).constData());
    for (auto unit : {FloorDay,FloorNight}) {
        const auto image=QImage::fromData(read(unit==FloorDay?"flD.png":"flN.png"),"PNG")
                         .convertToFormat(QImage::Format_RGBA8888);
        if (image.isNull()) fail("cannot decode floor light map");
        unitTextures_[unit]=texture(GL_TEXTURE_2D,GL_LINEAR);
        glTexImage2D(GL_TEXTURE_2D,0,unit==FloorDay?GL_RGBA8:GL_RGB8,image.width(),image.height(),0,GL_RGBA,GL_UNSIGNED_BYTE,image.constBits());
    }
    const auto atlas=digits();
    unitTextures_[Digit]=texture(GL_TEXTURE_2D,GL_LINEAR_MIPMAP_LINEAR);
    glTexImage2D(GL_TEXTURE_2D,0,GL_R8,atlas.width(),atlas.height(),0,GL_RED,GL_UNSIGNED_BYTE,atlas.constBits());
    glGenerateMipmap(GL_TEXTURE_2D);
    target(pool_,1024,752,false,true);
    unitTextures_[Pool]=pool_.texture;
    for (auto unit : {EnvDay,EnvNight}) {
        unitTextures_[unit]=texture(GL_TEXTURE_CUBE_MAP,GL_LINEAR_MIPMAP_LINEAR);
        for (int face=0;face<6;++face)
            glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X+face,0,GL_RGBA16F,128,128,0,GL_RGBA,GL_HALF_FLOAT,nullptr);
        glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
    }
    glGenSamplers(1,&sampler_);
    glSamplerParameteri(sampler_,GL_TEXTURE_COMPARE_MODE,GL_COMPARE_REF_TO_TEXTURE);
    glSamplerParameteri(sampler_,GL_TEXTURE_COMPARE_FUNC,GL_LEQUAL);
    glSamplerParameteri(sampler_,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glSamplerParameteri(sampler_,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glSamplerParameteri(sampler_,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glSamplerParameteri(sampler_,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    check("baked maps");
}

void Renderer::bindStatic()
{
    // Qt Quick and the dial render into the same context. No GL binding is
    // assumed to survive across frames, including Qt's separate sampler objects.
    for (int i=0;i<UnitCount;++i) glBindSampler(i,i==ShadowCompare?sampler_:0);
    glBindBufferBase(GL_UNIFORM_BUFFER,0,uniformBuffer_);
    for (auto unit : {Prn,ShadowCompare,ShadowDepth,Pool,FloorDay,FloorNight,Digit,Foot})
        bind(unit,unitTextures_[unit]);
    for (auto unit : {ProbeDay,ProbeNight,Chamber}) bind(unit,unitTextures_[unit],GL_TEXTURE_3D);
    for (auto unit : {EnvDay,EnvNight}) bind(unit,unitTextures_[unit],GL_TEXTURE_CUBE_MAP);
    bind(Model,unitTextures_[Model],GL_TEXTURE_2D_ARRAY);
    bind(AO,ao2_.texture);
    bind(Reflection,refl_.texture);
    bind(Dof,0);
}
void Renderer::restore(GLuint output)
{
    glBindFramebuffer(GL_FRAMEBUFFER,output);
    glBindSampler(ShadowCompare,0);
    glBindBufferBase(GL_UNIFORM_BUFFER,0,0);
    glBindBuffer(GL_ARRAY_BUFFER,0);
    glBindVertexArray(0);
    glUseProgram(0);
    glActiveTexture(GL_TEXTURE0);
    glPixelStorei(GL_UNPACK_ALIGNMENT,4);
    glDisable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
}

void Renderer::check(const char *step)
{
    if (const auto error=glGetError()) fail(std::string(step)+" GL error "+std::to_string(error));
}
void Renderer::checkTarget(const char *name)
{
    const auto result=glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (result!=GL_FRAMEBUFFER_COMPLETE) fail(std::string(name)+" FBO error "+std::to_string(result));
}
void Renderer::into(const Target &t)
{
    glBindFramebuffer(GL_FRAMEBUFFER,t.fbo);
    glViewport(0,0,t.w,t.h);
}
void Renderer::freeTarget(Target &t)
{
    if (t.texture) glDeleteTextures(1,&t.texture);
    if (t.fbo) glDeleteFramebuffers(1,&t.fbo);
    if (t.color) glDeleteRenderbuffers(1,&t.color);
    if (t.depth) glDeleteRenderbuffers(1,&t.depth);
    t={};
}
void Renderer::freeTransient()
{
    auxiliary_.valid=false;
    if(!ms_.color) ms_={}; // borrowed from StagePainter
    for (auto *t : {&hdr_,&ms_,&pre_,&ao_,&ao2_,&refl_,&fog_,&fog2_,&comp_,&dof_,&dof2_}) freeTarget(*t);
    for (auto &t : bloom_) freeTarget(t);
    bloomCount_=0;
}
Renderer::~Renderer()
{
    if (!initialized_ || !QOpenGLContext::currentContext()) return;
    freeTransient();
    freeTarget(pool_); freeTarget(shadow_);
    if (captureFbo_) glDeleteFramebuffers(1,&captureFbo_);
    if (captureDepth_) glDeleteRenderbuffers(1,&captureDepth_);
    for (const auto &[key,p] : programs_) {
        if (p.vert) glDeleteShader(p.vert);
        if (p.frag) glDeleteShader(p.frag);
        if (p.id) glDeleteProgram(p.id);
    }
    if (sampler_) glDeleteSamplers(1,&sampler_);
    glDeleteTextures(GLsizei(textures_.size()),textures_.data());
    glDeleteBuffers(GLsizei(buffers_.size()),buffers_.data());
    glDeleteVertexArrays(GLsizei(vaos_.size()),vaos_.data());
}
void Renderer::target(Target &t,int w,int h,bool depth,bool mip,bool normalized,bool nearest)
{
    t.w=std::max(1,w); t.h=std::max(1,h);
    glGenTextures(1,&t.texture);
    glActiveTexture(GL_TEXTURE31);
    glBindTexture(GL_TEXTURE_2D,t.texture);
    glTexImage2D(GL_TEXTURE_2D,0,normalized?GL_RGBA8:GL_RGBA16F,t.w,t.h,0,GL_RGBA,
                 normalized?GL_UNSIGNED_BYTE:GL_HALF_FLOAT,nullptr);
    const GLint filter=nearest?GL_NEAREST:GL_LINEAR;
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,mip?GL_LINEAR_MIPMAP_LINEAR:filter);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,filter);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1,&t.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER,t.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,t.texture,0);
    if (depth) {
        glGenRenderbuffers(1,&t.depth);
        glBindRenderbuffer(GL_RENDERBUFFER,t.depth);
        glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT24,t.w,t.h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,t.depth);
    }
    checkTarget("scene target");
}

void Renderer::resize(const StageFrame &f)
{
    const int tier=std::clamp(f.tier,0,3);
    const auto q=levels[tier];
    const int width=f.size.width(),height=f.size.height();
    double scale=std::min(double(f.scale),double(std::min(maxTexture_,maxRenderbuffer_))/std::max(width,height));
    if (q.pixels) scale*=std::min(1.,std::sqrt(q.pixels/(double(width)*height)));
    const int w=std::max(16,int(std::lround(width*scale))),h=std::max(16,int(std::lround(height*scale)));
    if (tier_==tier && hdr_.w==w && hdr_.h==h) return;
    freeTransient();
    tier_=tier; quality_=q;
    if (anisotropy_>1) {
        bind(Digit,unitTextures_[Digit]);
        glTexParameterf(GL_TEXTURE_2D,0x84FE,std::min(anisotropy_,tier==3?16.f:8.f));
    }
    target(hdr_,w,h);
    ms_.w=w; ms_.h=h;
    if(f.sharedMsaa) ms_.fbo=f.sharedMsaa;
    else {
        glGenFramebuffers(1,&ms_.fbo);
        into(ms_);
        auto attachment=[&](GLuint &id,GLenum format,GLenum point) {
            glGenRenderbuffers(1,&id);
            glBindRenderbuffer(GL_RENDERBUFFER,id);
            glRenderbufferStorageMultisample(GL_RENDERBUFFER,std::min(q.samples,maxSamples_),format,w,h);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER,point,GL_RENDERBUFFER,id);
        };
        attachment(ms_.color,GL_RGBA16F,GL_COLOR_ATTACHMENT0);
        attachment(ms_.depth,GL_DEPTH_COMPONENT24,GL_DEPTH_ATTACHMENT);
        checkTarget("HDR MSAA");
    }
    const int hw=w/2,hh=h/2;
    if (q.ao || q.fog) target(pre_,hw,hh,true,false,false,true);
    if (q.ao) {
        target(ao_,hw,hh,false,false,true);
        target(ao2_,hw,hh,false,false,true);
    }
    if (q.reflection) target(refl_,int(w*q.reflection),int(h*q.reflection),true,true);
    if (q.fog) {
        target(fog_,int(w*q.fog),int(h*q.fog));
        target(fog2_,fog_.w,fog_.h);
    }
    target(comp_,w,h);
    if (q.dof) { target(dof_,hw,hh); target(dof2_,hw,hh); }
    for (int bw=hw,bh=hh;bw>4 && bh>4 && bloomCount_<6;bw/=2,bh/=2)
        target(bloom_[bloomCount_++],bw,bh);
    const int size=std::min(tier>1?4096:2048,maxTexture_);
    if (shadow_.w!=size) {
        freeTarget(shadow_);
        shadow_.w=shadow_.h=size;
        glGenTextures(1,&shadow_.texture);
        glActiveTexture(GL_TEXTURE31);
        glBindTexture(GL_TEXTURE_2D,shadow_.texture);
        glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT24,size,size,0,GL_DEPTH_COMPONENT,GL_UNSIGNED_INT,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glGenFramebuffers(1,&shadow_.fbo);
        into(shadow_);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,shadow_.texture,0);
        glDrawBuffer(GL_NONE); glReadBuffer(GL_NONE);
        checkTarget("solar depth");
        unitTextures_[ShadowCompare]=unitTextures_[ShadowDepth]=shadow_.texture;
        devices_.shadowDirty=true;
    }
    check("resizing framebuffers");
}

void Renderer::frameBlock(const StageFrame &f,const Target &t,bool noAO,bool noRefl,int capture)
{
    // std140 Frame is 4 column-major matrices followed by 8 vec4s.
    const float w=float(t.w), h=float(t.h);
    const float params[32]={
        f.eye.x(),f.eye.y(),f.eye.z(),std::fmod(f.time,3600.f),
        sun_[0],sun_[1],sun_[2],capture<0?look_.sun:float(capture),
        w,h,1/w,1/h,
        capture<0?f.k:float(capture),look_.led,capture<0?look_.sky:2.7f,.8f,
        1.f/shadow_.w,1.f/sunDiameter_,sunRange_,.035f,
        bg_.x(),bg_.y(),bg_.z(),1,
        HallX,HallZ,HallHeight,DeckY,
        quality_.reflection&&!noRefl?1.f:0.f,quality_.ao&&!noAO?1.f:0.f,float(quality_.taps),0
    };
    float data[96];
    std::copy_n(f.vp.constData(),16,data);
    std::copy_n(f.view.constData(),16,data+16);
    std::copy_n(f.projection.constData(),16,data+32);
    std::copy_n(sunVP_.data(),16,data+48);
    std::copy_n(params,32,data+64);
    glBindBuffer(GL_UNIFORM_BUFFER,uniformBuffer_);
    glBufferSubData(GL_UNIFORM_BUFFER,0,sizeof(data),data);
}

void Renderer::draw(const Mesh &m,int count,int list,int start)
{
    if (count==0) return;
    glBindVertexArray(m.vao);
    const auto *offset=reinterpret_cast<const void *>(m.offset);
    if (count<0) {
        glDrawElements(GL_TRIANGLES,m.count,GL_UNSIGNED_INT,offset);
        return;
    }
    glBindBuffer(GL_ARRAY_BUFFER,instanceBuffer_);
    glEnableVertexAttribArray(7);
    glVertexAttribIPointer(7,1,GL_INT,0,reinterpret_cast<const void *>((list*Count+start)*sizeof(GLint)));
    glVertexAttribDivisor(7,1);
    glDrawElementsInstanced(GL_TRIANGLES,m.count,GL_UNSIGNED_INT,offset,count);
}
void Renderer::fullscreen()
{
    glBindVertexArray(emptyVao_);
    glDrawArrays(GL_TRIANGLES,0,3);
}
void Renderer::drawHall(const StageFrame &f,Pass pass)
{
    if(sections_.empty() || pass==Pass::Shadow) {draw(hall_);return;}
    // A reflected work bay may cast a visible image when the object itself
    // is outside the frustum, so test its mirrored bounds in that pass.
    std::array<QVector4D,6> planes;
    for(int i=0;i<3;++i){
        planes[2*i]=f.vp.row(3)+f.vp.row(i);
        planes[2*i+1]=f.vp.row(3)-f.vp.row(i);
    }
    sectionOffsets_.clear();
    sectionCounts_.clear();
    sectionOffsets_.push_back(nullptr);
    sectionCounts_.push_back(GLsizei(sections_.front().mesh.offset/sizeof(GLuint)));
    bool contiguous=true;
    for(const auto &s:sections_){
        auto c=s.center;
        if(pass==Pass::Reflection)c.setY(-c.y());
        const auto outside=[&](const QVector4D &p) {
            const QVector3D n(std::abs(p.x()),std::abs(p.y()),std::abs(p.z()));
            return p.w()+QVector3D::dotProduct(p.toVector3D(),c)+QVector3D::dotProduct(n,s.extent)<-.05f;
        };
        if(std::any_of(planes.begin(),planes.end(),outside)){contiguous=false;continue;}
        if(contiguous)sectionCounts_.back()+=s.mesh.count;
        else {
            sectionOffsets_.push_back(reinterpret_cast<const void *>(s.mesh.offset));
            sectionCounts_.push_back(s.mesh.count);
        }
        contiguous=true;
    }
    glBindVertexArray(hall_.vao);
    glMultiDrawElements(GL_TRIANGLES,sectionCounts_.data(),GL_UNSIGNED_INT,sectionOffsets_.data(),
                        GLsizei(sectionCounts_.size()));
}
void Renderer::scene(const StageFrame &f,Pass pass)
{
    const bool mirror=pass==Pass::Reflection, shadow=pass==Pass::Shadow;
    const auto &p=passes_[int(pass)];
    const auto &d=devices_;
    if (shadow) glDisable(GL_CULL_FACE);
    else { glEnable(GL_CULL_FACE); glCullFace(mirror?GL_FRONT:GL_BACK); }
    glUseProgram(p.mach->id);
    if (shadow) draw(lo_,Count,3);
    else if (mirror) draw(lo_,d.reflected,2);
    else { draw(hi_,d.high); draw(lo_,d.low,1); }
    glUseProgram(p.deck->id);
    draw(deck_);
    glDisable(GL_CULL_FACE);
    glUseProgram(p.print->id);
    for (int cap=0;cap<=1;++cap) {
        glUniform1f(p.print->cap,float(cap));
        const auto &m=cap?cap_:wall_;
        if (shadow) draw(m[3],Count,3);
        else if (mirror) draw(m[3],d.reflected,2);
        else {
            // The small print on a distant bed occupies only a fraction of
            // the enclosure's projected height. Reserve the densest profile
            // grids for close-ups. Instance indices are sorted front to back.
            const int n=std::min(d.nearCount,d.high);
            const int mid=std::clamp(d.mediumCount,n,d.high);
            draw(m[0],n);
            draw(m[1],mid-n,0,n);
            draw(m[2],d.high-mid,0,mid);
            draw(m[tier_?2:3],d.low,1);
        }
    }
    if (p.tube && d.high) { glUseProgram(p.tube->id); draw(tube_,d.high); }
    if (!shadow) glEnable(GL_CULL_FACE);
    glUseProgram(p.hall->id); drawHall(f,pass);
    // The former roof and the two closed sides are light occluders only.
    if (shadow) draw(roof_);
    else if(mirror) draw(lights_);
    if (p.floor) { glUseProgram(p.floor->id); draw(floor_); }
}
void Renderer::renderShadow(const StageFrame &f)
{
    into(shadow_);
    frameBlock(f,shadow_);
    glEnable(GL_DEPTH_TEST); glDepthMask(GL_TRUE); glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(1.5f,2.f);
    scene(f,Pass::Shadow);
    glDisable(GL_POLYGON_OFFSET_FILL);
    devices_.shadowDirty=false;
}
void Renderer::renderPool(const StageFrame &f)
{
    into(pool_);
    frameBlock(f,pool_);
    glClearColor(0,0,0,1); glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND); glBlendFunc(GL_ONE,GL_ONE);
    if (devices_.poolCount) {
        use("pool.main");
        glBindVertexArray(poolVao_);
        glBindBuffer(GL_ARRAY_BUFFER,poolBuffer_);
        glBufferSubData(GL_ARRAY_BUFFER,0,devices_.poolCount*8*sizeof(float),devices_.pool.data());
        glDrawArraysInstanced(GL_TRIANGLE_STRIP,0,4,devices_.poolCount);
    }
    glDisable(GL_BLEND); glEnable(GL_DEPTH_TEST);
    bind(Pool,pool_.texture);
    glGenerateMipmap(GL_TEXTURE_2D);
    devices_.poolDirty=false;
}

void Renderer::captureEnvironment(const StageFrame &f)
{
    const QVector3D axes[]={{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    const QVector3D up[]={{0,-1,0},{0,-1,0},{0,0,1},{0,0,-1},{0,-1,0},{0,-1,0}};
    QMatrix4x4 projection;
    projection.perspective(90,1,.05f,80);
    const QVector3D origin(0,2.6f,0);
    glGenFramebuffers(1,&captureFbo_);
    const Target capture{128,128,captureFbo_};
    into(capture);
    glGenRenderbuffers(1,&captureDepth_);
    glBindRenderbuffer(GL_RENDERBUFFER,captureDepth_);
    glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT24,128,128);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,captureDepth_);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    bind(EnvDay,0,GL_TEXTURE_CUBE_MAP);
    bind(EnvNight,0,GL_TEXTURE_CUBE_MAP);
    for (auto unit : {EnvDay,EnvNight}) {
        const bool day=unit==EnvDay;
        const auto map=unitTextures_[unit];
        frameBlock(f,capture,true,true,day?1:0);
        if (day) glClearColor(.17f,.16f,.145f,1);
        else glClearColor(.0045f,.0055f,.0085f,1);
        for (int face=0;face<6;++face) {
            QMatrix4x4 view;
            view.lookAt(origin,origin+axes[face],up[face]);
            const auto vp=projection*view;
            glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_CUBE_MAP_POSITIVE_X+face,map,0);
            checkTarget("environment");
            glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
            glUniformMatrix4fv(use("hall.env").evp,1,GL_FALSE,vp.constData());
            draw(hall_); draw(roof_);
            glUniformMatrix4fv(use("envfloor.main").evp,1,GL_FALSE,vp.constData());
            draw(floor_);
        }
        glActiveTexture(GL_TEXTURE31);
        glBindTexture(GL_TEXTURE_CUBE_MAP,map);
        glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
    }
    glDeleteFramebuffers(1,&captureFbo_); captureFbo_=0;
    glDeleteRenderbuffers(1,&captureDepth_); captureDepth_=0;
    bind(EnvDay,unitTextures_[EnvDay],GL_TEXTURE_CUBE_MAP);
    bind(EnvNight,unitTextures_[EnvNight],GL_TEXTURE_CUBE_MAP);
    envReady_=true;
    check("environment");
}
void Renderer::blur(const Target &source,const Target &scratch,float radius)
{
    const auto &p=use("blur.main");
    into(scratch); bind(Tex,source.texture);
    glUniform2f(p.dir,radius/source.w,0);
    fullscreen();
    into(source); bind(Tex,scratch.texture);
    glUniform2f(p.dir,0,radius/source.h);
    fullscreen();
}
void Renderer::renderDepth(const StageFrame &f)
{
    if (pre_.fbo) {
        into(pre_);
        frameBlock(f,pre_,true);
        glClearColor(0,0,0,0);
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        scene(f,Pass::Pre);
        if (quality_.ao) {
            glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE);
            frameBlock(f,ao_);
            bind(Tex,pre_.texture); bind(Tex2,pre_.texture);
            into(ao2_); use("ao.main"); fullscreen();
            blur(ao2_,ao_,1);
            bind(AO,ao2_.texture);
            glEnable(GL_DEPTH_TEST);
        }
    }
    if (refl_.fbo) {
        into(refl_);
        frameBlock(f,refl_,true,true);
        glClearColor(bg_.x()*.5f,bg_.y()*.5f,bg_.z()*.5f,1);
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        scene(f,Pass::Reflection);
        bind(Reflection,refl_.texture);
        glGenerateMipmap(GL_TEXTURE_2D);
    }
}
void Renderer::renderColor(const StageFrame &f)
{
    into(ms_);
    frameBlock(f,ms_);
    const float q=1+std::max({bg_.x(),bg_.y(),bg_.z()})*.6f;
    const float background[]={bg_.x()/q,bg_.y()/q,bg_.z()/q,400.f};
    glClearBufferfv(GL_COLOR,0,background);
    glClear(GL_DEPTH_BUFFER_BIT);
    scene(f,Pass::Main);
    if (devices_.high+devices_.low) {
        use("glass.main");
        glEnable(GL_BLEND); glBlendFuncSeparate(GL_ONE,GL_ONE_MINUS_SRC_ALPHA,GL_ZERO,GL_ONE);
        glDepthMask(GL_FALSE); glDisable(GL_CULL_FACE);
        draw(glass_,devices_.low,1); draw(glass_,devices_.high);
        glDepthMask(GL_TRUE); glDisable(GL_BLEND);
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER,ms_.fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,hdr_.fbo);
    glBlitFramebuffer(0,0,ms_.w,ms_.h,0,0,hdr_.w,hdr_.h,GL_COLOR_BUFFER_BIT,GL_NEAREST);
    glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE);
}

void Renderer::post(const StageFrame &f,GLuint output,bool refreshFog)
{
    if (fog_.fbo && refreshFog) {
        frameBlock(f,fog_);
        bind(Tex,pre_.texture); bind(Tex2,pre_.texture);
        into(fog_);
        const auto &fog=use(tier_==3?"fog.ultra":"fog.main");
        glUniformMatrix4fv(fog.iv,1,GL_FALSE,f.inverseView.constData());
        fullscreen();
        blur(fog_,fog2_,1.5f);
    }
    into(comp_);
    bind(Tex,hdr_.texture); bind(Tex2,fog_.texture);
    glUniform1f(use("comp.main").cap,fog_.fbo?1:0);
    fullscreen();
    const bool focused=quality_.dof && f.dof>.01f;
    if (focused) {
        frameBlock(f,dof_);
        into(dof2_); bind(Tex,comp_.texture);
        glUniform3f(use("half.main").par,1.f/comp_.w,1.f/comp_.h,0);
        fullscreen();
        into(dof_); bind(Tex,dof2_.texture);
        glUniform4f(use(tier_==3?"dof.ultra":"dof.main").par,f.distance,.034f*f.dof,.015f,.42f);
        fullscreen();
        into(dof2_); bind(Tex,dof_.texture);
        glUniform3f(use("soft.main").par,1.f/dof_.w,1.f/dof_.h,0);
        fullscreen();
        bind(Dof,dof2_.texture);
    }
    const auto &down=use("down.main");
    for (int j=0;j<bloomCount_;++j) {
        const auto &source=j?bloom_[j-1]:comp_;
        into(bloom_[j]); bind(Tex,source.texture);
        glUniform3f(down.par,1.f/source.w,1.f/source.h,j?0.f:1.f);
        fullscreen();
    }
    const auto &up=use("up.main");
    glEnable(GL_BLEND); glBlendFunc(GL_ONE,GL_ONE);
    for (int j=bloomCount_-1;j>0;--j) {
        const auto &source=bloom_[j];
        into(bloom_[j-1]); bind(Tex,source.texture);
        glUniform3f(up.par,1.f/source.w,1.f/source.h,.85f);
        fullscreen();
    }
    glDisable(GL_BLEND);
    bind(Bloom,bloom_[0].texture);
    const Target destination{f.size.width(),f.size.height(),output};
    into(destination);
    frameBlock(f,destination);
    bind(Tex,comp_.texture);
    const auto &final=use("final.main");
    glUniform4f(final.par,look_.exposure,look_.bloom/4,look_.vignette,look_.grain);
    glUniform4f(final.par2,focused?f.dof:0,look_.sat,0,0);
    glUniform1f(final.opening,f.opening);
    if(f.opening<1.f && pre_.texture) bind(AO,pre_.texture);
    fullscreen();
}

void Renderer::render(const StageFrame &f,GLuint output)
{
    if (f.size.isEmpty()) fail("empty destination");
    glDisable(GL_SCISSOR_TEST); glDisable(GL_STENCIL_TEST); glDisable(GL_FRAMEBUFFER_SRGB);
    glDisable(GL_BLEND); glBlendEquation(GL_FUNC_ADD);
    glEnable(GL_MULTISAMPLE); glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
    glDisable(GL_POLYGON_OFFSET_FILL); glFrontFace(GL_CCW);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glDepthMask(GL_TRUE);
    glClearDepth(1); glDepthRange(0,1); glDepthFunc(GL_LEQUAL);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
    glPixelStorei(GL_UNPACK_ALIGNMENT,1); glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
    resize(f);
    bindStatic();
    look_.mix(f.k,f.elevation);
    if (f.k!=previousK_) { bg_=ungrade(f.k,look_,curve_); previousK_=f.k; }
    devices_.advance(f);
    devices_.cull(f,hdr_.h,quality_.threshold);
    bind(Prn,unitTextures_[Prn]);
    glTexSubImage2D(GL_TEXTURE_2D,0,0,0,DevicePixels,Count,GL_RGBA,GL_FLOAT,devices_.pixels.data());
    glBindBuffer(GL_ARRAY_BUFFER,instanceBuffer_);
    glBufferSubData(GL_ARRAY_BUFFER,0,sizeof(devices_.instances),devices_.instances.data());
    const bool shadows=devices_.shadowDirty && (!envReady_ || look_.sun>.003f);
    const bool lights=devices_.poolDirty || !envReady_;
    if (shadows) renderShadow(f);
    if (lights) renderPool(f);
    if (!envReady_) captureEnvironment(f);
    glEnable(GL_DEPTH_TEST);
    auto &a=auxiliary_;
    a.age+=f.dt;
    const bool refresh=!a.valid || a.age>=1.f/30 || f.focus || f.distance<10 ||
        f.opening<1 || f.vp!=a.vp || f.k!=a.daylight || lights || shadows ||
        f.revision!=a.revision || f.selected!=a.selection || f.hovered!=a.hovered ||
        f.doorId!=a.doorId || f.door!=a.door || f.bedSerial!=a.bedSerial;
    if(refresh){
        renderDepth(f);
        a={f.vp,f.revision,f.selected,f.hovered,f.doorId,f.bedSerial,f.k,f.door,0,true};
    }
    renderColor(f);
    post(f,output,refresh);
    restore(output);
    check("drawing");
}

} // namespace fleet_hall

HallRenderer::HallRenderer()=default;
HallRenderer::~HallRenderer()=default;

bool HallRenderer::initialize(QString &error)
{
    try {
        renderer_=std::make_unique<fleet_hall::Renderer>();
        renderer_->initialize();
        return true;
    } catch (const std::exception &e) {
        error=QString::fromUtf8(e.what());
        renderer_.reset();
        return false;
    }
}

void HallRenderer::render(const StageFrame &f,unsigned targetFbo)
{
    if (!renderer_) throw std::runtime_error("Hall renderer unavailable");
    renderer_->render(f,targetFbo);
}
