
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

layout(location=0) in vec2 aP; out vec3 vW; out float vD;
void main(){vec3 w=vec3(aP.x,0.,aP.y)*70.;vW=w;gl_Position=PROJ*vec4(w,1.);vD=-(uV*vec4(w,1.)).z;}
