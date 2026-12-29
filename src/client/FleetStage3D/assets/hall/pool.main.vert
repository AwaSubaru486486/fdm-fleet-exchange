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
layout(location=0) in vec2 aP;layout(location=1) in vec4 aA;layout(location=2) in vec4 aB;out vec2 vP;flat out vec4 vB;flat out vec2 vK;void main(){vec2 s=aA.z<.5?vec2(2.4):vec2(aA.w);vec2 o=aA.z<.5?vec2(0.,.9):vec2(0);vP=aP;vB=aB;vK=aA.zw;vec2 w=aA.xy+o+aP*s;gl_Position=vec4(w/uHall.xy,0.,1.);}
