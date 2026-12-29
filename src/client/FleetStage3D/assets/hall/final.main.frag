#version 330 core
#define TAU 6.28318530718
#define PI 3.14159265359
layout(std140) uniform Frame{
  mat4 uVP,uV,uP,uLVP;
  vec4 uCam;   // 相机位置，w 秒
  vec4 uSun;   // 指向太阳的方向，w 太阳强度
  vec4 uRes;   // 目标 宽 高 1/宽 1/高
  vec4 uK;     // x 昼夜 0..1，y 舱灯亮度，z 窗外亮度，w 雾
  vec4 uSh;    // 阴影贴图：texel、1/覆盖直径、深度范围、偏移
  vec4 uBg;    // 背景色，w 总亮度
  vec4 uHall;  // 半宽 半深 高 台面高
  vec4 uFx;    // x 反射可用，y 遮蔽可用，z 阴影取样数，w 灰模检查
};

float h21(vec2 p){p=fract(p*vec2(123.34,456.21));p+=dot(p,p+45.32);return fract(p.x*p.y);}
float vn(vec2 p){vec2 i=floor(p),f=fract(p);f=f*f*(3.-2.*f);return mix(mix(h21(i),h21(i+vec2(1,0)),f.x),mix(h21(i+vec2(0,1)),h21(i+vec2(1,1)),f.x),f.y);}
float fbm(vec2 p){float s=0.,a=.5;for(int i=0;i<4;i++){s+=a*vn(p);p=mat2(1.6,1.2,-1.2,1.6)*p+7.1;a*=.5;}return s;}
float ign(vec2 p){return fract(52.9829189*fract(dot(p,vec2(.06711056,.00583715))));}
in vec2 vT;layout(location=0) out vec4 oC;uniform sampler2D uTex,uBloom,uDof;uniform vec4 uPar,uPar2,uCrv; // 曝光 辉光 暗角 颗粒｜景深 饱和 - -｜曲线
vec3 crv(vec3 c){vec3 z=pow(max(c,0.),vec3(uCrv.x));return z/(pow(z,vec3(uCrv.y))*uCrv.z+uCrv.w);}

bool invalidSample(vec4 v) {
    return any(isnan(v)) || any(isinf(v));
}
void gradeScene(){
  vec4 base=texture(uTex,vT);
  vec3 c=invalidSample(base)?vec3(0.):base.rgb;
  if(uPar2.x>.01){vec4 d=texture(uDof,vT);if(!invalidSample(d))c=mix(c,d.rgb,d.a*min(uPar2.x*4.,1.));}
  vec4 glow=texture(uBloom,vT);if(!invalidSample(glow))c=mix(c,glow.rgb,uPar.y);c*=uPar.x;vec2 q=(vT-.5)*vec2(1.05,1.);c*=1.-uPar.z*smoothstep(.12,.95,dot(q,q)*2.1);
  float l=dot(c,vec3(.2126,.7152,.0722));c=mix(c,vec3(l),.10);c=crv(c);l=dot(c,vec3(.2126,.7152,.0722));
  vec3 sh=mix(vec3(.965,1.0,1.045),vec3(.955,1.0,1.065),uK.x),hi=mix(vec3(1.045,1.,.92),vec3(1.05,1.,.90),uK.x);c*=mix(sh,hi,smoothstep(.02,.62,l));c=mix(vec3(l),c,uPar2.y);
  vec3 lift=mix(vec3(.0040,.0044,.0058),vec3(.0050,.0052,.0056),uK.x);c=c*(1.-lift)+lift;
  c=mix(uBg.rgb*uBg.w,c,uBg.w<1.?uBg.w:1.);c=pow(max(c,0.),vec3(1./2.2));float g=h21(gl_FragCoord.xy+fract(uCam.w)*vec2(97.,31.))-.5;c+=g*(uPar.w*(1.-l)*.5+1.1/255.);oC=vec4(c,1.);}

// Only the first 2.4 seconds of the workshop use this resolve. Derive
// contours from the actual visible surfaces at the final camera pose.
uniform float uOpening;
uniform sampler2D uAO;  // normal / linear depth prepass during opening

float crossSection(vec4 p,vec4 q,vec4 r) {
    // A second derivative suppresses planar ramps on the floor and walls.
    float edge=abs((p.a-q.a)+(r.a-q.a))/max(.1,q.a);
    return smoothstep(.0018,.017,edge);
}

float contours(vec4 centre) {
    vec2 dx=vec2(uRes.z,0.),dy=vec2(0.,uRes.w);
    vec4 l=texture(uTex,vT-dx),r=texture(uTex,vT+dx);
    vec4 b=texture(uTex,vT-dy),t=texture(uTex,vT+dy);
    float edges=max(crossSection(l,centre,r),crossSection(b,centre,t));
    vec3 lum=vec3(.2126,.7152,.0722);
    float detail=max(abs(dot(l.rgb-r.rgb,lum)),abs(dot(t.rgb-b.rgb,lum)));
    float crease=0.;
    if(uFx.y>.5) {
        vec3 normal=texture(uAO,vT).xyz;
        vec3 n1=texture(uAO,vT+dx).xyz-normal,n2=texture(uAO,vT+dy).xyz-normal;
        crease=smoothstep(.15,1.3,max(dot(n1,n1),dot(n2,n2)));
    }
    return max(edges*.88,max(crease*.40,smoothstep(.085,.70,detail)*.55));
}
void main() {
    gradeScene();
    if(uOpening>=1.)return;
    vec4 centre=texture(uTex,vT);
    vec3 canvas=mix(vec3(20.,18.,16.),vec3(221.,218.,211.),uK.x)/255.;
    vec3 ink=mix(vec3(.85,.80,.72),vec3(.25,.21,.17),uK.x);
    float travel=dot(vec2(vT.x,1.-vT.y),vec2(.56,.44));
    float phase=uOpening-.31*travel;
    float drawn=smoothstep(-.035,.125,phase);
    float dry=1.-smoothstep(.16,.37,phase);
    float edge=contours(centre);
    vec3 copper=mix(vec3(.88,.48,.30),vec3(.60,.26,.10),uK.x);
    vec3 sketch=mix(canvas,mix(ink,copper,.34*dry),edge*drawn);
    float scene=smoothstep(.31+.12*travel,.88+.10*travel,uOpening);
    oC=vec4(mix(sketch,oC.rgb,scene),1.);
}
