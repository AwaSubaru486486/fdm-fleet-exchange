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
#define P_PRE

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

layout(location=0) in vec2 aP;out vec3 vW,vN,vL;flat out int vI;out float vD;
void main(){vI=aI;vec4 h=PR(3);vec3 a=vec3(1.0,.42,-.30),d=h.xyz+vec3(.0,.17,-.02),e=vec3(.50,.98,-.36);float t=aP.x;vec3 p,T;
  if(t<.5){float s=t*2.,u=1.-s;vec3 b=a+vec3(-.05,.42,-.02),c=e+vec3(.34,.06,.0);p=a*u*u*u+b*3.*u*u*s+c*3.*u*s*s+e*s*s*s;T=(b-a)*u*u+(c-b)*2.*u*s+(e-c)*s*s;}
  else{float s=t*2.-1.,u=1.-s;vec3 b=e+vec3(-.30,-.05,.0),c=d+vec3(.04,max(.16,.86-d.y),-.04);p=e*u*u*u+b*3.*u*u*s+c*3.*u*s*s+d*s*s*s;T=(b-e)*u*u+(c-b)*2.*u*s+(d-c)*s*s;}
  T=normalize(T+1e-5);vec3 x=normalize(cross(vec3(.01,.01,1),T)),y=cross(T,x),n=x*cos(aP.y)+y*sin(aP.y);p+=n*.0062;vL=p;vN=n;vec3 w=p+PR(0).xyz;vW=w;MIRROR(w)gl_Position=PROJ*vec4(w,1.);vD=-(uV*vec4(w,1.)).z;}
