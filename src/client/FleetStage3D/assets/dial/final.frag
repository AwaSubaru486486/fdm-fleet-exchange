
float h21(vec2 p){p=fract(p*vec2(123.34,456.21));p+=dot(p,p+45.32);return fract(p.x*p.y);}
float vn(vec2 p){vec2 i=floor(p),f=fract(p);f=f*f*(3.-2.*f);return mix(mix(h21(i),h21(i+vec2(1,0)),f.x),mix(h21(i+vec2(0,1)),h21(i+vec2(1,1)),f.x),f.y);}
float fbm(vec2 p){float s=0.,a=.5;for(int i=0;i<5;i++){s+=a*vn(p);p=mat2(1.6,1.2,-1.2,1.6)*p;a*=.5;}return s;}
float ign(vec2 p){return fract(52.9829189*fract(dot(p,vec2(.06711056,.00583715))));}
in vec2 vT; layout(location=0) out vec4 oC;
 uniform sampler2D uTex,uBloom,uDof; uniform vec4 uPar,uPar2; // 曝光 辉光 暗角 颗粒 | 景深 饱和 对比 -
/* 与厂房同一条胶片曲线：有肩有趾，暗部偏冷，亮部偏暖 */
vec3 film(vec3 x,float c){x=max(x,0.);const float d=.95,w=11.,mi=.18,mo=.175;float a=pow(w,c),b=pow(mi,c),aD=pow(w,c*d),bD=pow(mi,c*d);float B=(-b+a*mo)/((aD-bD)*mo),C=(aD*b-a*bD*mo)/((aD-bD)*mo);vec3 z=min(x,vec3(w));z=pow(z,vec3(c));return z/(pow(z,vec3(d))*B+C);}

bool invalidSample(vec4 v) {
    return any(isnan(v)) || any(isinf(v));
}
void main(){
  vec4 base=texture(uTex,vT);
  vec3 c=invalidSample(base)?vec3(0.):base.rgb;
  if(uPar2.x>.01){vec4 d=texture(uDof,vT);if(!invalidSample(d))c=mix(c,d.rgb,d.a*min(uPar2.x*4.,1.));}
  vec4 glow=texture(uBloom,vT);if(!invalidSample(glow))c+=glow.rgb*uPar.y;c*=uPar.x;vec2 q=(vT-.5)*vec2(1.05,1.);c*=1.-uPar.z*smoothstep(.18,.95,dot(q,q)*2.2);
  float pk=max(c.r,max(c.g,c.b));c=mix(film(c,uPar2.z),c/max(pk,1e-4)*film(vec3(pk),uPar2.z),.45);
  float l=dot(c,vec3(.2126,.7152,.0722));c=mix(vec3(l),c,uPar2.y);c*=mix(mix(vec3(.95,1.,1.08),vec3(.97,1.,1.045),DAY),vec3(1.045,1.,.92),smoothstep(0.,.55,l));
  c=pow(clamp(c,0.,1.),vec3(1./2.2));float g=h21(gl_FragCoord.xy+fract(uCam.w)*vec2(97.,31.))-.5;c+=g*(uPar.w*(1.-l)*.5+1.2/255.);oC=vec4(c,1.);}
