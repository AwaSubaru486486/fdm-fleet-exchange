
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

layout(location=0) in vec3 aP; layout(location=1) in vec3 aN; layout(location=2) in vec4 aM;
out vec3 vW,vN,vL,vLN; flat out int vI,vM; out vec2 vU; out float vD;
void main(){int i=gl_InstanceID;vI=i;vM=int(aM.x+.5);int pt=int(aM.y+.5);vU=aM.zw;vec3 p=aP,n=aN;vec4 h=PR(i,3);
  if(pt==1)p.y+=h.y;else if(pt==2){p.y+=h.y;p.z+=h.z;}else if(pt==3)p+=h.xyz;
  else if(pt==4){float a=PR(i,4).w,c=cos(a),s=sin(a);vec3 o=vec3(0.,1.47,-.485);vec3 q=p-o;p=o+vec3(q.x,q.y*c-q.z*s,q.y*s+q.z*c);n=vec3(n.x,n.y*c-n.z*s,n.y*s+n.z*c);}
  vL=p;vLN=n;vec4 o=PR(i,0);vec3 w=toWorld(o,p);vW=w;vN=toDir(o,n);MIRROR(w)gl_Position=PROJ*vec4(w,1.);vD=-(uV*vec4(w,1.)).z;}
