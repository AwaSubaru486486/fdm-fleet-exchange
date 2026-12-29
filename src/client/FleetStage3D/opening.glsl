// Only the first 2.4 seconds of the workshop use this resolve. Derive
// contours from the actual visible surfaces at the final camera pose.
uniform float uOpening;
uniform sampler2D uAO;  // normal / linear depth prepass during opening

float crossSection(vec4 p,vec4 q,vec4 r) {
    // A second derivative suppresses planar ramps on the floor and walls.
    float edge=abs((p.a-q.a)+(r.a-q.a))/max(.1,q.a);
    return smoothstep(.0018,.017,edge);
}

float contours(vec4 centre) {
    vec2 dx=vec2(uRes.z,0.),dy=vec2(0.,uRes.w);
    vec4 l=texture(uTex,vT-dx),r=texture(uTex,vT+dx);
    vec4 b=texture(uTex,vT-dy),t=texture(uTex,vT+dy);
    float edges=max(crossSection(l,centre,r),crossSection(b,centre,t));
    vec3 lum=vec3(.2126,.7152,.0722);
    float detail=max(abs(dot(l.rgb-r.rgb,lum)),abs(dot(t.rgb-b.rgb,lum)));
    float crease=0.;
    if(uFx.y>.5) {
        vec3 normal=texture(uAO,vT).xyz;
        vec3 n1=texture(uAO,vT+dx).xyz-normal,n2=texture(uAO,vT+dy).xyz-normal;
        crease=smoothstep(.15,1.3,max(dot(n1,n1),dot(n2,n2)));
    }
    return max(edges*.88,max(crease*.40,smoothstep(.085,.70,detail)*.55));
}
void main() {
    gradeScene();
    if(uOpening>=1.)return;
    vec4 centre=texture(uTex,vT);
    vec3 canvas=mix(vec3(20.,18.,16.),vec3(221.,218.,211.),uK.x)/255.;
    vec3 ink=mix(vec3(.85,.80,.72),vec3(.25,.21,.17),uK.x);
    float travel=dot(vec2(vT.x,1.-vT.y),vec2(.56,.44));
    float phase=uOpening-.31*travel;
    float drawn=smoothstep(-.035,.125,phase);
    float dry=1.-smoothstep(.16,.37,phase);
    float edge=contours(centre);
    vec3 copper=mix(vec3(.88,.48,.30),vec3(.60,.26,.10),uK.x);
    vec3 sketch=mix(canvas,mix(ink,copper,.34*dry),edge*drawn);
    float scene=smoothstep(.31+.12*travel,.88+.10*travel,uOpening);
    oC=vec4(mix(sketch,oC.rgb,scene),1.);
}
