layout(location=0) in vec2 aP; layout(location=1) in vec4 aA; layout(location=2) in vec4 aB; out vec2 vU; flat out vec4 vB;
void main(){vU=aP;vB=aB;float c=cos(aA.z),s=sin(aA.z);vec2 q=aP*vec2(aA.w,aB.w);vec2 p=aA.xy+vec2(q.x*c-q.y*s,q.x*s+q.y*c);gl_Position=vec4(p/17.,0.,1.);}
