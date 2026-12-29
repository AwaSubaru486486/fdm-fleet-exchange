in vec2 vT; layout(location=0) out vec4 oC;
 uniform sampler2D uTex,uTex2; uniform vec2 uDir;
void main(){float d=texture(uTex2,vT).a,s=0.,w=0.;for(int i=-3;i<=3;i++){vec2 u=vT+uDir*float(i);float dd=texture(uTex2,u).a,k=exp(-float(i*i)*.16)*max(0.,1.-abs(dd-d)*5.)+1e-4;s+=texture(uTex,u).r*k;w+=k;}oC=vec4(s/w);}
