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
in vec2 vT;layout(location=0) out vec4 oC;uniform sampler2D uTex;vec3 P(vec2 uv,float d){vec2 n=uv*2.-1.;return vec3((n.x+uP[2][0])*d/uP[0][0],(n.y+uP[2][1])*d/uP[1][1],-d);}
void main(){vec4 g=texture(uTex,vT);float d=g.a;if(d<=0.||d>300.){oC=vec4(1);return;}vec3 p=P(vT,d),n=g.xyz;float R=.50,rs=clamp(R*uP[1][1]/d*.5,4.*uRes.w,.35),s=0.,ph=ign(gl_FragCoord.xy)*TAU,asp=uRes.y/uRes.x;
  for(int i=0;i<12;i++){float t=(float(i)+.6)/12.,an=t*TAU*3.+ph;vec2 uv=vT+vec2(cos(an)*asp,sin(an))*t*rs;float dd=textureLod(uTex,uv,0.).a;if(dd<=0.)dd=400.;vec3 q=P(uv,dd)-p;float vv=dot(q,q),vn=dot(q,n)-.010-d*.0005,f=max(R*R-vv,0.);s+=f*f*f*max(vn/(.004+vv),0.);}
  oC=vec4(pow(clamp(1.-s*2.4/(pow(R,6.)*12.),0.,1.),1.3));}
