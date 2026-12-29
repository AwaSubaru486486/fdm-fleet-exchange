
uniform sampler2D uPrn;
#define PR(i,k) texelFetch(uPrn,ivec2(k,i),0)
vec3 toWorld(vec4 o,vec3 p){float c=cos(o.w),s=sin(o.w);return o.xyz+vec3(s,0.,-c)*p.x+vec3(0.,p.y,0.)+vec3(c,0.,s)*p.z;}
vec3 toDir(vec4 o,vec3 p){float c=cos(o.w),s=sin(o.w);return vec3(s,0.,-c)*p.x+vec3(0.,p.y,0.)+vec3(c,0.,s)*p.z;}
vec3 toLoc(vec4 o,vec3 d){float c=cos(o.w),s=sin(o.w);return vec3(dot(d,vec3(s,0.,-c)),d.y,dot(d,vec3(c,0.,s)));}

#ifdef P_REFL
#define MIRROR(w) w.y=-w.y;
#else
#define MIRROR(w)
#endif
#ifdef P_SHADOW
#define PROJ uLVP
#else
#define PROJ uVP
#endif

layout(location=0) in vec2 aP; uniform sampler2DArray uModel; uniform float uCap;
out vec3 vW,vN,vL; flat out int vI; out vec4 vU; out float vD; flat out vec4 vG;
const float R=63.;
vec4 T(int m,int c,int r){return texelFetch(uModel,ivec3((c+160)%160,clamp(r,0,63),m),0);}
vec3 S(int m,int c,float r,float H){int a=int(floor(r));vec4 q=mix(T(m,c,a),T(m,c,a+1),fract(r));return vec3(q.x,r/R*H,q.y);}
void main(){int i=gl_InstanceID;vI=i;vec4 g=PR(i,5);int m=int(g.x+.5);float H=g.z,f=clamp(g.y/max(H,1e-4),0.,1.)*R;int c=int(aP.x+.5);vec3 p,n;
  if(uCap>.5){vec4 q=mix(T(m,c,int(f)),T(m,c,int(f)+1),fract(f));p=vec3(mix(q.z,q.x,aP.y),g.y,mix(q.w,q.y,aP.y));n=vec3(0,1,0);vU=vec4(aP.x/160.,aP.y,length(q.xy-q.zw),0.);}
  else{float r=min(aP.y,f);p=S(m,c,r,H);vec3 dt=S(m,c+1,r,H)-S(m,c-1,r,H),dv=S(m,c,min(r+.6,R),H)-S(m,c,max(r-.6,0.),H);n=normalize(cross(dv,dt)+vec3(0,1e-6,0));vU=vec4(aP.x/160.,r/R,0.,0.);}
  if(H<=0.)p=vec3(0,-9,0);
  vG=g;p.y+=.27;vL=p;vec4 o=PR(i,0);vec3 w=toWorld(o,p);vW=w;vN=toDir(o,n);MIRROR(w)gl_Position=PROJ*vec4(w,1.);vD=-(uV*vec4(w,1.)).z;}
