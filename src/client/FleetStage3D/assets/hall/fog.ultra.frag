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
in vec2 vT;layout(location=0) out vec4 oC;uniform sampler2D uTex;uniform sampler2DShadow uShC;uniform sampler2D uPool;uniform mat4 uIV;vec3 P(vec2 uv,float d){vec2 n=uv*2.-1.;return vec3((n.x+uP[2][0])*d/uP[0][0],(n.y+uP[2][1])*d/uP[1][1],-d);}
void main(){float d=texture(uTex,vT).a;if(d<=0.)d=400.;vec3 v=(uIV*vec4(P(vT,1.),0.)).xyz,o=uCam.xyz;vec3 lo=vec3(-uHall.x,0.,-uHall.y),hi=vec3(uHall.x,uHall.z,uHall.y),a=(lo-o)/v,b=(hi-o)/v,mn=min(a,b),mx=max(a,b);float t0=max(max(mn.x,mn.y),max(mn.z,0.)),t1=min(min(mx.x,mx.y),min(mx.z,d));
  if(t1<=t0){oC=vec4(0,0,0,1);return;}const int N=24;float st=(t1-t0)/float(N),j=ign(gl_FragCoord.xy),L=length(v),s=0.;vec3 g=vec3(0);vec3 dir=v/L;float cs=dot(dir,uSun.xyz),ph=.10+.90*pow(max(cs*.5+.5,0.),4.);
  for(int i=0;i<N;i++){vec3 p=o+v*(t0+(float(i)+j)*st);if(uSun.w>0.){vec4 q=uLVP*vec4(p,1.);s+=texture(uShC,q.xyz*.5+.5);}if(uK.x<.99){float h=exp(-max(p.y,0.)*.75);g+=textureLod(uPool,p.xz/uHall.xy*.5+.5,4.).rgb*h;}}
  float dl=st*L;vec3 c=vec3(5.35,4.35,3.15)*uSun.w*s*dl*ph*.0078*mix(.26,1.,smoothstep(2.,9.,uCam.y))*uK.w/* 镜头贴着机器时光束压淡，近景不发灰 */+g*dl*.010*uK.w*(1.-uK.x);float len=(t1-t0)*L;vec3 amb=mix(vec3(.0125,.014,.0185)*1.1,vec3(.062,.074,.092),uK.x);float T=exp(-max(len-9.,0.)*.0052*uK.w);oC=vec4(c+amb*(1.-T),T);}
