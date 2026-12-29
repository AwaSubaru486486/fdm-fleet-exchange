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

uniform sampler2D uPrn;
#define PR(k) texelFetch(uPrn,ivec2(k,vI),0)
#define HIDE {float hd_=PR(6).w;if(hd_>.004&&fract(52.9829189*fract(dot(gl_FragCoord.xy,vec2(.06711056,.00583715))))<hd_)discard;} // 近景让位：网点溶解

in vec3 vW,vN,vL;flat in int vI;in vec4 vU;in float vD;flat in vec4 vG;uniform float uCap;uniform float uHollow[16];

bool usableDirection(vec3 value){
    float squared=dot(value,value);
    return squared>1e-20 && !isinf(squared) && !isnan(squared);
}
vec3 unitOr(vec3 value,vec3 fallback){
    return usableDirection(value) ? normalize(value) : fallback;
}
#ifdef P_PRE
void shadeStage(){if(uCap>.5&&uHollow[int(vG.x+.5)]>.5&&vU.y<.86)discard;vec3 n=unitOr(vN,vec3(0.,1.,0.));if(!gl_FrontFacing&&uCap<.5)n=-n;oC=vec4(normalize(mat3(uV)*n),vD);}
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

uniform sampler3D uCham; uniform float uChamS;
/* 舱内体积：r 舱灯，g 朝外的通透度 */
vec2 chm(vec3 u,int f){
    vec3 dim=vec3(textureSize(uCham,0)), size=dim/vec3(1.,6.,1.);
    u.y=clamp(u.y,0.,1.);
    vec3 coord=u*(size-1.)+.5;
    coord.y+=float(f)*size.y;
    vec2 a=textureLod(uCham,coord/dim,0.).rg;
    return a*a;}
vec2 chamAt(vec3 p,vec3 n){vec3 u=clamp((p+n*.03-vec3(-.455,.19,-.44))/vec3(.91,.895,.88),0.,1.),w=n*n;vec2 c=chm(u,n.x>0.?0:1)*w.x+chm(u,n.y>0.?2:3)*w.y+chm(u,n.z>0.?4:5)*w.z;return vec2(c.x*uChamS,c.y);}
/* 舱灯的镜面高光：两条灯带取最近点 */
vec3 ledSpec(vec3 p,vec3 n,vec3 v,vec3 f0,float r){vec3 s=vec3(0);for(int k=0;k<2;k++){vec3 q=vec3(clamp(p.x+reflect(-v,n).x*.4,-.38,.38),1.09,k==0?.404:-.404)-p;float d=dot(q,q);vec3 l=q/sqrt(d);float nl=max(dot(n,l),0.);if(nl<=0.)continue;vec3 h=normalize(l+v);float vh=max(dot(v,h),0.);s+=(f0+(1.-f0)*pow(1.-vh,5.))*ggx(max(dot(n,h),0.),max(r,.18))*nl*.0076/(d+.02);}return s;}

void shadeStage(){
  vec3 faceArea=cross(dFdx(vW),dFdy(vW));
#ifdef P_REFL
  if(vW.y<0.)discard;bool ff=!gl_FrontFacing;vec3 V=normalize(vec3(uCam.x,-uCam.y,uCam.z)-vW);V.y=abs(V.y);
#else
  bool ff=gl_FrontFacing;vec3 V=normalize(uCam.xyz-vW);
#endif
  HIDE bool hol=uHollow[int(vG.x+.5)]>.5;if(uCap>.5&&hol&&vU.y<.86)discard;
  vec4 st=PR(1),hd=PR(3),fl=PR(4),nt=PR(7),hx=PR(8);vec3 n=unitOr(vN,vec3(0.,1.,0.)),alb=fl.rgb,emi=vec3(0);float pw=length(fwidth(vL)),r=.44,top=vG.y+.27,ao=aoAt();
  if(uCap<.5){bool ins=!ff;if(ins)n=-n;
    // Keep the oriented mesh normal if no geometric normal is defined.
    if(usableDirection(faceArea)){
      vec3 gn=normalize(faceArea);
      if(dot(gn,V)<0.)gn=-gn;
      n=unitOr(mix(n,gn,vG.w),n);
    }
    float lh=.0058,k=(vL.y-.27)/lh,fd=smoothstep(.75,.18,fwidth(k)),b=cos(fract(k)*TAU);n=unitOr(n+vec3(0,1,0)*sin(fract(k)*TAU)*-.42*fd,n);ao*=mix(1.,.80+.20*b,fd*.8);r=mix(.44,.36,fd);alb*=.95+.08*h21(vec2(floor(k),float(vI)));if(ins)ao*=mix(.30,1.,smoothstep(.22,0.,top-vL.y));}
  else{vec2 q=vL.xz;float w=length(fwidth(q)),d=(1.-vU.y)*vU.z;float ly=floor(vG.y/.0058);vec2 e=mod(ly,2.)<1.?vec2(.707,.707):vec2(.707,-.707);
    if(!hol){float s=abs(fract(dot(q,e)*46.)-.5),lin=smoothstep(.17+w*30.,.17-w*30.,s),wall=smoothstep(.022+w,.022-w,d),sol=max(wall,lin);sol=mix(sol,.62,smoothstep(.006,.016,w));alb*=mix(.12,1.,sol);ao*=mix(.6,1.,sol);}
    float dd=length(q-hd.xz);emi+=vec3(1.,.30,.07)*hd.w*(.9*exp(-dd*60.)+.04*exp(-dd*12.));if(vU.y>.8){float a=fract(hx.x-vU.x);emi+=vec3(1.,.30,.07)*hd.w*.55*exp(-a*18.)*smoothstep(.8,.9,vU.y)*step(hx.y,.5);}}
  if(uCap<.5){float tp=top-vL.y,a=fract(hx.x-vU.x);emi+=vec3(1.,.30,.07)*hd.w*exp(-tp*170.)*(.12+.8*exp(-a*16.)*step(hx.y,.5));}
  if(uFx.w>.5)alb=vec3(.42);
  vec2 q=chamAt(vL,n);vec3 c=alb*(q.x*st.rgb*uK.y*mix(1.,ao,.85)+q.y*gi(vW+vec3(0.,.8,.5),normalize(vec3(0.,.8,.6)))*1.2*ao)+ledSpec(vL,n,V,vec3(.04),max(r,min(pw*22.,.7)))*st.rgb*uK.y*ao*smoothstep(.030,.008,pw);
  c+=alb*st.rgb*uK.y*.0012;if(uSun.w>0.){float nl=max(dot(n,uSun.xyz)*.85+.15,0.);c+=alb*SUNC*uSun.w*nl*sunVis(vW,n)*.8;}
  c+=emi;c*=1.-nt.z*.5;EMIT(c);
}
#endif

bool invalidSample(vec4 v) {
    return any(isnan(v)) || any(isinf(v));
}
void main(){
    shadeStage();
    if(invalidSample(oC)) discard;
    oC=clamp(oC,vec4(-65504.),vec4(65504.));
}
