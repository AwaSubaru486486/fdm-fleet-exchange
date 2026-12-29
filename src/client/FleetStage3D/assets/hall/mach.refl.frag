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

centroid in vec3 vW,vN,vL;flat in int vI,vM;centroid in vec2 vU;in float vD,vAO;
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
uniform sampler2D uDigit;
void shadeStage(){
#ifdef P_REFL
  if(vW.y<0.)discard;
#endif
  HIDE
  vec4 st=PR(1),lp=PR(2),hd=PR(3),fl=PR(4),sl=PR(6),nt=PR(7);
  vec3 n=normalize(vN),V=normalize(uCam.xyz-vW),emi=vec3(0);
#ifdef P_REFL
  V.y=-V.y;V=normalize(vec3(uCam.x,-uCam.y,uCam.z)-vW);V.y=abs(V.y);
#endif
  Mat k=Mat(vec3(.3),.5,0.);float px=max(length(fwidth(vL)),1e-4),far=smoothstep(.004,.02,px),wear=vn(vL.xy*9.+float(vI)*3.7)*.5+vn(vL.zy*23.)*.5;
  bool in_=max(abs(vL.x+n.x*.03),abs(vL.z*1.03+n.z*.03))<.474&&vL.y>.168&&vL.y<1.118;
  if(vM==0){k=Mat(vec3(.52,.515,.50),.36,.85);float g=min(abs(vU.x),abs(vU.y));k.alb*=mix(1.,.42,smoothstep(.0055,.003,g)*smoothstep(.026,.008,px));k.r+=.10*wear;}
  else if(vM==1){k=Mat(vec3(.052,.052,.053),.48+.10*wear,0.);k.alb*=1.+.10*(vn(vL.xy*260.+vL.zz*190.)-.5)*(1.-far);}
  else if(vM==2){vec2 q=vL.xz;float s=h21(floor(q*420.));k=Mat(mix(vec3(.13,.092,.055),vec3(.17,.125,.075),vn(q*5.+float(vI))),.42+.22*s*(1.-far),.25);vec2 g=abs(fract(q*10.+.5)-.5)/10.;k.alb*=1.-.28*smoothstep(.0016+px,.0016-px*.2,min(g.x,g.y))*min(1.,.002/px);emi+=vec3(1.,.42,.16)*sl.z*.35;}
  else if(vM==3){k=Mat(vec3(.055),.38,0.);if(vL.z-hd.z>.058){ /* 喷头正面：浅色罩壳、风扇、一道橙色腰线 */
    vec2 q=vL.xy-hd.xy-vec2(0.,.108);float rr=length(q),an=atan(q.y,q.x);k.alb=vec3(.40,.395,.385);float w=px;float ring=smoothstep(w,-w,rr-.036);vec3 f=vec3(.022)*(.6+.8*smoothstep(.1,.5,abs(fract(an*7./TAU+rr*14.+uCam.w*hd.w*1.7)-.5)));f=mix(f,vec3(.09),smoothstep(w,-w,rr-.012));f=mix(f,vec3(.05),smoothstep(w*.7,-w*.7,abs(abs(q.x)-abs(q.y))-.0012)*step(.012,rr));k.alb=mix(k.alb,f,ring);k.alb=mix(k.alb,vec3(.12),smoothstep(w,-w,abs(rr-.0385)-.0016));k.alb=mix(k.alb,vec3(.55,.17,.045),smoothstep(w,-w,abs(q.y+.0475)-.0022));}}
  else if(vM==4){float x=vU.x/.86+.5,w=px*1.2;k=Mat(vec3(.012),.25,0.);float seg=smoothstep(st.w+w,st.w-w,x);vec3 bc=mix(mix(vec3(1.,.80,.56),vec3(1.,.42,.05),step(.5,lp.g)),vec3(1.,.035,.02),step(.5,lp.r));emi+=bc*(seg*1.9+.05)*lp.w;}
  else if(vM==5){vec2 q=vU/vec2(.113,.039);float w=px*22.;k=Mat(vec3(.006),.10,0.);float on=lp.w;vec3 ic=vec3(.92,.87,.78);
    /* 机器自带的小屏：大字是进度，下面一条是同一个数 */ emi+=on*ic*.035;float has=step(.004,st.w);int pc=int(clamp(st.w,0.,1.)*100.+.0001);vec2 t=(q-vec2(-.80,-.30))/vec2(1.25,1.05);
    if(all(greaterThan(t,vec2(0)))&&all(lessThan(t,vec2(1)))){int dg=int(t.x*3.),v=dg==0?pc/100:dg==1?pc/10%10:pc%10;bool sk=(dg==0&&pc<100)||(dg==1&&pc<10);vec2 u=vec2((float(v)+fract(t.x*3.))/10.,1.-t.y);float d=sk?0.:textureGrad(uDigit,u,dFdx(t)*vec2(.3,1.),dFdy(t)*vec2(.3,1.)).r;emi+=on*ic*d*1.05*has;}
    emi+=on*ic*(1.-has)*.5*smoothstep(.05+w,.05-w,abs(q.y-.18))*smoothstep(.22+w,.22-w,abs(abs(q.x+.18)-.32));
    emi+=on*ic*.42*smoothstep(.055+w,.055-w,length(vec2(q.x-.66,q.y-.42)))*(.4+.6*hd.w);emi+=on*mix(ic,vec3(1.,.45,.16),.7)*.7*hd.w*smoothstep(.055+w,.055-w,length(vec2(q.x-.66,q.y-.06)));
    emi+=on*ic*smoothstep(.055+w,.055-w,abs(q.y+.62))*smoothstep(.82+w,.82-w,abs(q.x))*mix(.13,.85,smoothstep(st.w+w*.3,st.w-w*.3,q.x/1.64+.5));}
  else if(vM==6){k=Mat(vec3(.70,.47,.22),.30,1.);emi+=vec3(1.,.32,.08)*hd.w*smoothstep(.03,.0,vL.y-hd.y)*3.;}
  else if(vM==7){k=Mat(vec3(.020),.60,0.);if(abs(vL.x)>.485&&vL.y>.5&&vL.y<.7){float f=fract(vL.y*62.);k.alb*=mix(1.,.35+1.1*f,smoothstep(.012,.004,px));n=normalize(n+vec3(0.,(f-.5)*.9*smoothstep(.012,.004,px),0.));}}
  else if(vM==8||vM==9||vM==10){vec3 lc=vM==8?vec3(1.,.030,.018):vM==9?vec3(1.,.42,.035):vec3(.95,.93,.86);float on=vM==8?lp.r:vM==9?lp.g:lp.b;float rim=.55+.45*abs(dot(n,V)),rib=.8+.2*cos(vL.y*1100.)*(1.-far);k=Mat(lc*.22+.01,.16,0.);emi+=lc*on*rim*rib;}
  else if(vM==11){k=Mat(vec3(.6),.5,0.);emi=st.rgb*uK.y*(n.y<-.5?1.:.35)*.34;}
  else if(vM==12)k=Mat(vec3(.60,.59,.57),.26+.12*wear,1.);
  else if(vM==13){k=Mat(vec3(.085,.084,.080),.34,0.);float a=vU.x*3./TAU,rr=length(vL.xz-vec2(1.08,-.16));if(rr>.075&&rr<.165&&abs(n.y)>.5)k.alb=mix(k.alb,fl.rgb*.55,smoothstep(.17,.20,abs(fract(a+.5)-.5)));}
  else if(vM==14){k=Mat(fl.rgb*.92,.36,0.);float f=vU.y*340.,fd=smoothstep(1.4,.25,fwidth(f));n=normalize(n+vec3(0,1,0)*sin(f)*.5*fd);k.alb*=1.-.22*(.5-.5*cos(f))*fd;}
  else if(vM==15){k=Mat(vec3(.445,.44,.425)*(.94+.10*wear),.46+.14*wear,0.);k.alb*=1.-.10*smoothstep(.45,.15,vL.y)*vn(vL.zy*14.);if(vL.z<-.45&&vL.y>.70&&!in_){vec2 s=vL.xy;float sl_=smoothstep(.0045+px,.0045-px,abs(fract(s.y*28.)-.5)/28.)*step(abs(s.x+.18),.16)*step(abs(s.y-.86),.10);k.alb*=1.-.8*sl_;}}
  else if(vM==16)k=Mat(vec3(.012),.7,0.);
  if(uFx.w>.5){k=Mat(vec3(.42),.6,0.);}
  float ao=vAO*vAO*.2+vAO*.95;ao=min(ao*1.35,1.)*mix(1.,aoAt(),.5);vec3 c;
  if(in_){vec2 q=chamAt(vL,n);vec3 f0=mix(vec3(.04),k.alb,k.m);k.r=max(k.r,min(px*14.,.6));c=(k.alb*(1.-k.m)*.94+f0*.45)*(q.x*st.rgb*uK.y*mix(1.,aoAt(),.7)+q.y*gi(vW+vec3(0.,.8,.5),normalize(vec3(0.,.8,.6)))*1.2)+ledSpec(vL,n,V,f0,k.r)*st.rgb*uK.y;
    if(uSun.w>0.){float nl=max(dot(n,uSun.xyz),0.);if(nl>0.)c+=k.alb*SUNC*uSun.w*nl*sunVis(vW,n)*.8;}
    vec3 w=hd.xyz+vec3(0.,.004,0.)-vL;float d=dot(w,w);c+=k.alb*vec3(1.,.34,.10)*hd.w*.0016*max(dot(n,w/sqrt(d)),0.)/(d+.0006);}
  else c=shade(vW,n,V,k,ao,-1.);
  c+=emi*(vM==11?1.:1.);
  float fr=pow(1.-max(dot(n,V),0.),3.);c+=vec3(1.,.93,.82)*fr*sl.y*.10*(.25+uK.x);c*=1.-nt.z*.5;
  EMIT(c);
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
