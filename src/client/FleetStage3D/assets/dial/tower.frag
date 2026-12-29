float ign(vec2 p){return fract(52.9829189*fract(dot(p,vec2(.06711056,.00583715))));}
layout(location=0) out vec4 oC;

in vec3 vW,vN;
in vec2 vU;
in float vD;
uniform float uCap;
#ifdef P_PRE
void shadeStage(){
    vec3 n=normalize(vN);
    if(!gl_FrontFacing&&uCap<.5)n=-n;
    oC=vec4(normalize(mat3(uV)*n),vD);
}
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
vec3 keyAt(vec3 p,vec3 n,vec3 v,vec3 alb){
    if(dot(n,uL.xyz)<=0.)return vec3(0.);
    return brdf(n,v,uL.xyz,alb,.54,0.)*uKey.rgb*uL.w*shadow(p,n);
}
float aoAt(){return uK.z>.5?1.:texture(uAO,gl_FragCoord.xy*uRes.zw).r;}

uniform sampler2D uTow;
uniform vec3 cAccent,cFault,cPaused;
uniform float uGlow;
uniform vec4 uPick;

// Coverage of a narrow joint, with a one-pixel ramp and loss of contrast
// once the joint is subpixel. Values stay in station / ten-minute units.
float seam(float offset,float halfWidth,float footprint){
    float aa=max(.0001,.55*footprint);
    return (1.-smoothstep(halfWidth-aa,halfWidth+aa,offset))*min(1.,halfWidth/aa);
}

void shadeStage(){
#ifdef P_REFL
    bool inside=gl_FrontFacing && uCap<.5;
#else
    bool inside=!gl_FrontFacing && uCap<.5;
#endif
    vec3 V=normalize(uCam.xyz-vW);
    vec3 n=normalize(vN);
    vec2 uv=clamp(vU,vec2(0.),vec2(99.99998,143.99998));
    vec2 unit=fract(uv)-.5;
    vec2 px=fwidth(vU);
    vec2 edge=.5-abs(unit);
    // One exact lookup for a device and interval. In particular, a fault
    // and a completed job never bleed into the neighboring machine.
    vec4 sampleData=texelFetch(uTow,ivec2(uv),0);
    float column=seam(edge.x,.028,px.x);
    float hourOffset=(.5-abs(fract(uv.y/6.)-.5))*6.;
    float hour=seam(hourOffset,.050,px.y);
    float layer=seam(edge.y,.029,px.y);
    float face=.5+.5*cos(unit.x*TAU);
    float ridge=uCap>.5 ? 0. : 1.-smoothstep(.12,.45,px.y);
    // Fine filament is visible only when each strand has at least four
    // pixels. It falls away before it can alias against the time grid.
    float grain=uCap>.5 ? 0. : 1.-smoothstep(.035,.082,px.y);
    if(uCap<.5){
        // One rounded deposition pass per actual layer. Filter the ridge
        // independently from the recess to avoid shimmer in distant views.
        n.y+=sin(unit.y*TAU)*.117*ridge;
        n=normalize(n);
    }else{
        layer=hour=0.;
    }
    if(inside)n=-n;

    float light=mix(.018,1.,sampleData.r*sampleData.r)*mix(.58,1.,face);
    float height=uv.y/(144.*max(uTowr.x,.001));
    light*=mix(.40,1.,smoothstep(0.,.40,height))*mix(1.,.50,smoothstep(.45,1.,height));
    vec3 warm=mix(vec3(1.,.28,.065),vec3(1.,.68,.38),smoothstep(0.,.85,light));
    vec3 emi=mix(warm,vec3(1.,.66,.36),DAY)*light*uGlow;
    vec2 vh=normalize(V.xz+1e-5);
    float dc=abs(vh.x*vW.z-vh.y*vW.x)/max(length(vW.xz),.1);
    float core=exp(-dc*dc*2.6);
    emi*=mix(vec3(.34,.18,.09),vec3(1.38,1.36,1.32),core);
    if(inside)emi*=1.25;

    // Keep the moving print head and the top of the growing vessel lit.
    float angle=uv.x*(.01*TAU)-PI;
    float d=mod(uHand.x-angle,TAU);
    float tpd=max(0.,(uTowr.x-uv.y/144.)*uTowr.y);
    emi+=cAccent*uHand.w*(exp(-tpd*60.)*(.4+2.6*exp(-d*5.))+.10*exp(-tpd*7.))*(uCap>.5?1.2:1.);

    vec3 alb=mix(vec3(.60,.50,.39),vec3(.74,.71,.65),DAY)*mix(mix(.20,.38,DAY),1.,sampleData.r);
    alb=mix(alb,cPaused*.78,sampleData.b*.90);
    alb=mix(alb,cFault*.92,sampleData.g);
    float occ=inside?.3:aoAt();
    // Keep unlit intervals legible even on the window-facing side.
    float direct=mix(.55,.29+.19*sampleData.r,DAY);
    vec3 c=ambient(n,V,alb,.57,0.,occ)*mix(.8,1.,DAY)+keyAt(vW,n,V,alb)*direct;
    c+=mix(mix(emi,cPaused*.58*uGlow,sampleData.b),cFault*.88*uGlow,sampleData.g);
    // Darken the recessed edges, never a whole flat band of the tower.
    c*=(1.-.54*column)*(1.-max(.29*layer,.43*hour));
    c*=1.-.055*ridge*(1.-cos(unit.y*TAU))-.046*grain*(1.-cos(unit.y*(3.*TAU)));

    if(sampleData.a>.5 && uCap<.5){
        // A domed brass inlay, sized in metres, inset from both layer
        // boundaries. Its bezel remains visible on the brightest filament.
        vec2 mm=vec2(.01*TAU*length(vW.xz),uTowr.y/144.)/.0117;
        vec2 p=unit*mm;
        float r=length(p),aa=clamp(.50*length(mm*px),.012,1.5);
        float bezel=1.-smoothstep(1.19-aa,1.19+aa,r);
        float gold=1.-smoothstep(.95-aa,.95+aa,r);
        vec2 spot=p-vec2(-.29,.35);
        vec3 brass=vec3(1.38,.73,.145)*clamp(1.+.33*p.y-.16*p.x,.55,1.4);
        brass+=vec3(1.8,1.46,.86)*exp(-dot(spot,spot)*11.);
        c=mix(c,vec3(.105,.047,.012),bezel*.85);
        c=mix(c,brass,gold);
    }
    if(uPick.z>.5){
        vec2 hit=vec2(equal(ivec2(uv),ivec2(uPick.xy)));
        c=mix(c,c*1.24+vec3(.085,.073,.06),hit.x*.55);
        c+=vec3(1.,.90,.78)*hit.x*hit.y*.72;
    }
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
