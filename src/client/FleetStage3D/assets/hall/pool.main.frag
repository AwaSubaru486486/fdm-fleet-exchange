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
layout(location=0) out vec4 oC;in vec2 vP;flat in vec4 vB;flat in vec2 vK;uniform sampler2D uFoot;uniform float uFootS;void main(){if(vK.x<.5){float a=texture(uFoot,vP*.5+.5).r;float z=vP.y*2.4+.9;a=a*a*uFootS*smoothstep(1.,.55,max(abs(vP.x),vP.y))*mix(1.,mix(.16,1.,vK.y),smoothstep(.94,1.10,z));oC=vec4(vB.rgb*a,1.);}else{float d=length(vP);oC=vec4(vB.rgb*pow(max(0.,1.-d),2.2),1.);}}
