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
in vec2 vT;layout(location=0) out vec4 oC;uniform sampler2D uTex;uniform vec3 uPar;void main(){vec4 c=texture(uTex,vT),s=c*2.;float w=2.;for(int i=0;i<12;i++){float a=float(i)*2.39996,t=sqrt((float(i)+.5)/12.)*3.2;vec4 q=texture(uTex,vT+vec2(cos(a),sin(a))*t*uPar.xy);float k=1.-min(1.,abs(q.a-c.a)*3.);s+=q*k;w+=k;}oC=mix(c,s/w,c.a);}
