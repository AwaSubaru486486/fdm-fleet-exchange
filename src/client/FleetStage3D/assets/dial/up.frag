in vec2 vT; layout(location=0) out vec4 oC;
 uniform sampler2D uTex; uniform vec3 uPar;
void shadeStage(){vec2 d=uPar.xy;vec3 a=vec3(0);for(int y=-1;y<=1;y++)for(int x=-1;x<=1;x++)a+=texture(uTex,vT+vec2(x,y)*d).rgb*float((2-abs(x))*(2-abs(y)));oC=vec4(a/16.*uPar.z,1.);}

bool invalidSample(vec4 v) {
    return any(isnan(v)) || any(isinf(v));
}
void main(){
    shadeStage();
    if(invalidSample(oC)) oC=vec4(0.);
    oC=clamp(oC,vec4(-65504.),vec4(65504.));
}
