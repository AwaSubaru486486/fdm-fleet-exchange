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
in vec2 vT;layout(location=0) out vec4 oC;uniform sampler2D uTex;uniform vec4 uPar; // 焦距 光圈 最大半径 清晰带
float coc(float d){return clamp(abs(d-uPar.x)-uPar.w,0.,99.)/max(d,.1)*uPar.y;}
void main(){vec4 c0=textureLod(uTex,vT,0.);float r0=min(coc(c0.a),uPar.z);vec3 s=c0.rgb;float w=1.,ph=ign(gl_FragCoord.xy)*TAU,R=max(r0,uPar.z*.30);
  for(int i=0;i<64;i++){float t=sqrt((float(i)+.5)/64.),a=float(i)*2.39996+ph;vec4 q=textureLod(uTex,vT+vec2(cos(a)*uRes.y/uRes.x,sin(a))*t*R,0.);float rq=min(coc(q.a),uPar.z),k=q.a>=c0.a-.2?min(rq,r0*1.6):rq,m=smoothstep(t*R-.0022,t*R+.0012,k);s+=q.rgb*m;w+=m;}oC=vec4(s/w,smoothstep(.0008,.0032,r0));}
