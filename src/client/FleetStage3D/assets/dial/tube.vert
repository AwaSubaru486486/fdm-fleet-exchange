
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

layout(location=0) in vec2 aP; out vec3 vW,vN; flat out int vI; out float vD;
void main(){int i=gl_InstanceID;vI=i;vec4 h=PR(i,3);vec3 a=vec3(0.,1.625,-.47),d=h.xyz+vec3(0.,.19,0.),b=a+vec3(0.,.12,.26),c=d+vec3(0.,max(.24,1.42-d.y),-.02);float t=aP.x,u=1.-t;
  vec3 p=a*u*u*u+b*3.*u*u*t+c*3.*u*t*t+d*t*t*t,T=normalize((b-a)*u*u+(c-b)*2.*u*t+(d-c)*t*t+1e-5),x=normalize(cross(vec3(1,.01,0),T)),y=cross(T,x);vec3 n=x*cos(aP.y)+y*sin(aP.y);p+=n*.0085;
  vec4 o=PR(i,0);vec3 w=toWorld(o,p);vW=w;vN=toDir(o,n);MIRROR(w)gl_Position=PROJ*vec4(w,1.);vD=-(uV*vec4(w,1.)).z;}
