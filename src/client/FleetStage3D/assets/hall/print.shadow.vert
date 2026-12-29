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
#define P_SHADOW

uniform sampler2D uPrn; layout(location=7) in int aI;
#define PR(k) texelFetch(uPrn,ivec2(k,vI),0)

#ifdef P_REFL
#define MIRROR(w) w.y=-w.y;
#else
#define MIRROR(w)
#endif
#ifdef P_SHADOW
#define PROJ uLVP
#else
#define PROJ uVP
#endif

layout(location=0) in vec2 aP;uniform sampler2DArray uModel;uniform float uCap;
out vec3 vW,vN,vL;flat out int vI;out vec4 vU;out float vD;flat out vec4 vG;
const float R=63.;
vec4 T(int m,int c,int r){return texelFetch(uModel,ivec3((c+160)%160,clamp(r,0,63),m),0);}
vec3 P3(int m,int c,float r,float H){int a=int(floor(r));vec4 q=mix(T(m,c,a),T(m,c,a+1),fract(r));return vec3(q.x,r/R*H,q.y);}
void main(){vI=aI;vec4 g=PR(5);int m=int(g.x+.5);float H=g.z,f=clamp(g.y/max(H,1e-4),0.,1.)*R;int c=int(aP.x+.5);vec3 p,n;
  if(uCap>.5){vec4 q=mix(T(m,c,int(f)),T(m,c,int(f)+1),fract(f));p=vec3(mix(q.z,q.x,aP.y),g.y,mix(q.w,q.y,aP.y));n=vec3(0,1,0);vU=vec4(aP.x/160.,aP.y,length(q.xy-q.zw),0.);}
  else{float r=min(aP.y,f);p=P3(m,c,r,H);vec3 dt=P3(m,c+1,r,H)-P3(m,c-1,r,H),dv=P3(m,c,min(r+.6,R),H)-P3(m,c,max(r-.6,0.),H);n=normalize(cross(dv,dt)+vec3(0,1e-6,0));vU=vec4(aP.x/160.,r/R,0.,0.);}
  if(H<=0.)p=vec3(0,-9,0);vG=g;p.y+=.27;vL=p;vN=n;vec3 w=p+PR(0).xyz;vW=w;MIRROR(w)gl_Position=PROJ*vec4(w,1.);vD=-(uV*vec4(w,1.)).z;}
