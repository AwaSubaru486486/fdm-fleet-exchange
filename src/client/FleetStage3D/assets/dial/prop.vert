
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

layout(location=0) in vec3 aP; layout(location=1) in vec3 aN; layout(location=2) in vec4 aM; layout(location=3) in vec2 aE; uniform mat4 uM;
out vec3 vW,vN; out vec4 vC; out vec2 vE; out float vD;
void main(){vec3 w=(uM*vec4(aP,1.)).xyz;vW=w;vN=mat3(uM)*aN;vC=aM;vE=aE;MIRROR(w)gl_Position=PROJ*vec4(w,1.);vD=-(uV*vec4(w,1.)).z;}
