#pragma once
#include "stage_frame.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace fleet_hall {

constexpr int Count=100, Columns=160, Rows=64, MaxProfiles=16, DevicePixels=10;
constexpr float HallX=18.2f, HallZ=13.4f, HallHeight=8.6f, DeckY=.07f, BedY=.27f;
constexpr float PitchX=2.3f, PitchZ=1.5f, MachineOffset=-.44f;
constexpr float Tau=2.f*std::numbers::pi_v<float>;
inline float hash1(int n)
{
    const double x=std::sin(n*127.1+311.7)*43758.5453;
    return float(x-std::floor(x));
}
inline float smooth(float lo,float hi,float x)
{
    const float t=std::clamp((x-lo)/(hi-lo),0.f,1.f);
    return t*t*(3-2*t);
}
inline float zoneX(int zone) { return zone%2?7.31f:-7.31f; }
inline float zoneZ(int zone) { return zone>1?5.16f:-5.16f; }
inline float machineX(int i) { return zoneX(i/25)+(i%5-2)*PitchX+MachineOffset; }
inline float machineZ(int i) { return zoneZ(i/25)+(i%25/5-2)*PitchZ; }

struct Profiles {
    std::array<float, MaxProfiles> heights{}, hardness{}, hollow{};
    std::vector<float> table;
    int count{};

    // Match texelFetch in the printed surface vertex shader.
    std::array<float,4> contour(int model, float angle, float progress) const
    {
        const float u=angle/Tau, column=(u-std::floor(u))*Columns;
        const int c=int(column)%Columns, r=int(progress*(Rows-1));
        const int start=(model*Rows+r)*Columns;
        const auto *a=table.data()+(start+c)*4;
        const auto *b=table.data()+(start+(c+1)%Columns)*4;
        const float f=column-std::floor(column);
        return {std::lerp(a[0],b[0],f),std::lerp(a[1],b[1],f),a[2],a[3]};
    }
    std::array<float,4> path(int model, float progress, float u) const
    {
        if (u<.5f) {
            const auto p=contour(model,2*u*Tau,progress);
            return {p[0],p[1],0,2*u};
        }
        constexpr int strips=9;
        const float t=(u-.5f)*2*strips;
        const int j=std::min(int(t),strips-1);
        const float f=t-j, y=(j+.5f)*2/strips-1;
        const float w=std::sqrt(std::max(0.f,1-y*y))*.82f;
        const float x=(j%2?1-2*f:2*f-1)*w;
        const float a=(x-y)*.7071f, b=(x+y)*.7071f;
        const float radius=std::hypot(a,b), angle=std::atan2(b,a);
        const auto p=contour(model,angle,progress);
        return {std::lerp(p[2],p[0],radius),std::lerp(p[3],p[1],radius),1,angle/Tau};
    }
};

struct DeviceLights {
    QVector3D lamp{1,.8f,.565f}, severity{.055f,.20f,.46f};
    float level{}, red{}, amber{}, white{}, display{}, progress{}, heat{};
    float x{}, y{.8f}, z{}, spool{}, tone{}, seed{}, phase{};
    float selected{}, hovered{}, dim{}, alarm{}, offline{}, stale{}, hide{}, bed{};
};

// One 10-by-100 texture upload for all device-dependent meshes and lighting.
class Devices {
public:
    Profiles profiles;
    std::array<float,Count*DevicePixels*4> pixels{};
    std::array<float,420*8> pool{};
    std::array<int,4*Count> instances{};
    int high{}, low{}, reflected{}, nearCount{}, mediumCount{}, poolCount{};
    bool poolDirty{true}, shadowDirty{true};

    Devices()
    {
        for (int i=0;i<Count;++i) {
            auto &s=records_[i];
            s.seed=hash1(i);
            s.phase=hash1(i+9);
            s.tone=hash1(7*i+3);
            s.spool=s.seed*6;
            instances[3*Count+i]=i;
        }
    }

    void advance(const StageFrame &f)
    {
        const bool snap=initial_||!f.animated;
        const float dt=std::clamp(f.dt,0.f,.6f);
        const auto j=[dt,snap](float from,float to,float rate) {
            return snap?to:std::lerp(from,to,1.f-std::exp(-rate*dt));
        };
        const float k=f.k, light=std::lerp(3.f,5.5f,k);
        const QVector3D colors[]={{.055f,.20f,.46f},{1,.43f,.035f},{1,.022f,.012f}};
        float signature=0;
        for (int i=0;i<Count;++i) {
            const auto &v=f.devices[i];
            auto &s=records_[i];
            const float x=machineX(i), z=machineZ(i);
            const bool dead=v.offline || v.state==0;
            const bool printing=v.state==2 && !dead;
            const bool paused=v.state==3 || v.state==5;
            const bool fault=v.state==4, selected=f.selected==i+1;
            const float progress=std::clamp(v.progress,0.f,1.f);
            const bool hasModel=v.model>=0 && v.model<profiles.count;
            const int model=hasModel?v.model:0;
            const bool filled=hasModel && progress>0 && v.state!=0;
            const float reveal=f.revealTime>=4.2f ? 1.f :
                smooth(0,1,(f.revealTime-.55f-std::hypot(x-12,z-9)*.058f)*2.2f);
            const float power=dead?0:printing?1:v.state==5?.62f:paused?.46f:fault?std::lerp(.36f,.66f,k):.1f;
            s.level=j(s.level,power*(v.stale?.6f:1.f)*(selected&&!f.focus?1.9f:1.f)*reveal,4);
            QVector3D color=paused?QVector3D(1,.66f,.34f):fault?QVector3D(1,.070f,.036f):QVector3D(1,.8f,.565f);
            if (!fault) {
                color[1]*=std::lerp(.96f,1.03f,s.tone);
                color[2]*=std::lerp(.84f,1.12f,s.tone);
            }
            for (int c=0;c<3;++c) s.lamp[c]=j(s.lamp[c],color[c],4);
            s.red=j(s.red,v.fault?light:0,7);
            s.amber=j(s.amber,!dead&&paused?light*.9f:0,7);
            s.white=j(s.white,!dead&&v.state==1?light*.22f:0,7);
            s.display=j(s.display,dead?0:(v.stale?.45f:1.f)*reveal,6);
            s.progress=j(s.progress,progress,5);

            const float height=filled?profiles.heights[model]:0;
            const float printed=filled?std::max(.0045f,progress*height):0;
            float hx=-.30f, hz=-.29f, hy=.98f, rate=5, infill=1, angle=0, heat=0;
            if (printing && filled && !v.stale) {
                const float t=f.time*(.075f+.03f*s.seed)+s.phase;
                const auto q=profiles.path(model,progress,t-std::floor(t));
                hx=q[0]; hz=q[1]; hy=BedY+printed; infill=q[2]; angle=q[3]; heat=1; rate=24;
                if (f.animated) s.spool=std::fmod(s.spool+dt*.10f,Tau);
            } else if (filled && (v.stale || dead || v.fault || fault)) {
                const auto q=profiles.path(model,progress,.13f+.20f*s.seed);
                hx=q[0]; hz=q[1]; hy=BedY+printed+.006f;
            } else if (paused) {
                hx=-.33f; hz=.30f; hy=std::min(.98f,BedY+printed+.06f); heat=.25f;
            }
            s.x=j(s.x,hx,rate); s.y=std::max(BedY+printed,j(s.y,hy,4)); s.z=j(s.z,hz,rate);
            s.heat=j(s.heat,heat,3);
            s.bed*=std::exp(-1.1f*dt);
            if (f.bedId==i+1 && f.bedSerial!=bedSerial_) s.bed=std::min(1.6f,s.bed+1);
            s.selected=j(s.selected,selected?1:0,9);
            s.hovered=j(s.hovered,f.hovered==i+1?1:0,12);
            s.dim=j(s.dim,f.selected&&!selected&&!v.fault&&!v.unacked?.8f:0.f,6);
            s.offline=j(s.offline,v.offline?1:0,6);
            s.stale=j(s.stale,!v.offline&&v.stale?1:0,6);
            s.hide=j(s.hide,v.hidden?1:0,11);
            s.alarm=j(s.alarm,v.unacked?1:0,6);
            if (v.unacked) for (int c=0;c<3;++c)
                s.severity[c]=j(s.severity[c],colors[std::clamp(v.severity,0,2)][c],8);
            const float pulse=f.animated?.80f+.20f*std::cos((f.time/2.6f+x*.013f)*Tau):1.f;
            const float intensity=s.alarm*pulse*std::lerp(1.5f,2.3f,k);
            const auto rgb=s.lamp*(s.level*(1+s.hovered*.18f));
            float *p=pixels.data()+i*DevicePixels*4;
            const float door=i+1==f.doorId?f.door*1.92f:0;
            const float spool=s.spool+(i+1==f.spoolId?f.spool*Tau:0);
            if (std::abs(p[3]-door)>.001f || std::abs(p[21]-printed)>.05f) shadowDirty=true;
            const float row[40]={
                x,DeckY,z,door, rgb.x(),rgb.y(),rgb.z(),s.progress,
                s.red,s.amber,s.white,s.display, s.x,s.y,s.z,s.heat,
                v.color.x(),v.color.y(),v.color.z(),spool,
                float(model),printed,height,hasModel?profiles.hardness[model]:0,
                s.selected,s.hovered,s.bed,s.hide, s.offline,s.stale,s.dim,s.seed,
                angle,infill,0,0, s.severity.x(),s.severity.y(),s.severity.z(),intensity
            };
            std::copy_n(row,40,p);
            signature+=(s.level*3.1f+s.red*.7f+s.amber*.33f+s.alarm*5.3f+s.hide*2.9f+s.dim)*(i+1.7f);
        }
        bedSerial_=f.bedSerial;
        const auto key=std::lround(signature*40);
        const int daylight=int(std::lround(k*1000));
        if (initial_ || daylight!=lastDaylight_ || (key!=poolKey_ && (snap || poolAge_>2))) {
            buildPool(k);
            poolDirty=true; poolAge_=0; poolKey_=key; lastDaylight_=daylight;
        } else ++poolAge_;
        initial_=false;
        shadowAge_+=dt;
        if (shadowAge_>40) { shadowAge_=0; shadowDirty=true; }
    }

    void cull(const StageFrame &f, int pixelHeight, float threshold)
    {
        high=low=reflected=nearCount=mediumCount=0;
        const float t=1/f.projection(1,1), ox=-f.projection(0,2);
        const float x0=(1+ox)/f.projection(0,0), x1=(1-ox)/f.projection(0,0);
        const float y=std::hypot(1.f,t);
        std::array<std::pair<float,int>,Count> ordered;
        int visible=0;
        for (int i=0;i<Count;++i) {
            if (records_[i].hide>.985f) continue;
            const auto depth=[&](float height) {
                const auto q=f.view.map(QVector3D(machineX(i)+.35f,height,machineZ(i)));
                const float d=-q.z(), r=1.15f;
                if (d < -r || q.x() < -x0*d-r*1.4f || q.x() > x1*d+r*1.4f ||
                    std::abs(q.y()) > t*d+r*y) return 0.f;
                return std::max(.5f,d);
            };
            if (const float z=depth(.72f)) ordered[visible++]={z,i};
            if (depth(-.72f)) instances[2*Count+reflected++]=i;
        }
        std::sort(ordered.begin(),ordered.begin()+visible);
        for (int j=0;j<visible;++j) {
            const auto [z,i]=ordered[j];
            const float pixels=1.2f*pixelHeight/(2*z*t);
            if (pixels>threshold) instances[high++]=i;
            else instances[Count+low++]=i;
            if (pixels>128) ++mediumCount;
            if (z<8 && nearCount<6) ++nearCount;
        }
    }

private:
    std::array<DeviceLights,Count> records_{};
    bool initial_{true};
    int bedSerial_{}, poolAge_{}, lastDaylight_{-1};
    long poolKey_{-1};
    float shadowAge_{};

    void buildPool(float k)
    {
        poolCount=0;
        const float led=std::lerp(46.f,62.f,k);
        const auto append=[&](float x,float z,float kind,float extent,QVector3D color) {
            auto *p=pool.data()+8*poolCount++;
            p[0]=x; p[1]=z; p[2]=kind; p[3]=extent;
            p[4]=color.x(); p[5]=color.y(); p[6]=color.z(); p[7]=0;
        };
        for (int i=0;i<Count;++i) {
            const auto &s=records_[i];
            const float x=machineX(i),z=machineZ(i);
            const float power=s.level*led*(1-s.hide);
            if (power>.02f) append(x,z,0,i%25>=20?1:0,s.lamp*power);
            if (s.red>.05f) append(x+.44f,z-.42f,1,1.35f,QVector3D(1,.05f,.03f)*(s.red*.055f));
            if (s.alarm>.02f) append(x-MachineOffset,z,1,1.75f,
                s.severity*(s.alarm*(s.severity.x()<.5f?.10f:std::lerp(.15f,.16f,k))));
        }
    }
};

} // namespace fleet_hall
