layout(location=0) out vec4 oC;
in vec2 vU; flat in vec4 vB; void main(){float g=max(0.,1.-dot(vU,vU));oC=vec4(vB.rgb*g*g,1.);}
