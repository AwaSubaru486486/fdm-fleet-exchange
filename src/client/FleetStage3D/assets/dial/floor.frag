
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

in vec3 vW; in float vD;
#ifdef P_PRE
void shadeStage(){oC=vec4(normalize(mat3(uV)*vec3(0,1,0)),vD);}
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

uniform vec3 cInner,cOuter,cMajor,cMinor,cBg,cInk,cAccent; uniform sampler2D uRefl,uAtlas; uniform float uHr[24];
#define LN(d,w) (smoothstep((w)+px,(w)-px*.4,d)*min(1.,(w)*1.6/px))
void shadeStage(){
  vec2 p=vW.xz;float rr=length(p),a=atan(p.y,p.x);vec3 V=normalize(uCam.xyz-vW),n=vec3(0,1,0);float px=max(length(fwidth(p))*.7,.0006),ao=aoAt(),on=smoothstep(.45,.95,uTowr.w);
  vec2 w1=vec2(fbm(p*.22+3.1),fbm(p*.22-7.7));float flow=fbm(p*.33+w1*2.6);float band=smoothstep(.42,.72,flow);float gr=vn(p*38.)*.5+vn(p*91.)*.5;
  vec3 alb=mix(cInner,cOuter,smoothstep(8.,22.,rr))*mix(.72+.45*band+.12*gr,.95+.05*band+.05*gr,DAY);float r=mix(.20+.10*band+.05*gr,.44,DAY);
  /* 24 小时圈：正上方是零点，顺时针 */
  vec3 mark=vec3(0);float s=fract((a+HPI)/TAU)*24.,un=TAU/24.*rr;int hr=int(s)%24;float fh=fract(s);
  float t1=abs(fract(s*6.+.5)-.5)/6.*un,t3=abs(fract(s+.5)-.5)*un;
  mark+=cMajor*1.1*LN(t1,.010)*step(12.95,rr)*step(rr,13.16);mark+=cMajor*2.6*LN(t3,.017)*step(12.95,rr)*step(rr,13.42);mark+=cMajor*1.3*LN(abs(rr-12.95),.008);
  float bh=uHr[hr]*1.55,bx=abs(fh-.5)*un,inB=smoothstep(.20+px,.20-px,bx)*smoothstep(13.62-px,13.62+px,rr);float cur=step(abs(mod(float(hr)-floor(uHand.z)+.5,24.)-.5),.6);
  float fill=inB*smoothstep(13.62+bh+px,13.62+bh-px,rr)*step(.001,uHr[hr]);mark+=mix(cMajor*1.7,cAccent*1.1,cur)*fill;mark+=cMinor*.8*inB*LN(abs(rr-15.17),.006);
  {float q=(fh-.5)*un;vec2 g=vec2(.5+q/1.5,1.-(rr-15.42)/.62);if(dot(p,uCam.xz+vec2(0.,.02))>0.)g=1.-g;float id=100.+float(hr);if(g.x>0.&&g.x<1.&&g.y>0.&&g.y<1.){mark+=cMajor*1.9*textureGrad(uAtlas,vec2((mod(id,10.)+g.x)/10.,(floor(id/10.)+g.y)/13.),dFdx(p)/vec2(15.,8.),dFdy(p)/vec2(15.,8.)).r;}}
  {float d=(s-uHand.z);d-=24.*floor(d/24.+.5);float t=abs(d)/24.*TAU*rr;mark+=cAccent*2.0*LN(max(t-.0,0.),.020)*step(12.62,rr)*step(rr,13.62);}
  mark*=on;
  vec3 c;
  c=ambient(n,V,alb*mix(1.,1.-clamp(dot(mark,vec3(.6)),0.,.85),DAY),mix(.5,.6,DAY),0.,ao)*mix(.45,.80,DAY);c+=(alb*mark*20.+mark*.045)*(1.-DAY);
  c+=keyAt(vW,n,V,mix(alb+mark*.1,alb*(1.-clamp(dot(mark,vec3(.6)),0.,.85))+cAccent*fill*cur*.6,DAY),.42,0.)*mix(1.,.7,band*(1.-DAY));
  /* 塔灯越过看台照到地面，只从最外圈机器之间漏出来 */
  float E=(1./max(rr,.8)-1./sqrt(rr*rr+uLamp.w*uLamp.w));float o1=1.;{vec4 q=seat(a,4),q3=seat(a,3);float g4=smoothstep(.45,.72,abs(q.y)+.04*(gr-.5)),g3=smoothstep(.40,.80,abs(q3.y));o1=mix(mix(.10,1.,g4)*mix(.55,1.,g3),1.,max(q.w,0.)*.9);o1=mix(o1,.62,smoothstep(14.,24.,rr));}
  c+=(alb*1.15+.005*(1.-DAY))*uLamp.rgb*E*4.6*mix(1.,o1,uTowr.w)*ao*smoothstep(11.8,12.6,rr+(1.-uTowr.w)*12.);
  c+=(alb+.026*(1.-DAY))*poolAt(vW);
  float sky_=0.;vec2 uv=gl_FragCoord.xy*uRes.zw;vec2 wob=(vec2(vn(p*5.),vn(p*5.+9.))-.5)*.0035;float nv=max(V.y,0.);float F=mix(.055,.035,DAY)+.945*pow(1.-nv,4.2);F*=mix(1.,.66,band)*mix(1.,.55,DAY);
  vec4 q=textureLod(uRefl,uv+wob,2.);float hgt=clamp(q.a,0.,4.);float lod=clamp(.7+hgt*2.2+band*.9+DAY*1.6,0.,5.);sky_=uHand.w;vec3 R1=textureLod(uRefl,uv+wob,lod).rgb;
  vec3 rd=reflect(-V,n);vec3 sky=vec3(0);if(sky_>.01){float t=9.15/max(rd.y,.05);vec2 h=p+rd.xz*t;float q1=length(h);float wd=.10+.10*band;sky+=vec3(1.,.84,.64)*(.55*exp(-pow((q1-4.2)/wd,2.))+.09*exp(-pow((q1-4.2)/1.1,2.)))*(1.-DAY)*sky_;}
  c+=(R1*1.15+sky*(1.-smoothstep(12.,22.,rr)))*(F*1.5+.03);
  float fog=smoothstep(15.5,34.,rr);c=mix(c,cBg,fog);
  oC=vec4(c,vD);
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
