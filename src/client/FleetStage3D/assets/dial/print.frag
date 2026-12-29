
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

in vec3 vW,vN,vL; flat in int vI; in vec4 vU; in float vD; flat in vec4 vG; uniform float uCap; uniform float uHollow[16];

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

uniform vec3 cAccent;
void shadeStage(){
  vec3 faceArea=cross(dFdx(vW),dFdy(vW));
#ifdef P_REFL
  if(vW.y<0.)discard;
#endif

#ifdef P_REFL
  bool ff=!gl_FrontFacing;
#else
  bool ff=gl_FrontFacing;
#endif
  int m=int(vG.x+.5);bool hol=uHollow[m]>.5;vec4 o=PR(vI,0),st=PR(vI,1),ch=PR(vI,2),hd=PR(vI,3),fl=PR(vI,4);fl.rgb*=mix(1.,.80,smoothstep(.30,.72,dot(fl.rgb,vec3(.3,.5,.2))));vec4 fx=PR(vI,6),aux=PR(vI,7);
  if(uCap>.5&&hol&&vU.y<.86)discard;{float hd_=PR(vI,10).z;if(hd_>.01&&ign(gl_FragCoord.xy)<hd_*1.02)discard;}
  vec3 V=normalize(uCam.xyz-vW),n=unitOr(vN,vec3(0.,1.,0.)),alb=fl.rgb,emi=vec3(0);float r=.42,top=vG.y+.27,y=vL.y-.27,ao=aoAt();bool inside=false;
  if(uCap<.5){
    if(!ff){n=-n;inside=true;}
    // Keep the oriented mesh normal if no geometric normal is defined.
    if(usableDirection(faceArea)){
      vec3 gn=normalize(faceArea);
      if(dot(gn,V)<0.)gn=-gn;
      n=unitOr(mix(n,gn,PR(vI,8).w),n);
    }
    float lh=.0062,k=y/lh,fw=fwidth(k),fd=smoothstep(.75,.18,fw);float b=cos(fract(k)*TAU);n=unitOr(n+vec3(0,1,0)*sin(fract(k)*TAU)*-.42*fd,n);ao*=mix(1.,.78+.22*b,fd*.8);
    r=mix(.42,.34,fd);alb*=.94+.09*h21(vec2(floor(k),float(vI)));if(inside)ao*=mix(.32,1.,smoothstep(.22,0.,top-vL.y));
  }else{
    vec2 q=vL.xz;float w=length(fwidth(q)),d=(1.-vU.y)*vU.z;float ly=floor(vG.y/.0062);vec2 e=mod(ly,2.)<1.?vec2(.707,.707):vec2(.707,-.707);
    if(!hol){float s=abs(fract(dot(q,e)*46.)-.5),li=smoothstep(.17+w*30.,.17-w*30.,s),wall=smoothstep(.022+w,.022-w,d);float sol=max(wall,li);sol=mix(sol,.62,smoothstep(.006,.016,w));alb*=mix(.10,1.,sol);ao*=mix(.6,1.,sol);n=normalize(n+vec3(e.x,0.,e.y)*(fract(dot(q,e)*46.)-.5)*.8*(1.-wall)*sol*smoothstep(.012,.003,w));}
    float dd=length(q-hd.xz);emi+=cAccent*hd.w*(1.8*exp(-dd*42.)+.10*exp(-dd*9.));if(vU.y>.8){float a=fract(aux.z-vU.x);emi+=cAccent*hd.w*1.1*exp(-a*16.)*smoothstep(.8,.9,vU.y)*step(vG.w,.5);}
  }
  float tp=top-vL.y;if(uCap<.5){float a=fract(aux.z-vU.x);emi+=cAccent*hd.w*(exp(-tp*150.)*(.45+1.3*exp(-a*14.)*step(vG.w,.5))+.05*exp(-tp*26.));}
  vec3 vl=normalize(toLoc(o,V)),nl=normalize(toLoc(o,n));
  vec3 c=ambient(n,V,alb,r,0.,ao)+keyAt(vW,n,V,alb,r,0.)+lampAt(vW,n,V,alb,r,0.);
  for(int k=0;k<2;k++){vec3 q=vec3(clamp(vL.x,-.4,.4),1.17,k==0?.44:-.44)-vL;float d=dot(q,q);vec3 l=q/sqrt(d);float wr=max(0.,dot(nl,l)*.7+.3);c+=(alb*wr*.55+brdf(nl,vl,l,alb,r,0.)*.6)*ch.rgb*1.2/(d*2.4+.12)*mix(1.,ao,.8);}
  c+=alb*vec3(1.,.9,.78)*ch.rgb*.03;
  c*=mix(1.,.42,fx.z);if(fx.w>.01){c=mix(c,vec3(dot(c,vec3(.3,.5,.2)))*vec3(1.05,.98,.90)*.6,fx.w*.8);emi*=.2;}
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
