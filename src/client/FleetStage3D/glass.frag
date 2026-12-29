#version 440
layout(location=0) in vec2 qt_TexCoord0;
layout(location=0) out vec4 fragColor;
layout(std140,binding=0) uniform buf {
    mat4 qt_Matrix; float qt_Opacity; float strength; float day;
    vec2 corners; vec2 paneSize; vec4 crop;
} u;
layout(binding=1) uniform sampler2D source;
void main(){
    vec2 uv=qt_TexCoord0, halfSize=u.paneSize*.5;
    vec2 local=(uv-.5)*u.paneSize;
    float radius=local.x<0. ? u.corners.x : u.corners.y;
    vec2 q=abs(local)-halfSize+radius;
    float distance=length(max(q,vec2(0.)))+min(max(q.x,q.y),0.)-radius;
    float cover=1.-smoothstep(-.42,.42,distance);
    float bend=exp(-abs(distance)*.33);
    vec2 center=uv-.024*bend*(uv-.5);
    vec3 light=texture(source,u.crop.xy+center*u.crop.zw).rgb;
    vec3 tint=mix(vec3(.085,.085,.081),vec3(.978,.969,.947),u.day);
    float darkness=dot(light,vec3(.213,.715,.072));
    float safe=mix(min(.83,u.strength+.34*smoothstep(.24,.9,darkness)),min(.88,u.strength+.05+.23*(1.-smoothstep(.01,.75,darkness))),u.day);
    vec3 c=mix(light,tint,safe);
    float glow=.05*max(0.,1.-.8*uv.y-.6*uv.x);
    c=mix(c,mix(vec3(.973,.973,.956),vec3(1.,.965,.904),u.day),glow);
    float rim=smoothstep(-1.25,-.65,distance);
    c=mix(c,mix(vec3(.937,.937,.92),vec3(1.),u.day),rim*(.087+.15*max(0.,.9-uv.y)));
    fragColor=vec4(c,1.)*(cover*u.qt_Opacity);
}
