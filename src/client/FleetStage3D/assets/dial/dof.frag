
float h21(vec2 p){p=fract(p*vec2(123.34,456.21));p+=dot(p,p+45.32);return fract(p.x*p.y);}
float vn(vec2 p){vec2 i=floor(p),f=fract(p);f=f*f*(3.-2.*f);return mix(mix(h21(i),h21(i+vec2(1,0)),f.x),mix(h21(i+vec2(0,1)),h21(i+vec2(1,1)),f.x),f.y);}
float fbm(vec2 p){float s=0.,a=.5;for(int i=0;i<5;i++){s+=a*vn(p);p=mat2(1.6,1.2,-1.2,1.6)*p;a*=.5;}return s;}
float ign(vec2 p){return fract(52.9829189*fract(dot(p,vec2(.06711056,.00583715))));}
in vec2 vT; layout(location=0) out vec4 oC;
 uniform sampler2D uTex; uniform vec4 uPar;
float coc(float d){return clamp(abs(d-uPar.x)-uPar.w,0.,99.)/max(d,.1)*uPar.y;}
void main(){vec4 c0=textureLod(uTex,vT,0.);float r0=min(coc(c0.a),uPar.z);vec3 s=c0.rgb;float w=1.;float ph=ign(gl_FragCoord.xy)*TAU;float R=max(r0,uPar.z*.35);
  for(int i=0;i<28;i++){float t=sqrt((float(i)+.5)/28.),a=float(i)*2.39996+ph;vec2 o=vec2(cos(a),sin(a))*t*R;vec4 q=textureLod(uTex,vT+o*vec2(uRes.y/uRes.x,1.),0.);float rq=min(coc(q.a),uPar.z);float k=(q.a>=c0.a-.2)?min(rq,r0*1.6):rq;float m=smoothstep(t*R-.0015,t*R+.0015,k);s+=min(q.rgb,vec3(9.))*m;w+=m;}
  oC=vec4(s/w,smoothstep(.0008,.003,max(r0,0.)));}
