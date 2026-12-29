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
in vec2 vT;layout(location=0) out vec4 oC;uniform sampler2D uTex;uniform vec3 uPar;
void shadeStage(){vec2 d=uPar.xy;vec3 a=vec3(0);for(int y=-1;y<=1;y++)for(int x=-1;x<=1;x++)a+=texture(uTex,vT+vec2(x,y)*d).rgb*float((2-abs(x))*(2-abs(y)));oC=vec4(a/16.*uPar.z,1.);}

bool invalidSample(vec4 v) {
    return any(isnan(v)) || any(isinf(v));
}
void main(){
    shadeStage();
    if(invalidSample(oC)) oC=vec4(0.);
    oC=clamp(oC,vec4(-65504.),vec4(65504.));
}
