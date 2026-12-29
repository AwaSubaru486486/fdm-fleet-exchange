
float h21(vec2 p){p=fract(p*vec2(123.34,456.21));p+=dot(p,p+45.32);return fract(p.x*p.y);}
float vn(vec2 p){vec2 i=floor(p),f=fract(p);f=f*f*(3.-2.*f);return mix(mix(h21(i),h21(i+vec2(1,0)),f.x),mix(h21(i+vec2(0,1)),h21(i+vec2(1,1)),f.x),f.y);}
float fbm(vec2 p){float s=0.,a=.5;for(int i=0;i<5;i++){s+=a*vn(p);p=mat2(1.6,1.2,-1.2,1.6)*p;a*=.5;}return s;}
float ign(vec2 p){return fract(52.9829189*fract(dot(p,vec2(.06711056,.00583715))));}
layout(location=0) out vec4 oC;

uniform sampler2D uPrn;
#define PR(i,k) texelFetch(uPrn,ivec2(k,i),0)
vec3 toWorld(vec4 o,vec3 p){float c=cos(o.w),s=sin(o.w);return o.xyz+vec3(s,0.,-c)*p.x+vec3(0.,p.y,0.)+vec3(c,0.,s)*p.z;}
vec3 toDir(vec4 o,vec3 p){float c=cos(o.w),s=sin(o.w);return vec3(s,0.,-c)*p.x+vec3(0.,p.y,0.)+vec3(c,0.,s)*p.z;}
vec3 toLoc(vec4 o,vec3 d){float c=cos(o.w),s=sin(o.w);return vec3(dot(d,vec3(s,0.,-c)),d.y,dot(d,vec3(c,0.,s)));}

const int CUM[5]=int[](0,3,7,12,18); const int ZO[4]=int[](0,1,3,2);
vec4 seat(float a,int j){float n=float(3+j),r=5.3+1.5*float(j),w=1.2/r,pw=(HPI-w)/n;float b=a+PI;b-=TAU*floor(b/TAU);float q=floor(b/HPI);float s=(b-q*HPI-w*.5)/pw;float p=clamp(floor(s),0.,n-1.);return vec4(float(ZO[int(q)&3]*25+CUM[j])+p,(s-p-.5)*pw*r,pw*r,step(s,0.)+step(n,s));}
int ringAt(float rr){return clamp(int(floor((rr-4.6)/1.5)),0,4);}

in vec3 vW,vN,vQ; in float vD;
#ifdef P_PRE
void shadeStage(){oC=vec4(normalize(mat3(uV)*vN),vD);}
#elif defined(P_SHADOW)
void shadeStage(){oC=vec4(1);}
#else


uniform sampler2DShadow uShC; uniform sampler2D uShD; uniform sampler2D uAO; uniform sampler2D uFL;
const vec2 PD[12]=vec2[](vec2(-.326,-.406),vec2(-.840,-.074),vec2(-.696,.457),vec2(-.203,.621),vec2(.962,-.195),vec2(.473,-.480),vec2(.519,.767),vec2(.185,-.893),vec2(.507,.064),vec2(.896,.412),vec2(-.322,-.933),vec2(-.792,-.598));
float shadow(vec3 p,vec3 n){
  vec4 q=uLVP*vec4(p+n*uSh.w,1.); vec3 c=q.xyz*.5+.5; if(any(lessThan(c,vec3(0)))||any(greaterThan(c,vec3(1))))return 1.;
  float a=ign(gl_FragCoord.xy)*TAU; mat2 R=mat2(cos(a),sin(a),-sin(a),cos(a)); float b=0.,k=0.,sr=.30*uSh.y;
  for(int i=0;i<6;i++){float d=textureLod(uShD,c.xy+R*PD[i]*sr,0.).r;if(d<c.z-.0005){b+=d;k++;}}
  if(k<.5&&DAY<.5)return 1.; /* 白天细边框的影子很窄，找不到遮挡也照样取一遍，免得断成虚线 */
  float pen=(k<.5?.016:clamp((c.z-b/k)*uSh.z*mix(.085,.012,DAY),.014,mix(.36,.055,DAY)))*uSh.y,s=0.;
  for(int i=0;i<TAPS;i++)s+=texture(uShC,vec3(c.xy+R*PD[i]*pen,c.z-.0005));
  return s/float(TAPS);
}
/* 环境：夜里是一圈吊灯加两条柔光，白天是高窗下的亮棚 */
vec3 env(vec3 d,float r){
  float up=d.y*.5+.5; vec3 c=mix(vec3(.010,.009,.009),vec3(.060,.056,.052),smoothstep(.1,1.,up));
  if(d.y>.03){vec2 p=d.xz/d.y; float s=.03+r*.75,q=length(p);
    c+=vec3(1.25,1.02,.80)*1.9*exp(-pow((q-.62)/(.06+s*.6),2.))/(1.+r*5.);
    c+=vec3(.60,.76,1.)*.50*smoothstep(.12+s,.12-s*.5,abs(p.y+1.7))*smoothstep(2.4+s,2.4-s,abs(p.x))/(1.+r*3.);
    c+=vec3(1.2,.92,.66)*.6*smoothstep(.2+s,.2-s*.5,abs(p.x-1.9))*smoothstep(1.6+s,1.6-s,abs(p.y-.3))/(1.+r*3.);}
  if(DAY>.001){vec3 e=mix(vec3(.30,.28,.26),vec3(.56,.60,.66),smoothstep(.25,.95,up));
    if(d.y>.02){vec2 p=d.xz/d.y;float s=.05+r*.8;e+=vec3(1.5,1.46,1.40)*smoothstep(.35+s,.35-s*.5,abs(p.y+.9))*smoothstep(3.+s,3.-s,abs(p.x))/(1.+r*2.);e+=vec3(1.3,1.32,1.36)*smoothstep(.22+s,.22-s*.5,abs(p.y-.7))*smoothstep(2.6+s,2.6-s,abs(p.x))/(1.+r*2.);}
    c=mix(c,e*.62,DAY);}
  return c;
}
float ggx(float nh,float r){float a=r*r,a2=a*a,d=nh*nh*(a2-1.)+1.;return a2/(3.14159*d*d);}
vec3 brdf(vec3 n,vec3 v,vec3 l,vec3 alb,float r,float m){
  float nl=max(dot(n,l),0.);if(nl<=0.)return vec3(0);vec3 h=normalize(v+l);float nv=max(dot(n,v),.04),nh=max(dot(n,h),0.),vh=max(dot(v,h),0.);
  vec3 f0=mix(vec3(.04),alb,m),F=f0+(1.-f0)*pow(1.-vh,5.);float k=(r+1.)*(r+1.)/8.,G=1./((nl*(1.-k)+k)*(nv*(1.-k)+k));
  return (alb*(1.-m)+F*ggx(nh,max(r,.09))*G*.25*uK.y*3.14159)*nl;
}
vec3 ambient(vec3 n,vec3 v,vec3 alb,float r,float m,float ao){
  float nv=max(dot(n,v),0.);vec3 f0=mix(vec3(.04),alb,m),F=f0+(max(vec3(1.-r),f0)-f0)*pow(1.-nv,5.);
  vec3 dif=mix(mix(vec3(.075,.068,.064),vec3(.26,.25,.255),n.y*.5+.5),mix(vec3(.38,.36,.34),vec3(.80,.86,.95),n.y*.5+.5),DAY)*alb*(1.-m);
  /* 缝里的光被夹在暖色的面之间来回弹，暗处偏暖，不发灰 */ vec3 aoc=pow(vec3(ao),mix(vec3(1.),vec3(.82,1.,1.12),.6));
  return dif*uK.x*1.35*aoc+env(reflect(-v,n),r)*F*mix(ao,1.,.2)*uK.y*4.2;
}
/* 塔灯：竖直线光源，取最近点近似 */
vec3 lampAt(vec3 p,vec3 n,vec3 v,vec3 alb,float r,float m){
  vec3 q=vec3(0.,clamp(p.y+1.2,2.8299999999999996,max(2.9299999999999997,uLamp.w-.6)),0.)-p;float d2=dot(q,q);vec3 l=q/sqrt(d2);return brdf(n,v,l,alb,r,m)*uLamp.rgb/(d2+2.2);
}
vec3 keyAt(vec3 p,vec3 n,vec3 v,vec3 alb,float r,float m){return brdf(n,v,uL.xyz,alb,r,m)*uKey.rgb*uL.w*shadow(p,n);}
vec3 poolAt(vec3 p){return texture(uFL,p.xz/34.+.5).rgb;}
float aoAt(){return uK.z>.5?1.:texture(uAO,gl_FragCoord.xy*uRes.zw).r;}
float handAt(vec2 p){float r=length(p),a=atan(p.y,p.x),d=uHand.x-a;d-=TAU*floor(d/TAU);float px=max(fwidth(r),.004);float line=smoothstep(.012+px,.012-px*.3,min(d,TAU-d)*r)*min(1.,.02/px);return (line+exp(-d*9.)*.10*smoothstep(0.,.01,d))*uHand.y;}

uniform vec3 cPlinth,cEdge,cAccent,cInk; uniform sampler2D uAtlas;
float aniso(vec3 T,vec3 h,float e){float t=dot(T,h);return pow(max(0.,1.-t*t),e);}
void shadeStage(){
#ifdef P_REFL
  if(vW.y<0.)discard;
#endif

  vec3 n=normalize(vN),V=normalize(uCam.xyz-vW);float rr=length(vW.xz),a=atan(vW.z,vW.x);vec3 rad=vec3(cos(a),0.,sin(a));
  float px=max(length(fwidth(vW)),.0005),ao=aoAt();vec3 alb=cPlinth*1.15,emi=vec3(0);float r=.40;float fl=smoothstep(.9,.98,n.y);
  float br=vn(vec2(a*rr*120./max(rr,1.),rr*1.5))*.5+vn(vec2(a*900.,rr*4.))*.5;alb*=.88+.24*br*fl;
  bool seatz=rr>4.6;float on=smoothstep(.55,1.,uTowr.w);
  #define LN(d,w) (smoothstep((w)+px,(w)-px*.4,d)*min(1.,(w)*1.6/px))
  float occ=1.;
  if(seatz){
    int j=ringAt(rr);float rj=5.3+1.5*float(j);vec4 s=seat(a,j);int i=int(s.x);float u=s.y*rr/rj,hw=s.z*.5;vec4 st=PR(i,1),ch=PR(i,2),fx=PR(i,6),aux=PR(i,7),bt=PR(i,8),al=PR(i,9),of=PR(i,10);float y0=rr-rj,ins=1.-s.w;
    /* 座与座之间的分缝，过道两侧收边 */
    float gd=hw-abs(u);alb*=1.-.80*smoothstep(.008+px,.008-px*.3,gd)*clamp(.018/px,0.,1.)*ins;
    /* 里面一层机器挡住塔灯，在这层台面上拖出放射的影 */
    if(j>0){vec4 q=seat(a,j-1);float d=abs(q.y);occ=mix(.30,1.,smoothstep(.42,.66,d+(br-.5)*.03));occ=mix(1.,occ,step(q.w,.5));}else occ=1.;
    /* 进度弧 */
    float arc=.60,in_=step(abs(u),arc)*ins,lit=step((u+arc)/(2.*arc),aux.y),tr=LN(abs(y0-.655),.020)*0.+LN(abs(y0-.47-.085),.017);
    vec3 pc=st.rgb*(lit*(.16+1.0*min(st.w,1.2))+.045)*mix(1.,step(.5,fract(u*7.)),of.x);alb*=1.-tr*in_*.8;emi+=tr*in_*pc*bt.x*fl*on;
    /* 外框：未确认告警；选中和悬停用暖白 */
    float bd=max(abs(u)-(hw-.10),max(y0-.51,-.62-y0));float ed=LN(abs(bd+.03),.013);emi+=al.rgb*al.w*ed*fl*ins*on;emi+=mix(cInk,cAccent,.35)*max(fx.x,fx.y*.4)*(LN(abs(bd+.075),.008)*.8+exp(-abs(bd+.075)*16.)*.03)*fl*ins*on;
    /* 斜面上的机号 */
    float sl=smoothstep(.18,.4,length(vN.xz))*step(.15,vN.y);
    if(sl>.01){float y=clamp((rr-(rj+.56))/.24,0.,1.);float x=-u/.92;vec2 q=vec2(x*.5+.5,.5+(y-.5)*1.10);float id=float(i);vec2 g=vec2((mod(id,10.)+clamp(q.x,.01,.99))/10.,(floor(id/10.)+q.y)/13.);float t=texture(uAtlas,g).r*step(abs(x),1.)*step(0.,q.y)*step(q.y,1.)*ins;
      vec3 lume=cInk*mix(.34,.13,step(bt.x,.5));lume=mix(lume,st.rgb*1.35,clamp(ch.w,0.,1.));lume=mix(lume,cInk*.95,max(fx.x,fx.y*.6));alb=mix(alb,mix(vec3(.03),vec3(.045),DAY),t*mix(1.,.92,DAY));emi+=lume*t*mix(1.,.0,DAY)*on;emi+=st.rgb*t*clamp(ch.w,0.,1.)*.7*DAY*on;r=.34;}
    alb*=mix(1.,.55,fx.z*ins);
  }else{
    float d1=abs(rr-4.10);alb*=1.-.7*LN(d1,.006);float b=(a+PI)/TAU;float tk=abs(fract(b*100.)-.5)/100.*TAU*rr;float band=step(3.60,rr)*step(rr,3.86)*fl;emi+=cInk*.16*band*LN(tk,.006)*on*mix(1.,0.,DAY);alb*=1.-.8*band*LN(tk,.006)*DAY;
  }
  float wear=smoothstep(.10,.5,length(n.xz))*smoothstep(.985,.6,abs(n.y));
  vec3 hk=normalize(uL.xyz+V);
  vec3 c=ambient(n,V,alb,r,.30,ao)+keyAt(vW,n,V,alb,r,.30)+lampAt(vW,n,V,alb,r,.30)*occ;
  c+=fl*mix(vec3(1.,.90,.76),vec3(1.,.98,.95),DAY)*(aniso(rad,hk,90.)*.050+aniso(rad,normalize(vec3(-.5,.7,-.6)+V),70.)*.022*vec3(.7,.85,1.))*uK.y*3.5*(.55+.9*br)*ao;
  c+=cEdge*wear*.05*ao;
  c+=(alb+.030*(1.-DAY))*poolAt(vW)*max(n.y,.25);
  c+=mix(cInk,cAccent,.4)*handAt(vW.xz)*max(n.y,0.)*.35*step(rr,4.3)*step(2.92,rr)*on;
  c+=emi;
#ifdef P_REFL
  oC=vec4(c,vW.y);
#else
  oC=vec4(c,vD);
#endif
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
