// A flat clear cover shares a draw with the hinged front glass. Keep the
// existing parallax-correct probe for the room, but resolve the narrow bars
// of the reflected openings in metres: these can be <1 texel in the probe.
float lidPanes(vec2 p,vec2 halfSize,vec2 cells,vec2 aa) {
    vec2 cell=2.*halfSize/cells;
    vec2 gap=abs(fract((p+halfSize)/cell+.5)-.5)*cell;
    vec2 aperture=halfSize-abs(p);
    // Integrate the thin mullion across the pixel instead of widening it
    // when the lid is seen from far away or at a shallow angle.
    vec2 bar=clamp((gap+.035+aa)/(2.*aa),0.,1.)-clamp((gap-.035+aa)/(2.*aa),0.,1.);
    vec2 mask=smoothstep(-aa,aa,aperture)*(1.-bar);
    return mask.x*mask.y;
}

vec3 lidReflection(vec3 ray) {
    vec3 room=envAt(vW,ray,.015);
    if(ray.y<=0.)return room;
    vec2 toWall=(uHall.xy+.12-sign(ray.xz)*vW.xz)/max(abs(ray.xz),vec2(.0001));
    float tWall=min(toWall.x,toWall.y);
    float tRoof=(uHall.z-vW.y)/max(ray.y,.0001);
    vec2 pitch=uHall.xy*vec2(2./7.,2./5.);
    vec3 hit=vW+ray*min(tWall,tRoof);
    vec3 aa=max(vec3(.012),.55*fwidth(hit));
    if(tRoof<tWall) {
        // The two-by-four skylight grid is recessed above the roof opening.
        vec2 uv=hit.xz-pitch*floor(hit.xz/pitch+.5);
        vec2 halfSize=vec2(1.,pitch.y*.5-.45);
        vec2 slope=ray.xz/max(ray.y,.0001);
        vec2 aperture=halfSize-abs(uv+slope*.35);
        vec2 sides=smoothstep(-aa.xz,aa.xz,min(halfSize-abs(uv),aperture));
        float light=lidPanes(uv+slope*.12,halfSize,vec2(2.,4.),aa.xz);
        vec3 panel=mix(vec3(.030,.052,.105)*uK.z*.9,vec3(1.45,1.50,1.56),uK.x);
        // The probe and color pass use the same compressed HDR scale.
        panel/=1.+panel.b*.6;
        vec3 ceiling=mix(vec3(.007,.009,.014),vec3(.105,.104,.100),uK.x);
        return mix(room,mix(ceiling,panel,light*sides.x*sides.y),.83);
    }
    bool west=toWall.x<toWall.y;
    if((west?ray.x:ray.z)>0.)return room;
    vec2 uv=vec2(west?hit.z:hit.x,hit.y-4.5);
    float bay=west?pitch.y:pitch.x;
    uv.x-=bay*floor(uv.x/bay+.5);
    vec2 halfSize=vec2(west?2.15:2.10,3.);
    vec2 pixel=west?aa.zy:aa.xy;
    float pane=lidPanes(uv,halfSize,vec2(4.,3.),pixel);
    float h=smoothstep(-3.,3.,uv.y);
    vec3 sky=mix(mix(vec3(.066,.060,.070),vec3(.018,.026,.046),h)*uK.z*.52,
                 mix(vec3(2.25,2.20,2.05),vec3(1.45,1.90,2.55),h),uK.x)*1.35;
    sky/=1.+.6*max(max(sky.r,sky.g),sky.b);
    vec2 border=smoothstep(-pixel,pixel,halfSize+.08-abs(uv));
    vec3 frame=mix(vec3(.006,.007,.010),vec3(.052,.053,.055),uK.x);
    return mix(room,mix(frame,sky,pane),.85*border.x*border.y);
}

vec4 clearLid() {
    vec3 view=normalize(uCam.xyz-vW);
    vec3 ray=vec3(-view.x,view.y,-view.z);
    float nv=clamp(abs(view.y),0.,1.);
    // A polished dielectric reflects about four percent at normal incidence.
    // Roll off very shallow angles to keep the print visible under bright sky.
    float f=.04+.96*pow(1.-nv,5.);
    f=f/(1.+2.1*f);
    vec3 reflected=lidReflection(ray)*f;
    if(uSun.w>0. && dot(ray,uSun.xyz)>.99) {
        float disc=pow(clamp(dot(ray,uSun.xyz),0.,1.),2250.);
        reflected+=SUNC*(.080*uSun.w*disc*sunVis(vW,vec3(0.,1.,0.)));
    }
    // Actual pane size, independent of aspect ratio and zoom. A narrow
    // cool catchlight and mild edge absorption suggest the polished bevel.
    vec2 size=vec2(.886,.535);
    vec2 border=min(vU,1.-vU)*size;
    vec2 aa=max(vec2(.00025),.5*fwidth(vU)*size);
    vec2 bevel=1.-smoothstep(vec2(.005)-aa,vec2(.005)+aa,border);
    bevel*=min(vec2(1.),vec2(.005)/aa);
    float rim=max(bevel.x,bevel.y);
    // Light guided through the cut edge takes on the chamber lamp's color.
    // Use the lamp's existing animated intensity, including idle and fault.
    vec3 edge=vec3(.78,.94,1.)*mix(.037,.075,uK.x)+PR(1).rgb*.029;
    reflected+=edge*rim;
    float alpha=f+.010+.13*rim;
    return vec4(reflected/(1.+max(max(reflected.r,reflected.g),reflected.b)*.6),alpha);
}

void shadeStage(){
    if(vN.y>.99) {
        oC=clearLid();
        HIDE
        return;
    }
    shadeDoor();
}
