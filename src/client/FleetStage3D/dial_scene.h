#pragma once
#include "stage_frame.h"
#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QVector4D>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>
#include <stdexcept>
#include <vector>

namespace fleet_dial {
using V = QVector3D;
constexpr float Pi = std::numbers::pi_v<float>, Tau = 2 * Pi;
constexpr float TowerBase = 2.53f, TowerHeight = 5.2f, Bed = .27f;
constexpr int DeviceCount = 100, Layers = 144, Stride = 12 * 4;

inline QByteArray asset(const QString &name)
{
    QFile file(QStringLiteral(":/stage/dial/") + name);
    if (!file.open(QIODevice::ReadOnly))
        throw std::runtime_error(("Missing dial asset " + name).toStdString());
    return file.readAll();
}

inline float saturate(float x) { return std::clamp(x, 0.f, 1.f); }
inline float smooth(float a, float b, float x)
{
    const float t = saturate((x - a) / (b - a));
    return t * t * (3 - 2 * t);
}
inline float hash1(int i)
{
    const double x = std::sin(i * 127.1 + 311.7) * 43758.5453;
    return float(x - std::floor(x));
}
inline float rise(float radius, float morph)
{
    return smooth(0, 1, morph * 1.9f - (12.1f - radius) / 12.1f * .55f - .05f);
}
inline float moveEase(float x)
{
    if (x <= 0 || x >= 1) return x;
    auto cubic = [](float t, float a, float b) {
        return 3*t*(1-t)*(1-t)*a + 3*t*t*(1-t)*b + t*t*t;
    };
    float lo = 0, hi = 1, t = x;
    for (int i = 0; i < 22; ++i) {
        const float y = cubic(t, .32f, .72f);
        if (std::abs(y - x) < .00001f) break;
        (y < x ? lo : hi) = t;
        t = .5f * (lo + hi);
    }
    return cubic(t, .18f, 1);
}
inline V rgb(unsigned hex)
{
    auto channel = [](int x) { return std::pow((x & 255) / 255.f, 2.2f); };
    return {channel(hex >> 16), channel(hex >> 8), channel(hex)};
}
inline V vector3(QJsonValue v)
{
    const auto a = v.toArray();
    return {float(a.at(0).toDouble()), float(a.at(1).toDouble()), float(a.at(2).toDouble())};
}
struct Seat {
    int row{}, column{};
    float radius{}, angle{}, gx{}, gz{};
    V position;
    V local(V p) const {
        const float c = std::cos(angle), s = std::sin(angle);
        return {s*p.x() - c*p.z(), p.y(), c*p.x() + s*p.z()};
    }
};
struct Track {
    V state{rgb(0x6A645B)}, chamber{}, alarm{rgb(0x6F97BD)}, head{0,.8f,0};
    float glow{}, fault{}, alert{}, heat{}, spool{}, selected{}, hovered{}, stale{}, offline{};
    float power{}, theta{}, progress{}, paused{}, dim{}, hide{};
};
struct Optics {
    float key{}, lamp{}, amb{}, spec{}, exposure{}, bloom{}, vignette{}, grain{}, saturation{};
    float contrast{}, glow{}, led{}, halo{};
};
struct Budget {
    int pixels{}, samples{}, shadowSize{}, every{};
    float reflection{};
    bool dof{}, ao{};
};
struct Pigment { QByteArray name; V night, day, value; };
struct Scene {
    std::array<Seat, DeviceCount> seats{};
    std::array<Track, DeviceCount> state{};
    std::array<Budget, 4> budgets{};
    std::array<Optics, 2> presets{};
    std::array<V, 2> keyColor{}, keyDirection{};
    std::vector<Pigment> colors;
    Optics look;
    V light, key, background;
    std::array<float, 16> height{}, hard{}, hollow{};
    std::vector<float> contours;
    std::array<float, DeviceCount * Stride> printers{};
    std::array<unsigned char, DeviceCount * Layers * 4> tower{};
    std::array<float, 24> hours{};
    std::vector<std::array<float, 8>> pools;
    float growth{}, lampK{}, seconds{}, hour{};
    int paletteRevision{};
    float lastK{-1};
    bool initial{true}, towerDirty{true};
    int historyRevision{-1};

    void initialize()
    {
        const auto meta = QJsonDocument::fromJson(asset("scene.json")).object();
        const auto rows = meta["seats"].toArray(), models = meta["modelList"].toArray();
        const auto tiers = meta["TIERS"].toArray();
        if (rows.size() != DeviceCount || models.size() != 10 || tiers.size() != 4)
            throw std::runtime_error("Invalid dial scene metadata");
        const auto table = qUncompress(asset("contours.bin"));
        contours.resize(10*160*64*4);
        if (size_t(table.size()) != contours.size() * sizeof(float))
            throw std::runtime_error("Invalid dial print contours");
        std::memcpy(contours.data(), table.constData(), table.size());
        for (int i = 0; i < DeviceCount; ++i) {
            const auto s = rows.at(i).toObject();
            auto v = [&](const char *k){ return float(s[k].toDouble()); };
            seats[i] = {s["j"].toInt(), s["col"].toInt(), v("r"), v("a"), v("gx"), v("gz"),
                        {v("x"), v("y"), v("z3")}};
            if (seats[i].column < 0 || seats[i].column >= DeviceCount)
                throw std::runtime_error("Invalid dial column");
            state[i].spool = hash1(i)*6;
        }
        for (int i = 0; i < models.size(); ++i) {
            const auto m = models.at(i).toObject();
            height[i] = float(m["height"].toDouble());
            hard[i] = float(m["hard"].toDouble());
            hollow[i] = m["hollow"].toBool() ? 1.f : 0.f;
        }
        const auto palette = meta["PAL"].toObject();
        const auto dark = palette["night"].toObject(), day = palette["day"].toObject();
        for (auto it = dark.begin(); it != dark.end(); ++it)
            colors.push_back({it.key().toLatin1(), vector3(it.value()), vector3(day[it.key()]), {}});
        for (int i = 0; i < 2; ++i) {
            const auto name = i ? "day" : "night";
            const auto o = meta["LOOK"].toObject()[name].toObject();
            auto v = [&](const char *k){ return float(o[k].toDouble()); };
            presets[i] = {v("key"),v("lamp"),v("amb"),v("spec"),v("exp"),v("bloom"),v("vig"),
                          v("grain"),v("sat"),v("con"),v("glow"),v("led"),v("halo")};
            keyColor[i] = vector3(meta["KEYC"].toObject()[name]);
            keyDirection[i] = vector3(meta["KEYD"].toObject()[name]);
        }
        for (int i = 0; i < 4; ++i) {
            const auto t = tiers.at(i).toObject();
            budgets[i] = {t["px"].toInt(),t["ms"].toInt(),t["sh"].toInt(),t["every"].toInt(),
                          float(t["refl"].toDouble()),bool(t["dof"].toInt()),bool(t["ao"].toInt())};
        }
        pools.reserve(3 * DeviceCount);
    }

    void daylight(float k)
    {
        if (k == lastK) return;
        lastK = k;
        ++paletteRevision;
        for (auto &c : colors) {
            c.value = c.night*(1-k) + c.day*k;
            if (c.name == "cBg") background = c.value;
        }
        key = keyColor[0]*(1-k) + keyColor[1]*k;
        light = (keyDirection[0]*(1-k) + keyDirection[1]*k).normalized();
        auto mix = [k](float a, float b){ return std::lerp(a,b,k); };
        auto multiplicative = [k](float a, float b){ return a*std::pow(b/a,k); };
        const auto &a = presets[0], &b = presets[1];
        look = {mix(a.key,b.key),multiplicative(a.lamp,b.lamp),mix(a.amb,b.amb),mix(a.spec,b.spec),
                multiplicative(a.exposure,b.exposure),mix(a.bloom,b.bloom),mix(a.vignette,b.vignette),
                mix(a.grain,b.grain),mix(a.saturation,b.saturation),mix(a.contrast,b.contrast),
                mix(a.glow,b.glow),mix(a.led,b.led),mix(a.halo,b.halo)};
    }

    // Tower columns follow visual quadrant order A, B, D, C. History arrives
    // device-major, RGBA marks intensity, fault, pause/stopping and completions.
    void history(const StageFrame &f)
    {
        const auto time = QDateTime::fromMSecsSinceEpoch(qint64(f.now)).time();
        seconds = -Pi/2 + (time.second() + time.msec()*.001f) * Tau/60;
        hour = time.hour() + time.minute()/60.f;
        if(historyRevision==f.revision)return;
        historyRevision=f.revision;
        const int peak = std::max(1,*std::max_element(f.completed.begin(),f.completed.end()));
        for (int i = 0; i < 24; ++i) hours[i] = float(f.completed[i])/peak;
        for (int i = 0; i < DeviceCount; ++i) {
            for (int y = 0; y < Layers; ++y) {
                const int src = i*Layers+y, dst = (y*DeviceCount+seats[i].column)*4;
                const int v = f.raster[src];
                const unsigned char luma = v==2 ? 255 : v==1 ? 70 : v==4||v==5 ? 64 : v==3 ? 46 : 8;
                const unsigned char dot = f.finishes[src] ? 255 : 0;
                if (tower[dst] == luma && tower[dst+3] == dot) continue;
                tower[dst] = luma;
                tower[dst+1] = v==3 ? 255 : 0;
                tower[dst+2] = v==4||v==5 ? 255 : 0;
                tower[dst+3] = dot;
                towerDirty = true;
            }
        }
    }

    QVector4D contour(int model, float angle, float progress) const
    {
        const float turns = angle/Tau, x = (turns - std::floor(turns))*160;
        const int c = int(x)%160, row = int(saturate(progress)*63);
        const auto base = contours.data() + ((model*64+row)*160)*4;
        const auto a = base + c*4, b = base + ((c+1)%160)*4;
        return {std::lerp(a[0],b[0],x-std::floor(x)),std::lerp(a[1],b[1],x-std::floor(x)),a[2],a[3]};
    }

    QVector4D path(int model, float progress, float u) const
    {
        if (u < .5f) {
            const auto c = contour(model,2*u*Tau,progress);
            return {c.x(),c.y(),0,2*u};
        }
        const float v = (u-.5f)*2*9;
        const int line = std::min(8,int(v));
        const float f = v-line, y = (line+.5f)/9*2-1;
        const float x = (line%2 ? 1-2*f : 2*f-1)*std::sqrt(std::max(0.f,1-y*y))*.82f;
        const float a = (x-y)*.7071f, b = (x+y)*.7071f, r = std::hypot(a,b), t = std::atan2(b,a);
        const auto c = contour(model,t,progress);
        return {std::lerp(c.z(),c.x(),r),std::lerp(c.w(),c.y(),r),1,t/Tau};
    }

    bool obscures(int i, const StageFrame &f) const
    {
        if (f.focus < 1 || f.focus > DeviceCount || f.focus == i+1 || f.distance > 14 || f.morph < .99f)
            return false;
        const auto &s = seats[i], &t = seats[f.focus-1];
        if ((s.position + V(0,.8f,0) - f.eye).length() < 3.1f) return true;
        const V origin = s.local(f.eye - s.position);
        const float c = std::cos(t.angle), n = std::sin(t.angle);
        const V low(-.58f,-.05f,-.62f), high(.58f,1.66f,.56f);
        static const V points[] = {{-.5f,.1f,.5f},{.5f,.1f,.5f},{.5f,1.2f,.5f},{-.5f,1.2f,.5f},
                                   {0,.6f,.5f},{0,1.5f,-.4f},{.5f,.7f,-.4f},{-.5f,.7f,-.4f}};
        for (const auto &p : points) {
            const V ray = t.position + V(n*p.x()+c*p.z(),p.y(),-c*p.x()+n*p.z()) - f.eye;
            const V local = s.local(ray.normalized());
            float lo = 0, hi = ray.length()-.1f;
            for (int j = 0; j < 3 && lo <= hi; ++j) {
                const float q = 1.f/(local[j] ? local[j] : 1e-9f);
                const float a = (low[j]-origin[j])*q, b = (high[j]-origin[j])*q;
                lo = std::max(lo,std::min(a,b));
                hi = std::min(hi,std::max(a,b));
            }
            if (lo <= hi) return true;
        }
        return false;
    }

    // State texture layout is unique to this scene (12 RGBA texels/device).
    // Each eased value lives here rather than being re-instantiated by QML.
    void device(int i, const StageFrame &f)
    {
        const auto &s = seats[i];
        const auto &d = f.devices[i];
        auto &r = state[i];
        const bool dead = d.offline || d.state == 0;
        const bool run = d.state == 2 && !dead, paused = d.state==3 || d.state==5;
        const int model = d.model >= 0 ? d.model%10 : 0;
        const float progress = saturate(d.progress);
        const bool has = d.model >= 0 && progress > 0 && d.state != 0;
        const auto damp = [&](auto &now, auto target, float speed) {
            const float blend = initial || !f.animated ? 1.f : 1-std::exp(-speed*f.dt);
            now += (target-now)*blend;
        };
        static const V fault(1,.055f,.03f), warn=rgb(0xFFB32E), off=rgb(0x3A3733),
                       ivory=rgb(0xF1E6D4), idle=rgb(0x6A645B), info=rgb(0x6F97BD);
        damp(r.state, d.fault || d.state==4 ? fault : paused ? warn : dead ? off : run ? ivory : idle, 6);
        damp(r.glow, d.fault ? 1.1f : dead ? .03f : run ? .62f : paused ? .8f : .12f, 5);
        damp(r.fault, d.fault ? 1.f : 0.f, 6);
        damp(r.paused, paused && !dead ? 1.f : 0.f, 6);
        const float power = (dead ? 0.f : run ? 1.f : paused ? .42f : d.state==4 ? .24f : .06f)
                            * (d.stale ? .55f : 1.f) * look.led;
        const float warmth = hash1(i*7);
        const V lamp = d.state==4 ? V(1,.13f,.08f) : paused ? V(1,.70f,.34f)
                    : V(1,std::lerp(.80f,.86f,warmth),std::lerp(.56f,.70f,warmth));
        damp(r.chamber, lamp*power, 4);
        const float h = has ? height[model] : 0, printed = has ? std::max(.0045f, progress*h) : 0;
        float x=-.30f, z=-.30f, y=.96f, speed=5, heat=0, infill=1;
        if (run && has && !d.stale) {
            const float u = std::fmod(f.time*(.075f+.03f*hash1(i))+hash1(i+9),1.f);
            const auto p = path(model,progress,f.animated ? u : .2f);
            x = p.x(); z = p.y(); y = Bed+printed; infill = p.z();
            if (!infill) r.theta = p.w();
            heat = 1; speed = 24;
            if (f.animated) r.spool += f.dt*.10f;
        } else if (has && (d.stale || dead || d.fault)) {
            const auto p = path(model,progress,.13f+.2f*hash1(i));
            x = p.x(); z = p.y(); y = Bed+printed+.006f;
        } else if (paused) {
            x = -.33f; z = .30f; y = std::min(.98f,Bed+printed+.06f); heat = .25f;
        }
        damp(r.head[0],x,speed); damp(r.head[2],z,speed); damp(r.head[1],y,4);
        r.head.setY(std::max(Bed+printed,r.head.y()));
        damp(r.heat,heat,3); damp(r.progress,progress,5);
        damp(r.selected,f.selected==i+1 ? 1.f : 0.f,9);
        damp(r.hovered,f.hovered==i+1 ? 1.f : 0.f,12);
        damp(r.offline,d.offline ? 1.f : 0.f,6);
        damp(r.stale,d.stale && !d.offline ? 1.f : 0.f,6);
        damp(r.power,dead ? 0.f : 1.f,5);
        damp(r.dim,f.pinned && f.towerCol>=0 && f.towerCol!=s.column ? .55f : 0.f,5);
        damp(r.hide,obscures(i,f) ? 1.f : 0.f,6);
        damp(r.alert,d.unacked ? 1.f : 0.f,6);
        if (d.unacked) damp(r.alarm,d.severity==2 ? fault : d.severity==1 ? warn : info,8);

        // The outer ring leaves the floor first. Rotate via the shortest arc
        // and lift each machine while it slides, then settle it on the riser.
        const float e = saturate(f.morph*1.75f - (4-s.row)*.10f - hash1(i)*.05f);
        const float g = moveEase(e), lift = std::pow(std::max(0.f,std::sin(Pi*e)),1.3f)*(.35f+.25f*hash1(i+3));
        const float da = s.angle-Pi/2, a = Pi/2+(da-std::round(da/Tau)*Tau)*g;
        const float px = std::lerp(s.gx,s.position.x(),g), pz = std::lerp(s.gz,s.position.z(),g);
        const float py = std::lerp(.07f,s.position.y()*rise(s.radius,f.morph),saturate(f.morph*6))+lift;
        const float pulse = f.animated ? .72f+.28f*std::cos((f.time/2.6f+hash1(i)*.05f)*Tau) : .9f;
        const float spool = r.spool + (f.spoolId==i+1 ? f.spool*Tau : 0.f);
        const float values[Stride] = {
            px,py,pz,a, r.state.x(),r.state.y(),r.state.z(),r.glow,
            r.chamber.x(),r.chamber.y(),r.chamber.z(),r.fault,
            r.head.x(),r.head.y(),r.head.z(),r.heat,
            d.color.x(),d.color.y(),d.color.z(),std::fmod(spool,Tau),
            float(model),printed,h,infill,
            r.selected,r.hovered,r.dim,r.offline*.8f+r.stale*.35f,
            r.paused,r.progress,r.theta,hash1(i),
            r.power,0,0,hard[model],
            r.alarm.x(),r.alarm.y(),r.alarm.z(),r.alert*pulse*1.1f,
            r.offline,r.stale,r.hide,0
        };
        std::copy_n(values, Stride, printers.data()+i*Stride);

        const float on = smooth(.6f,1,e)*(1-r.dim*.6f)+(1-smooth(0,.3f,e))*.6f;
        auto pool = [&](float offset, float size, V color, float spread) {
            pools.push_back({px+std::cos(a)*offset,pz+std::sin(a)*offset,a,size,
                             color.x(),color.y(),color.z(),spread});
        };
        if (power > .02f) {
            pool(.98f,1.05f,r.chamber*(.40f*on),.92f);
            pool(0,.92f,r.chamber*(.36f*on),.92f);
        }
        if (r.fault > .02f)
            pool(.5f,2.1f,V(1,.05f,.03f)*(r.fault*on*std::lerp(.34f,.20f,f.k)),1.6f);
    }

    void update(const StageFrame &f)
    {
        daylight(f.k);
        history(f);
        growth = std::pow(saturate((f.morph-.52f)/.48f),.8f);
        lampK = smooth(.5f,1,f.morph);
        pools.clear();
        for (int i = 0; i < DeviceCount; ++i) device(i,f);
        initial = false;
    }
};
} // namespace fleet_dial
