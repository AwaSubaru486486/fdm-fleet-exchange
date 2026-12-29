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
layout(location=0) in vec3 aP;layout(location=1) in vec3 aN;layout(location=2) in vec4 aM;centroid out vec3 vW,vN;out vec2 vU;out float vD;flat out vec2 vM;
#ifdef P_ENV
uniform mat4 uEVP;
#endif
void main(){vW=aP;vN=aN;vM=aM.xy;vU=aM.zw;vec3 w=aP;MIRROR(w)
#ifdef P_SHADOW
  if(abs(aM.x-26.)<.5||(abs(aM.x-23.)<.5&&abs(aM.y-1.)<.5))w=vec3(0.,-90.,0.); // 天空只是背景板，不挡太阳；天窗是乳白玻璃，只透漫射光
#endif
#ifdef P_ENV
  gl_Position=uEVP*vec4(w,1.);
#else
  gl_Position=PROJ*vec4(w,1.);
#endif
  vD=-(uV*vec4(w,1.)).z;}
