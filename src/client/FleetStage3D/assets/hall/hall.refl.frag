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
#define P_REFL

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
centroid in vec3 vW,vN;in vec2 vU;in float vD;flat in vec2 vM;
#ifdef P_PRE
void shadeStage(){if(abs(vM.x-26.)<.5){oC=vec4(0.,0.,1.,vD);return;}oC=vec4(normalize(mat3(uV)*vN),vD);}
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
  if(vM.y>=8.)p.xz=min(p.xz,uHall.xy-vec2(2.45,2.1));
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

uniform vec3 uStock[8];
vec3 skyCard(vec2 u,vec3 w){ // 窗外：白天过曝的暖白天空，夜里暮蓝，底部是虚掉的树影和几点灯
  float h=u.y;bool west=w.x<-uHall.x+.5;float s=west?w.z:w.x;vec3 d=mix(vec3(2.25,2.20,2.05),vec3(1.45,1.90,2.55),smoothstep(0.,1.,h));float hz=.14+.10*vn(vec2(s*.33,1.))+.04*vn(vec2(s*1.3,3.)),land=smoothstep(hz+.10,hz-.10,h);d=mix(d,vec3(1.30,1.24,1.10),land*.7);
  vec3 n=mix(vec3(.066,.060,.070),vec3(.018,.026,.046),pow(smoothstep(.05,1.,h),.6));n+=vec3(.085,.038,.016)*exp(-abs(h-hz)*7.)*(west?1.:.30);n=mix(n,vec3(.010,.012,.017),land*.85);
  vec2 q=vec2(s*2.1,h*16.),c=floor(q),j=vec2(h21(c),h21(c+9.))*.5+.25;float r=length(fract(q)-j),on=step(.91,h21(c+3.))*land;n+=mix(vec3(1.,.60,.26),vec3(.75,.85,1.),step(.8,h21(c+5.)))*on*smoothstep(.20,.10,r)*.20;return d*uK.x+n*(1.-uK.x)*uK.z*.52;}
void shadeStage(){int M=int(vM.x+.5);vec3 n=normalize(vN),V=normalize(uCam.xyz-vW);
#ifdef P_REFL
  if(vW.y<0.)discard;V=normalize(vec3(uCam.x,-uCam.y,uCam.z)-vW);
#endif
#ifdef P_ENV
  V=n;
#endif
  if(M==35){
    vec2 size=vec2(2.,uHall.y*.4-.9);
    vec2 slope=V.xz/max(-V.y,.02), uv=vU*size;
    vec2 cell=size/vec2(2.,4.), st=uv+slope*.23;
    vec2 gap=(.5-abs(fract(st/cell)-.5))*cell-.035-abs(slope)*.06;
    vec2 aperture=size*.5-abs(uv+slope*.35-size*.5);
    vec2 aa=max(vec2(.005),fwidth(st)*.6);
    vec2 mask=smoothstep(-aa,aa,min(gap,aperture));
    vec3 light=vec3(1.45,1.50,1.56)*uK.x+vec3(.030,.052,.105)*(1.-uK.x)*uK.z*.9;
    EMIT(light*mix(.08,1.,mask.x*mask.y));return;}
  if(M==26){vec3 c=skyCard(vU,vW);
#ifdef P_ENV
    c*=1.35;
#endif
    EMIT(c);return;}
  Mat k=Mat(vec3(.3),.5,0.);float px=max(length(fwidth(vW)),1e-4);
  if(M==23){vec2 s=vec2(vW.x+vW.z,vW.y);float st=fbm(vec2(s.x*.8,s.y*.35)),dn=smoothstep(0.,1.6,vW.y);k=Mat(mix(vec3(.50,.485,.45),vec3(.56,.545,.51),st),.82,0.);k.alb*=mix(.80,1.,dn);k.alb*=1.-.16*smoothstep(.55,.85,fbm(vec2(s.x*3.,s.y*.5)));if(vW.y<1.12){k.alb=vec3(.155,.165,.160)*(.9+.2*st);k.r=.45;}k.alb*=1.-.5*smoothstep(.012+px,.012-px,abs(vW.y-1.12));}
  else if(M==24)k=Mat(vec3(.36,.355,.34)*(.9+.2*vn(vW.xy*3.+vW.z)),.6,0.);
  else if(M==25||M==36)k=Mat(vec3(.055,.056,.058),.42,.3);else if(M==34)k=Mat(vec3(.40,.39,.37)*(.9+.2*vn(vW.xz*.7)),.8,0.);
  else if(M==28)k=Mat(vec3(.34,.335,.32),.45,.4);else if(M==0)k=Mat(vec3(.10,.115,.13),.4,.2);
  else if(M==29)k=Mat(mix(vec3(.16,.20,.25),vec3(.30,.29,.27),step(.5,h21(floor(vW.xz*1.1)))),.5,0.);
  else if(M==30)k=Mat(vec3(.34,.255,.165)*(.8+.4*vn(vec2(vW.x*3.,vW.z*24.))),.5,0.);
  else if(M==31)k=Mat(uStock[int(vM.y+.5)&7],.45,0.);else if(M==13)k=Mat(vec3(.045),.4,0.);else if(M==32)k=Mat(vec3(.36,.040,.028),.35,0.);else if(M==33){k=Mat(vec3(.36,.245,.135)*(.85+.25*vn(vW.xz*5.+vW.y*3.)),.75,0.);k.alb*=1.-.35*smoothstep(.02,.012,abs(fract(vW.y/.37-.38)-.5)*.37);}else if(M==7)k=Mat(vec3(.02),.6,0.);else if(M==12)k=Mat(vec3(.6),.3,1.);
  if(uFx.w>.5)k=Mat(vec3(.45),.6,0.);
#ifdef P_ENV
  vec3 c=k.alb*(1.-k.m*.5)*gi(vW+n*.12,n);float nl=dot(n,uSun.xyz);if(uSun.w>0.&&nl>0.)c+=k.alb*SUNC*uSun.w*nl*sunVis(vW,n);
#else
  vec3 c=shade(vW,n,V,k,aoAt(),-1.);
#endif
  if(vM.y>=8.) {
    vec3 task=vec3(1.,.8,.52)*vU.x+vec3(.72,.84,1.)*vU.y;
    c+=k.alb*task*mix(1.,.61,uK.x);
    if(M==11)c+=vec3(1.,.88,.69)*mix(.65,1.4,uK.x);
  }
  float up=smoothstep(uHall.z+.5,uHall.z+5.4,vW.y)*smoothstep(uHall.z-1.4,uHall.z+1.2,uCam.y);
#ifndef P_ENV
  c=mix(c,uBg.rgb,up*up*.96);
#endif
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
