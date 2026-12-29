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
uniform sampler2D uPrn;
#define PR(k) texelFetch(uPrn,ivec2(k,vI),0)
#define HIDE {float hd_=PR(6).w;if(hd_>.004&&fract(52.9829189*fract(dot(gl_FragCoord.xy,vec2(.06711056,.00583715))))<hd_)discard;} // 近景让位：网点溶解

in vec3 vW,vN,vL;flat in int vI;in vec2 vU;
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

void shadeDoor(){HIDE vec3 n=normalize(vN),V=normalize(uCam.xyz-vW);if(dot(n,V)<0.)n=-n;float nv=dot(n,V),f=.04+.96*pow(1.-nv,5.);float sm=.5*vn(vU*vec2(5.,7.)+float(vI))+.5*vn(vU*31.);float r=.05+.10*smoothstep(.45,.8,sm);
  vec3 c=envAt(vW,reflect(-V,n),r)*f*1.25;if(uSun.w>0.){vec3 h=normalize(V+uSun.xyz);float s=ggx(max(dot(n,h),0.),.10)*max(dot(n,uSun.xyz),0.);if(s>.002)c+=min(s*f*.6,8.)*SUNC*uSun.w*sunVis(vW,n);c+=vec3(.9,.85,.75)*SUNC.x*uSun.w*.006*smoothstep(.4,.9,sm)*max(dot(n,uSun.xyz),0.);}
  float e=min(min(vU.x,1.-vU.x)*.85,min(vU.y,1.-vU.y)*.85);float a=.07+.10*smoothstep(.012,.0,e);c=min(c,vec3(20.));oC=vec4(c/(1.+max(c.r,max(c.g,c.b))*.6),a);}

// A flat clear cover shares a draw with the hinged front glass. Keep the
// existing parallax-correct probe for the room, but resolve the narrow bars
// of the reflected openings in metres: these can be <1 texel in the probe.
float lidPanes(vec2 p,vec2 halfSize,vec2 cells,vec2 aa) {
    vec2 cell=2.*halfSize/cells;
    vec2 gap=abs(fract((p+halfSize)/cell+.5)-.5)*cell;
    vec2 aperture=halfSize-abs(p);
    // Integrate the thin mullion across the pixel instead of widening it
    // when the lid is seen from far away or at a shallow angle.
    vec2 bar=clamp((gap+.035+aa)/(2.*aa),0.,1.)-clamp((gap-.035+aa)/(2.*aa),0.,1.);
    vec2 mask=smoothstep(-aa,aa,aperture)*(1.-bar);
    return mask.x*mask.y;
}

vec3 lidReflection(vec3 ray) {
    vec3 room=envAt(vW,ray,.015);
    if(ray.y<=0.)return room;
    vec2 toWall=(uHall.xy+.12-sign(ray.xz)*vW.xz)/max(abs(ray.xz),vec2(.0001));
    float tWall=min(toWall.x,toWall.y);
    float tRoof=(uHall.z-vW.y)/max(ray.y,.0001);
    vec2 pitch=uHall.xy*vec2(2./7.,2./5.);
    vec3 hit=vW+ray*min(tWall,tRoof);
    vec3 aa=max(vec3(.012),.55*fwidth(hit));
    if(tRoof<tWall) {
        // The two-by-four skylight grid is recessed above the roof opening.
        vec2 uv=hit.xz-pitch*floor(hit.xz/pitch+.5);
        vec2 halfSize=vec2(1.,pitch.y*.5-.45);
        vec2 slope=ray.xz/max(ray.y,.0001);
        vec2 aperture=halfSize-abs(uv+slope*.35);
        vec2 sides=smoothstep(-aa.xz,aa.xz,min(halfSize-abs(uv),aperture));
        float light=lidPanes(uv+slope*.12,halfSize,vec2(2.,4.),aa.xz);
        vec3 panel=mix(vec3(.030,.052,.105)*uK.z*.9,vec3(1.45,1.50,1.56),uK.x);
        // The probe and color pass use the same compressed HDR scale.
        panel/=1.+panel.b*.6;
        vec3 ceiling=mix(vec3(.007,.009,.014),vec3(.105,.104,.100),uK.x);
        return mix(room,mix(ceiling,panel,light*sides.x*sides.y),.83);
    }
    bool west=toWall.x<toWall.y;
    if((west?ray.x:ray.z)>0.)return room;
    vec2 uv=vec2(west?hit.z:hit.x,hit.y-4.5);
    float bay=west?pitch.y:pitch.x;
    uv.x-=bay*floor(uv.x/bay+.5);
    vec2 halfSize=vec2(west?2.15:2.10,3.);
    vec2 pixel=west?aa.zy:aa.xy;
    float pane=lidPanes(uv,halfSize,vec2(4.,3.),pixel);
    float h=smoothstep(-3.,3.,uv.y);
    vec3 sky=mix(mix(vec3(.066,.060,.070),vec3(.018,.026,.046),h)*uK.z*.52,
                 mix(vec3(2.25,2.20,2.05),vec3(1.45,1.90,2.55),h),uK.x)*1.35;
    sky/=1.+.6*max(max(sky.r,sky.g),sky.b);
    vec2 border=smoothstep(-pixel,pixel,halfSize+.08-abs(uv));
    vec3 frame=mix(vec3(.006,.007,.010),vec3(.052,.053,.055),uK.x);
    return mix(room,mix(frame,sky,pane),.85*border.x*border.y);
}

vec4 clearLid() {
    vec3 view=normalize(uCam.xyz-vW);
    vec3 ray=vec3(-view.x,view.y,-view.z);
    float nv=clamp(abs(view.y),0.,1.);
    // A polished dielectric reflects about four percent at normal incidence.
    // Roll off very shallow angles to keep the print visible under bright sky.
    float f=.04+.96*pow(1.-nv,5.);
    f=f/(1.+2.1*f);
    vec3 reflected=lidReflection(ray)*f;
    if(uSun.w>0. && dot(ray,uSun.xyz)>.99) {
        float disc=pow(clamp(dot(ray,uSun.xyz),0.,1.),2250.);
        reflected+=SUNC*(.080*uSun.w*disc*sunVis(vW,vec3(0.,1.,0.)));
    }
    // Actual pane size, independent of aspect ratio and zoom. A narrow
    // cool catchlight and mild edge absorption suggest the polished bevel.
    vec2 size=vec2(.886,.535);
    vec2 border=min(vU,1.-vU)*size;
    vec2 aa=max(vec2(.00025),.5*fwidth(vU)*size);
    vec2 bevel=1.-smoothstep(vec2(.005)-aa,vec2(.005)+aa,border);
    bevel*=min(vec2(1.),vec2(.005)/aa);
    float rim=max(bevel.x,bevel.y);
    // Light guided through the cut edge takes on the chamber lamp's color.
    // Use the lamp's existing animated intensity, including idle and fault.
    vec3 edge=vec3(.78,.94,1.)*mix(.037,.075,uK.x)+PR(1).rgb*.029;
    reflected+=edge*rim;
    float alpha=f+.010+.13*rim;
    return vec4(reflected/(1.+max(max(reflected.r,reflected.g),reflected.b)*.6),alpha);
}

void shadeStage(){
    if(vN.y>.99) {
        oC=clearLid();
        HIDE
        return;
    }
    shadeDoor();
}

bool invalidSample(vec4 v) {
    return any(isnan(v)) || any(isinf(v));
}
void main(){
    shadeStage();
    if(invalidSample(oC)) discard;
    oC=clamp(oC,vec4(-65504.),vec4(65504.));
}
