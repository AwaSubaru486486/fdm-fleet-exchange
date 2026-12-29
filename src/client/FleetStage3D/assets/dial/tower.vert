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

// Each station has a curved face and a recessed bevel at each end. Each
// history row has its own low crown. The wall no longer interpolates device
// states across vertices. Keep the radial profile in DialMath.js in sync.
layout(location=0) in vec2 aP;
uniform float uCap;
out vec3 vW, vN;
out vec2 vU;
out float vD;
void main(){
    float s=aP.x;
    float v=uCap>.5 ? uTowr.x : min(aP.y,uTowr.x);
    float angle=(s==100. ? 0. : s)*(.01*TAU)-PI;
    vec2 outDir=vec2(cos(angle),sin(angle));
    float band=v*4.7-.9;
    float station=fract(s);
    float edge=min(station,1.-station);
    float depth=mod(floor(s+.5),25.)==0. ? .008 : .005;
    float t=min(1.,edge/.13);
    float curve=station*TAU;
    float layer=v*(144.*TAU);
    float r=1.44+.405*cos(band)+.0012*(1.-cos(curve))
           -depth*(1.-t*t*(3.-2.*t))+.00045*(1.-cos(layer));
    if(uCap>.5){
        r*=mix(.955,1.,aP.y);
        vN=vec3(0,1,0);
    }else{
        // The normal of R(angle,height) comes from the profile derivatives.
        // A single vertex previously evaluated five neighboring displacements,
        // each mixing six history samples across unrelated stations and rows.
        float du=.0012*TAU*sin(curve)+depth*(6./.13)*t*(1.-t)*sign(.5-station);
        vec2 horiz=outDir+vec2(outDir.y,-outDir.x)*(du/(r*TAU*.01));
        vN=normalize(vec3(horiz.x,(.405*4.7/uTowr.y)*sin(band),horiz.y));
    }
    float base=uTowr.z*smoothstep(0.,1.,uTowr.w*1.9-.60);
    vec3 p=vec3(r*outDir.x,base+v*uTowr.y,r*outDir.y);
    vW=p;
    vU=vec2(s,v*144.);
    MIRROR(p)
    gl_Position=PROJ*vec4(p,1.);
    vD=-(uV*vec4(p,1.)).z;
}
