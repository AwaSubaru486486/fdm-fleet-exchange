in vec2 vT; layout(location=0) out vec4 oC;
 uniform sampler2D uTex; uniform vec3 uPar;
vec3 S(vec2 o){vec3 c=min(textureLod(uTex,vT+o*uPar.xy,0.).rgb,vec3(24.));return uPar.z>.5?c/(1.+max(c.r,max(c.g,c.b))*.25):c;}
void shadeStage(){vec3 a=S(vec2(0))*.125;a+=(S(vec2(-1,-1))+S(vec2(1,-1))+S(vec2(-1,1))+S(vec2(1,1)))*.125;a+=(S(vec2(-2,-2))+S(vec2(2,-2))+S(vec2(-2,2))+S(vec2(2,2)))*.03125;a+=(S(vec2(0,-2))+S(vec2(0,2))+S(vec2(-2,0))+S(vec2(2,0)))*.0625;
  if(uPar.z>.5){float l=max(a.r,max(a.g,a.b));a*=smoothstep(mix(.12,.8,DAY),mix(1.,2.2,DAY),l);}oC=vec4(a,1.);}

bool invalidSample(vec4 v) {
    return any(isnan(v)) || any(isinf(v));
}
void main(){
    shadeStage();
    if(invalidSample(oC)) oC=vec4(0.);
    oC=clamp(oC,vec4(-65504.),vec4(65504.));
}
