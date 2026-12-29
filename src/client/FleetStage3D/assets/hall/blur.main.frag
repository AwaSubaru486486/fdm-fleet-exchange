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
in vec2 vT;layout(location=0) out vec4 oC;uniform sampler2D uTex,uTex2;uniform vec2 uDir;
void main(){float d=texture(uTex2,vT).a;vec4 s=vec4(0);float w=0.;for(int i=-3;i<=3;i++){vec2 u=vT+uDir*float(i);float dd=texture(uTex2,u).a,k=exp(-float(i*i)*.14)*max(0.,1.-abs(dd-d)*(6./(1.+d*.08)))+1e-4;s+=texture(uTex,u)*k;w+=k;}oC=s/w;}
