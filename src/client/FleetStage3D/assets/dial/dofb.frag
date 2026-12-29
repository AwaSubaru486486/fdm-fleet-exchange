in vec2 vT; layout(location=0) out vec4 oC;
 uniform sampler2D uTex; void main(){vec4 c=texture(uTex,vT);vec3 s=c.rgb*1.5;float w=1.5;for(int i=0;i<8;i++){float a=float(i)*.7854+.39;vec2 o=vec2(cos(a),sin(a))*uRes.zw*(i%2==0?1.4:2.6);vec4 q=texture(uTex,vT+o);float k=q.a+.001;s+=q.rgb*k;w+=k;}oC=vec4(mix(c.rgb,s/w,c.a),c.a);}
