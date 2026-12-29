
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

in vec3 vW,vN,vL,vLN; flat in int vI,vM; in vec2 vU; in float vD;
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

uniform vec3 cFrame,cChassis,cBed,cHead,cAccent;
vec3 local(vec3 p,vec3 n,vec3 v,vec3 alb,float r,float m,vec4 ch,vec4 hd,float heat){
  vec3 c=vec3(0);for(int k=0;k<2;k++){vec3 q=vec3(clamp(p.x,-.4,.4),1.17,k==0?.44:-.44)-p;float d=dot(q,q);c+=brdf(n,v,q/sqrt(d),alb,r,m)*ch.rgb*1.25/(d*2.4+.12)*smoothstep(1.24,1.10,p.y);}
  vec3 q=hd.xyz+vec3(0.,.006,0.)-p;float d=dot(q,q);c+=brdf(n,v,normalize(q),alb,r,m)*cAccent*heat*.05/(d+.004);return c;}
void shadeStage(){
#ifdef P_REFL
  if(vW.y<0.)discard;
#endif

  {float hd_=PR(vI,10).z;if(hd_>.01&&ign(gl_FragCoord.xy)<hd_*1.02)discard;}
  vec4 o=PR(vI,0),st=PR(vI,1),ch=PR(vI,2),hd=PR(vI,3),fl=PR(vI,4),fx=PR(vI,6),aux=PR(vI,7),bt=PR(vI,8);
  vec3 n=normalize(vN),V=normalize(uCam.xyz-vW),alb=cChassis,emi=vec3(0);float r=.55,m=0.;float px=length(fwidth(vL));
  if(vM==0){alb=cFrame*1.7;r=.28;m=.85;float g=min(abs(vU.x),abs(vU.y));alb*=mix(1.,.45,smoothstep(.006,.003,g)*smoothstep(.03,.008,px));}
  else if(vM==1){alb=cChassis*.8;r=.38+.12*h21(floor(vL.xz*220.+vL.y*90.));}
  else if(vM==2){vec2 q=vL.xz;float s=h21(floor(q*260.));alb=cBed*(.8+.5*s);r=.42+.25*s;vec2 g=abs(fract(q*10.+.5)-.5)/10.;float ln=smoothstep(.0022+px,.0022-px*.2,min(g.x,g.y))*min(1.,.003/px);alb=mix(alb,cBed*3.2,ln*.5*step(abs(q.x),.38)*step(abs(q.y),.38));}
  else if(vM==3){alb=cHead*.92;r=.33;}
  else if(vM==4){float x=vU.x/.78+.5;emi=st.rgb*st.w*1.3*mix(.12,1.,step(x,aux.y));alb=vec3(.02);}
  else if(vM==5){vec2 q=vU/vec2(.076);alb=vec3(.006);r=.12;float on=step(.02,ch.w+st.w)*bt.x;float d=length(q-vec2(-.95,0.)),a=atan(q.x+.95,q.y)/TAU;a=a<0.?a+1.:a;float w=.03+px*8.;
    float rg=smoothstep(.06+w,.06-w,abs(d-.33));emi+=on*rg*mix(st.rgb*.10,st.rgb*1.4,step(a,aux.y));
    for(int k=0;k<3;k++){float y=.24-float(k)*.24,l=(k==0?1.1:k==1?.8:.95)*(.75+.25*h21(vec2(aux.w,float(k))));emi+=on*vec3(.9,.82,.7)*(k==0?.55:.2)*smoothstep(.05+w,.05-w,abs(q.y-y))*smoothstep(w,-w,abs(q.x-(-.35+l*.5))-l*.5);}}
  else if(vM==6){alb=vec3(.75,.50,.22);r=.25;m=1.;emi+=cAccent*hd.w*smoothstep(.03,.0,vL.y-hd.y)*5.;}
  else if(vM==7){alb=vec3(.012);r=.6;}
  else if(vM==8){alb=vec3(.03);r=.2;emi=st.rgb*(ch.w*5.+step(.5,aux.x)*2.6);} // 灯塔：只有故障和暂停会亮
  else if(vM==9){alb=vec3(.035,.032,.03);r=.28;float a=vU.x*3./TAU;float h=smoothstep(.2,.24,abs(fract(a+.5)-.5));float rr=length(vec2(vL.y-1.47,vL.z+.485));alb=mix(alb,fl.rgb*.55,(1.-h)*step(.07,rr)*step(rr,.15));}
  else if(vM==10){alb=fl.rgb;r=.4;float f=vU.y*230.;n=normalize(n+toDir(o,vec3(1,0,0))*sin(f)*.35*smoothstep(1.2,.3,fwidth(f)));}
  else if(vM==11){alb=vec3(.3);emi=ch.rgb*mix(3.4,.35,smoothstep(.12,.70,V.y));}
  else if(vM==13){alb=vec3(.42,.40,.37);r=.30;m=1.;}
  float ao=aoAt();
  vec3 c=ambient(n,V,alb,r,m,ao)+keyAt(vW,n,V,alb,r,m)+lampAt(vW,n,V,alb,r,m)+local(vL,normalize(vLN),normalize(toLoc(o,V)),alb,r,m,ch,hd,hd.w);
  c+=alb*poolAt(vW)*.8*smoothstep(.9,0.,vL.y)*(.4+.6*max(0.,.5-.5*n.y));
  float rim=pow(1.-max(dot(n,V),0.),3.);c+=vec3(1.,.86,.7)*rim*(fx.x*.16+fx.y*.10)+st.rgb*rim*ch.w*.35;
  c*=mix(1.,.42,fx.z);
  if(fx.w>.01)c=mix(c,vec3(dot(c,vec3(.3,.5,.2)))*vec3(1.05,.98,.90)*.6,fx.w*.8);
  c+=emi*(1.-fx.w*.7)*mix(1.,.5,fx.z);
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
