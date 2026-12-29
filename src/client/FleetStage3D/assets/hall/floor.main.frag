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
layout(location=0) out vec4 oC;
#if defined(P_REFL)
#define EMIT(c) oC=vec4(min(c,vec3(30.)),1.)
#else
/* 高亮边缘若直接做多重采样平均会出锯齿，先压缩再解算，后面 comp 通道还原 */
vec3 pack_(vec3 c){c=clamp(c,vec3(0.),vec3(60.));return c/(1.+max(c.r,max(c.g,c.b))*.6);}
#define EMIT(c) oC=vec4(pack_(c),vD)
#endif
in vec3 vW,vN;in float vD;flat in int vZ;uniform vec4 uZones[4];uniform vec4 uZDim; // 区台中心与半宽
#ifdef P_PRE
void shadeStage(){oC=vec4(normalize(mat3(uV)*vN),vD);}
#elif defined(P_SHADOW)
void shadeStage(){}
#else

uniform sampler2DShadow uShC; uniform sampler2D uShD,uAO,uPool; uniform samplerCube uEnvD,uEnvN; uniform sampler3D uPrbD,uPrbN; uniform vec4 uBake; // 探针与地面贴图的还原系数
const vec3 NTINT=vec3(1.22,1.,.74); /* 夜里的天光收一点蓝，和暖调的界面放在一起不打架 */
const vec3 SUNC=vec3(5.35,4.20,2.85);
float ggx(float nh,float r){float a=r*r,a2=a*a,d=nh*nh*(a2-1.)+1.;return a2/(PI*d*d);}
/* 太阳阴影：先找遮挡物距离，再按距离放大半影 */
/* 厂房边界以外的地面没有阴影图，西、北大窗的光斑按几何直接算 */
float slot(float d,float w,float e){return smoothstep(w+e,w-e,abs(d));}
float win(float a,float y,float b,float w){float f=(fract(a/b)-.5)*b,e=.12;return slot(f,w,e)*slot(y-4.5,3.,e)*(1.-slot((fract(f/w*2.+.5)-.5)*w*.5,.035,.05)*.8)*(1.-slot(abs(y-4.5)-1.,.035,.05)*.8)*step(0.,a);}
float sky2(vec3 p){vec2 b=uHall.xy*vec2(2./7.,.4);return max(win(p.z+uSun.z*(uHall.x+p.x)/-uSun.x+uHall.y,(uHall.x+p.x)/-uSun.x*uSun.y,b.y,2.15),win(p.x+uSun.x*(uHall.y+p.z)/-uSun.z+uHall.x,(uHall.y+p.z)/-uSun.z*uSun.y,b.x,2.10));}
float sunVis(vec3 p,vec3 n){if(p.x>uHall.x-.3||p.z>uHall.y-.3)return sky2(p);
  vec4 q=uLVP*vec4(p+n*uSh.w,1.);vec3 c=q.xyz*.5+.5;if(any(lessThan(c,vec3(0)))||any(greaterThan(c,vec3(1))))return 1.;
  float a=ign(gl_FragCoord.xy)*TAU,b=0.,k=0.;const float G=2.39996;
  for(int i=0;i<8;i++){float t=sqrt((float(i)+.5)/8.),g=float(i)*G+a;float d=textureLod(uShD,c.xy+vec2(cos(g),sin(g))*t*.16*uSh.y,0.).r;if(d<c.z-.0004){b+=d;k++;}}
  if(k<.5)return 1.;float pen=clamp((c.z-b/k)*uSh.z*.0105,.007,.11)*uSh.y,s=0.;
  float N=uFx.z*(distance(p,uCam.xyz)<9.?2.:1.);for(int i=0;i<int(N);i++){float t=sqrt((float(i)+.5)/N),g=float(i)*G+a;s+=texture(uShC,vec3(c.xy+vec2(cos(g),sin(g))*t*pen,c.z-.0004));}
  return s/N;
}
/* 空间探针：六个方向的环境立方，随位置三线性插值 */
vec3 prb(sampler3D t,vec3 u,int f){
    float sy=float(textureSize(t,0).y), rows=sy/6.;
    float v=clamp(u.y*(rows-1.),0.,rows-1.)+.5+float(f)*rows;
    return textureLod(t,vec3(u.x,v/sy,u.z),0.).rgb;}
vec3 cube6(sampler3D t,vec3 u,vec3 n){vec3 w=n*n;vec3 a=prb(t,u,n.x>0.?0:1),b=prb(t,u,n.y>0.?2:3),c=prb(t,u,n.z>0.?4:5);return a*a*w.x+b*b*w.y+c*c*w.z;}
vec3 gi(vec3 p,vec3 n){
  float y=max(0.,(p.y-.25)/(uHall.z-.5));vec3 u=vec3(p.x/uHall.x*.5+.5,(-.35+sqrt(.1225+2.6*y))/1.3,p.z/uHall.y*.5+.5);vec3 c=vec3(0);
  if(uK.x>.002)c+=cube6(uPrbD,u,n)*uBake.x*uK.x;if(uK.x<.998)c+=cube6(uPrbN,u,n)*uBake.y*(1.-uK.x)*uK.z*NTINT;return c;
}
vec3 envAt(vec3 p,vec3 d,float r){ // 用厂房外廓校正视差，窗的倒影落在对的位置
  vec3 lo=vec3(-uHall.x,-.02,-uHall.y),hi=vec3(uHall.x,uHall.z,uHall.y),id=1./(d+vec3(1e-5)),t=max((lo-p)*id,(hi-p)*id);float k=min(min(t.x,t.y),t.z);vec3 q=p+d*max(k,0.)-vec3(0.,2.6,0.);
  float l=r*(2.-r)*5.5;vec3 c=vec3(0);if(uK.x>.002)c+=textureLod(uEnvD,q,l).rgb*uK.x;if(uK.x<.998)c+=textureLod(uEnvN,q,l).rgb*(1.-uK.x);return c;
}
vec3 envBrdf(vec3 f0,float r,float nv){vec4 q=r*vec4(-1.,-.0275,-.572,.022)+vec4(1.,.0425,1.04,-.04);float a=min(q.x*q.x,exp2(-9.28*nv))*q.x+q.y;vec2 k=vec2(-1.04,1.04)*a+q.zw;return f0*k.x+k.y;}
float aoAt(){return uFx.y<.5?1.:texture(uAO,gl_FragCoord.xy*uRes.zw).r;}
vec3 poolAt(vec2 p,float l){return textureLod(uPool,p/uHall.xy*.5+.5,l).rgb;}
struct Mat{vec3 alb;float r,m;};
/* 厂房里一个表面点的完整受光：太阳 + 间接漫反射 + 环境反射 + 台面返光 */
vec3 shade(vec3 p,vec3 n,vec3 v,Mat k,float ao,float vis){
  float nv=max(dot(n,v),.02);vec3 f0=mix(vec3(.04),k.alb,k.m),dif=k.alb*(1.-k.m),c=dif*gi(p+n*.12,n)*ao;
  vec3 rf=reflect(-v,n);float sao=clamp(pow(nv+ao,exp2(-16.*k.r-1.))-1.+ao,0.,1.);c+=envAt(p,rf,k.r)*envBrdf(f0,k.r,nv)*sao*1.0;
  float lowk=exp(-max(p.y-uHall.w,0.)*1.9);c+=dif*poolAt(p.xz+n.xz*.34,2.6)*mix(.62,.20,uK.x)*lowk*(.55-.45*n.y);
  float nl=dot(n,uSun.xyz);if(uSun.w>0.&&nl>0.){float s=vis<0.?sunVis(p,n):vis;if(s>0.){vec3 h=normalize(v+uSun.xyz);float nh=max(dot(n,h),0.),vh=max(dot(v,h),0.),a=(k.r+1.)*(k.r+1.)*.125;vec3 F=f0+(1.-f0)*pow(1.-vh,5.);float D=ggx(nh,max(k.r,.12)),G=.25/((nl*(1.-a)+a)*(nv*(1.-a)+a));c+=(dif+min(F*D*G*PI,vec3(6.)))*SUNC*uSun.w*nl*s;}}
  return c;
}

uniform sampler2D uFlD,uFlN,uRefl,uDigit;uniform vec4 uFlS; // 还原系数 昼 夜
vec4 flGI(vec2 p){
  vec2 size=vec2(textureSize(uFlD,0));
  vec2 pixel=(p/uHall.xy*.5+.5)*vec2(1024.,752.);
  // Past the transport lanes, fold only the empty last strip of the atlas.
  vec2 t=max(pixel-(size-64.),vec2(0.));
  vec2 uv=(pixel-t+64.-abs(mod(t,128.)-64.))/size;
  vec3 c=vec3(0);float sun=1.;
  if(uK.x>.002){vec4 a=texture(uFlD,uv);c+=a.rgb*a.rgb*uFlS.x*uK.x;sun=a.a;}
  if(uK.x<.998){vec3 a=texture(uFlN,uv).rgb;c+=a*a*uFlS.y*(1.-uK.x)*uK.z*NTINT;}
  return vec4(c,sun);
}
vec3 mirrorAt(vec3 p,vec3 n,vec3 v,float r){vec2 u=gl_FragCoord.xy*uRes.zw;u+=(mat3(uV)*(n-vec3(0,1,0))).xy*vec2(.10,.16);float d=max(vD,1.);float l=clamp(log2(1.+r*r*uRes.y*2.6/d*2.),0.,6.);return textureLod(uRefl,u,l).rgb;}
vec3 flatShade(vec3 p,vec3 n,vec3 v,Mat k,float ao,float refl){
  float nv=max(dot(n,v),.02);vec3 f0=mix(vec3(.04),k.alb,k.m);vec4 irradiance=flGI(p.xz);vec3 c=k.alb*(irradiance.rgb+poolAt(p.xz,0.)*mix(2.6,1.2,uK.x))*ao;
  vec3 eb=envBrdf(f0,k.r,nv);vec3 rc=uFx.x>.5?mirrorAt(p,n,v,k.r):envAt(p,reflect(-v,n),k.r);c+=rc*eb*refl*mix(ao,1.,.4);
  float nl=dot(n,uSun.xyz);if(uSun.w>0.&&nl>0.){float s=sunVis(p,vec3(0,1,0))*irradiance.w;if(s>0.){vec3 h=normalize(v+uSun.xyz);float nh=max(dot(n,h),0.),vh=max(dot(v,h),0.),a=(k.r+1.)*(k.r+1.)*.125,F=.04+.96*pow(1.-vh,5.),D=ggx(nh,max(k.r,.16)),G=.25/((nl*(1.-a)+a)*(nv*(1.-a)+a));c+=(k.alb+min(F*D*G*PI,5.))*SUNC*uSun.w*nl*s;}}
  return c;}

void shadeStage(){
#ifdef P_REFL
  discard;
#endif
  vec2 p=vW.xz;vec3 V=normalize(uCam.xyz-vW),n=vec3(0,1,0);float px=max(length(fwidth(p)),1e-4);
  float m1=fbm(p*.42),m2=fbm(p*1.9+3.),m3=vn(p*13.)*.6+vn(p*37.)*.4;float dz=1e9;for(int i=0;i<4;i++){vec2 q=abs(p-uZones[i].xy)-uZDim.xy;dz=min(dz,length(max(q,0.))+min(max(q.x,q.y),0.));}
  vec3 alb=mix(vec3(.205,.200,.188),vec3(.268,.262,.246),m1*.7+m2*.3)*(.93+.12*m3);float r=.150+.055*m2+.05*smoothstep(.40,.75,m1);
  /* 接缝：每 5.2 × 4.47 m 一格，胶条略深 */ vec2 g=abs(fract(p/vec2(5.2,4.4667)+vec2(.5,.5))-.5)*vec2(5.2,4.4667);float jn=smoothstep(.011+px,.011-px*.4,min(g.x,g.y))*min(1.,.014/px+.12);alb*=1.-.55*jn;r+=.25*jn;
  /* 通道轮印：沿中轴和外圈，几条不完全重合的弧 */ float tr=0.;for(int i=0;i<4;i++){float o=float(i)*.47-.71;float a=p.x-o-.35*sin(p.y*.23+float(i)*1.7),b=p.y-o*.8-.30*sin(p.x*.19+float(i)*2.3);tr+=smoothstep(.075,.03,abs(a))*vn(vec2(p.y*1.7,float(i)*9.))*step(abs(p.x),2.)+smoothstep(.075,.03,abs(b))*vn(vec2(p.x*1.4,float(i)*5.+2.))*step(abs(p.y),2.);}tr=clamp(tr,0.,1.)*smoothstep(.02,.2,dz);alb*=1.-.26*tr;r+=.13*tr;
  /* 磨痕与油渍 */ float sc=smoothstep(.965,1.,vn(vec2(dot(p,vec2(.8,.6))*31.,dot(p,vec2(-.6,.8))*1.3)))*smoothstep(.5,.7,vn(p*.7+9.));r+=.18*sc;alb*=1.+.14*sc;float oil=smoothstep(.74,.80,vn(p*1.05+31.))*smoothstep(.45,.7,vn(p*4.+1.));alb*=1.-.35*oil;r=mix(r,.12,oil*.7);
  /* 旧黄线：沿区台一圈，磨掉一部分 */ float lw=abs(dz-.30),yl=smoothstep(.040+px*.7,.040-px*.7,lw);float worn=smoothstep(.30,.62,vn(p*3.1+5.)*.55+vn(p*17.)*.45+.10-.25*tr);// Broken paint at the edges of the access lanes
  vec2 marks=abs(p.yx-vec2(14.37,19.08));
  vec2 dash=step(vec2(.25),fract(p/1.65));
  float edge=min(max(marks.x,abs(p.x-2.)-15.),max(marks.y,abs(p.y)-10.8));
  float stroke=1.-smoothstep(.025,.025+px,edge);
  yl=max(yl,stroke*(marks.x<marks.y?dash.x:dash.y)*.67);
  yl*=mix(.25,1.,worn);alb=mix(alb,vec3(.50,.345,.085)*(.8+.3*m3),yl*.82);r=mix(r,.42,yl*.6);
  /* 台边积灰 */ alb*=1.-.22*smoothstep(.10,0.,dz)*(.6+.4*m3);r=clamp(r,.10,.8);
  float bx=vn(p*2.3)-.5,by=vn(p*2.3+17.)-.5;n=normalize(vec3(bx*.018+(vn(p*41.)-.5)*.012*smoothstep(.03,.005,px),1.,by*.018));if(uFx.w>.5){alb=vec3(.35);}
  vec3 c=flatShade(vW,n,V,Mat(alb,r,0.),aoAt(),1.);float ext=length(max(abs(p)-uHall.xy-vec2(8.),0.));c*=mix(.56,1.,exp(-ext*.038));
  EMIT(c);}
#endif

bool invalidSample(vec4 v) {
    return any(isnan(v)) || any(isinf(v));
}
void main(){
    shadeStage();
    if(invalidSample(oC)) discard;
    oC=clamp(oC,vec4(-65504.),vec4(65504.));
}
