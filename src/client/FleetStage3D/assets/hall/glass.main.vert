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

uniform sampler2D uPrn; layout(location=7) in int aI;
#define PR(k) texelFetch(uPrn,ivec2(k,vI),0)

layout(location=0) in vec3 aP;layout(location=1) in vec3 aN;layout(location=2) in vec4 aM;out vec3 vW,vN,vL;flat out int vI;out vec2 vU;
void main(){vI=aI;vec3 p=aP,n=aN;vec4 o=PR(0);if(aM.y>4.5){float a=o.w,c=cos(a),s=sin(a);vec2 q=p.xz-vec2(-.452,.472);p.xz=vec2(-.452,.472)+vec2(q.x*c-q.y*s,q.x*s+q.y*c);n.xz=vec2(n.x*c-n.z*s,n.x*s+n.z*c);}vU=aM.zw;vL=p;vN=n;vW=p+o.xyz;gl_Position=uVP*vec4(vW,1.);}
