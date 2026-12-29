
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

layout(location=0) in vec3 aP; layout(location=1) in vec3 aN; out vec3 vW,vN,vQ; out float vD;
void main(){vec3 w=aP;float r=length(aP.xz),f=smoothstep(0.,1.,clamp(uTowr.w*1.9-(12.1-r)/12.1*.55-.05,0.,1.));vQ=aP;w.y*=f;vW=w;vN=normalize(vec3(aN.x*max(f,.02),aN.y,aN.z*max(f,.02)));MIRROR(w)gl_Position=PROJ*vec4(w,1.);vD=-(uV*vec4(w,1.)).z;}
