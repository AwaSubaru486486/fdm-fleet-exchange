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
uniform sampler2D uPrn;in vec3 vW,vN;in float vD;flat in int vZ;uniform vec4 uZones[4];uniform vec4 uPitch; // 机位间距 xz，编号位置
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
vec3 flGI(vec2 p){float far_=smoothstep(-.4,1.2,max(p.x-uHall.x,p.y-uHall.y));if(far_>.99)return gi(vec3(p.x,.3,p.y),vec3(0,1,0));vec3 g=far_>0.?gi(vec3(p.x,.3,p.y),vec3(0,1,0)):vec3(0);vec2 u=p/uHall.xy*.5+.5; /* 厂房外多铺的那段地面改用探针，没有贴图可取 */ vec3 c=vec3(0);if(uK.x>.002){vec3 a=texture(uFlD,u).rgb;c+=a*a*uFlS.x*uK.x;}if(uK.x<.998){vec3 a=texture(uFlN,u).rgb;c+=a*a*uFlS.y*(1.-uK.x)*uK.z*NTINT;}return mix(c,g,far_);}
vec3 mirrorAt(vec3 p,vec3 n,vec3 v,float r){vec2 u=gl_FragCoord.xy*uRes.zw;u+=(mat3(uV)*(n-vec3(0,1,0))).xy*vec2(.10,.16);float d=max(vD,1.);float l=clamp(log2(1.+r*r*uRes.y*2.6/d*2.),0.,6.);return textureLod(uRefl,u,l).rgb;}
vec3 flatShade(vec3 p,vec3 n,vec3 v,Mat k,float ao,float refl){
  float nv=max(dot(n,v),.02);vec3 f0=mix(vec3(.04),k.alb,k.m);vec3 c=k.alb*(flGI(p.xz)*1.0+poolAt(p.xz,0.)*mix(2.6,1.2,uK.x))*ao;
  vec3 eb=envBrdf(f0,k.r,nv);vec3 rc=uFx.x>.5?mirrorAt(p,n,v,k.r):envAt(p,reflect(-v,n),k.r);c+=rc*eb*refl*mix(ao,1.,.4);
  float nl=dot(n,uSun.xyz);if(uSun.w>0.&&nl>0.){float s=sunVis(p,vec3(0,1,0));if(s>0.){vec3 h=normalize(v+uSun.xyz);float nh=max(dot(n,h),0.),vh=max(dot(v,h),0.),a=(k.r+1.)*(k.r+1.)*.125,F=.04+.96*pow(1.-vh,5.),D=ggx(nh,max(k.r,.16)),G=.25/((nl*(1.-a)+a)*(nv*(1.-a)+a));c+=(k.alb+min(F*D*G*PI,5.))*SUNC*uSun.w*nl*s;}}
  return c;}

#define PB(k) texelFetch(uPrn,ivec2(k,id),0)
void shadeStage(){
#ifdef P_REFL
  if(vW.y<0.)discard;
#endif
  vec2 p=vW.xz,q=p-uZones[vZ].xy;vec3 V=normalize(uCam.xyz-vW),n=normalize(vN);float px=max(length(fwidth(p)),1e-4);vec3 emi=vec3(0);
  float m2=fbm(p*1.7+3.),m3=vn(p*19.)*.6+vn(p*47.)*.4;Mat k=Mat(vec3(.128,.126,.121)*(.90+.14*m2+.10*m3),.34+.16*m2,0.);
  if(n.y>.9){vec2 cell=floor(q/uPitch.xy+2.5);vec2 b=q-(cell-2.)*uPitch.xy;bool on=all(greaterThanEqual(cell,vec2(0)))&&all(lessThanEqual(cell,vec2(4)));int id=vZ*25+int(cell.y)*5+int(cell.x);
    vec2 h=uPitch.xy*.5,e=h-abs(b);float ed=min(e.x,e.y);
    if(on){float seam=smoothstep(.006+px,.006-px*.4,ed)*min(1.,.010/px+.15);k.alb*=1.-.6*seam;k.r+=.2*seam;
      vec4 st=PB(1),al=PB(9),sl=PB(6),nt=PB(7);
      /* 外圈嵌条：未确认告警；内圈嵌条：通信状态。平时是熄灭的深色凹槽 */
      vec2 f1=h-.075,f2=h-.135;vec2 d1=abs(abs(b)-f1),d2=abs(abs(b)-f2);float w=px*.9;
      float l1=max(smoothstep(.017+w,.017-w,d1.x)*step(abs(b.y),f1.y+.017),smoothstep(.017+w,.017-w,d1.y)*step(abs(b.x),f1.x+.017))*min(1.,.03/px+.35);
      float l2=max(smoothstep(.010+w,.010-w,d2.x)*step(abs(b.y),f2.y+.01),smoothstep(.010+w,.010-w,d2.y)*step(abs(b.x),f2.x+.01))*min(1.,.016/px+.45);
      float s=d2.x<d2.y?b.y:b.x;float dash=nt.x>.5?smoothstep(.02,.0,abs(fract(s/.23)-.5)*.23-.075):smoothstep(.02,.0,abs(fract(s/.115)-.5)*.115-.02);
      k.alb*=1.-.55*l1;k.r=mix(k.r,.2,l1);emi+=al.rgb*l1*al.w;float cm=max(nt.x,nt.y);emi+=vec3(.80,.86,.90)*l2*dash*cm*mix(.34,.75,uK.x);k.alb=mix(k.alb,vec3(.5),l2*dash*cm*.6);
      /* 喷涂编号 */ vec2 t=(b-uPitch.zw)/vec2(.25*1.95,.25)+.5;if(all(greaterThan(t,vec2(0)))&&all(lessThan(t,vec2(1)))){int num=id+1;int dg=int(t.x*3.);int v=dg==0?num/100:dg==1?num/10%10:num%10;vec2 u=vec2((float(v)+fract(t.x*3.))/10.,t.y);float a=textureGrad(uDigit,u,dFdx(t)*vec2(.3,1.),dFdy(t)*vec2(.3,1.)).r;a*=.80+.20*smoothstep(.25,.5,vn(p*21.));k.alb=mix(k.alb,vec3(.66,.645,.61),a*.92);k.r=mix(k.r,.5,a);emi+=vec3(1.,.95,.86)*a*mix(.030,.050,uK.x)*smoothstep(.55,.95,normalize(uCam.xyz-vW).y);/* 俯视时像反光漆，编号总读得出 */}
      /* 选中：四角嵌灯 */ vec2 c4=abs(abs(b)-(h-.025));float cr=max(step(abs(abs(b.x)-(h.x-.17)),.17)*smoothstep(.016+w,.016-w,c4.y),step(abs(abs(b.y)-(h.y-.17)),.17)*smoothstep(.016+w,.016-w,c4.x));emi+=vec3(1.,.42,.17)*cr*(sl.x*1.5+sl.y*.35)*mix(1.,1.7,uK.x);
      k.alb*=1.-.2*nt.z;}
    /* 机脚周围的磨痕 */ n=normalize(vec3((vn(p*3.)-.5)*.02,1.,(vn(p*3.+9.)-.5)*.02));
  }else k=Mat(vec3(.06),.4,0.);
  if(uFx.w>.5){k=Mat(vec3(.3),.6,0.);emi*=0.;}
#ifdef P_REFL
  vec3 c=k.alb*(flGI(p)+poolAt(p,0.));
#else
  vec3 c=n.y>.9?flatShade(vW,n,V,k,aoAt(),.9):shade(vW,normalize(vN),V,k,aoAt(),-1.);
#endif
  EMIT(c+emi);}
#endif

bool invalidSample(vec4 v) {
    return any(isnan(v)) || any(isinf(v));
}
void main(){
    shadeStage();
    if(invalidSample(oC)) discard;
    oC=clamp(oC,vec4(-65504.),vec4(65504.));
}
