
float h21(vec2 p){p=fract(p*vec2(123.34,456.21));p+=dot(p,p+45.32);return fract(p.x*p.y);}
float vn(vec2 p){vec2 i=floor(p),f=fract(p);f=f*f*(3.-2.*f);return mix(mix(h21(i),h21(i+vec2(1,0)),f.x),mix(h21(i+vec2(0,1)),h21(i+vec2(1,1)),f.x),f.y);}
float fbm(vec2 p){float s=0.,a=.5;for(int i=0;i<5;i++){s+=a*vn(p);p=mat2(1.6,1.2,-1.2,1.6)*p;a*=.5;}return s;}
float ign(vec2 p){return fract(52.9829189*fract(dot(p,vec2(.06711056,.00583715))));}
in vec2 vT; layout(location=0) out vec4 oC;
 uniform sampler2D uTex;
vec3 P(vec2 uv,float d){vec2 n=uv*2.-1.;return vec3((n.x+uP[2][0])*d/uP[0][0],(n.y+uP[2][1])*d/uP[1][1],-d);}
void main(){vec4 g=texture(uTex,vT);float d=g.a;if(d<=0.||d>150.){oC=vec4(1);return;}vec3 p=P(vT,d),n=g.xyz;float R=.62,rs=R*uP[1][1]/d*.5,s=0.,ph=ign(gl_FragCoord.xy)*TAU;float asp=uRes.y/uRes.x;
  for(int i=0;i<14;i++){float t=(float(i)+.6)/14.,an=t*TAU*3.+ph;vec2 o=vec2(cos(an)*asp,sin(an))*t*rs;vec2 uv=vT+o;float dd=textureLod(uTex,uv,0.).a;if(dd<=0.)dd=200.;vec3 q=P(uv,dd)-p;float vv=dot(q,q),vn=dot(q,n)-.012-d*.0006;float f=max(R*R-vv,0.);s+=f*f*f*max(vn/(.004+vv),0.);}
  oC=vec4(pow(clamp(1.-s*4.6/(pow(R,6.)*14.)*.60,0.,1.),1.6));}
