// Static millwork for the east and south service bays. Dimensions are in
// metres. Use the hall's own vertex format and materials, so props participate
// in the usual prepass, sunlight, environment and planar reflections.
import assert from 'node:assert/strict'

// Positions match the emitters on the packing table and maintenance bench.
const taskLights = [[5.62,1.86,16.08],[20.90,1.64,5.86],[21.23,1.79,-4.576]]

export function addPerimeter(g, {MAT: M}, layout) {
    const sections = []
    const frame = [M.frame], zinc = [M.shelf], rod = [M.steel], wood = [M.bench]
    const rubber = [M.rubber], spool = [M.spool], carton = [M.carton]
    const paint = n => [M.stock, n]
    const enamel = paint(0), grey = paint(1), blue = paint(5), amber = paint(6), rust = paint(3)
    const box = (x,y,z,w,h,d,m,c=0) => g.box(x,y,z,w,h,d,c,m)
    const cyl = (x,y,z,r,h,m,axis=1,n=10) => g.cyl([x,y,z],r,h,n,m,axis)
    const sides = [-1,1]
    // Local +Z is the front. Batch by working area so culling can omit
    // whole ranges without splitting up the individual parts of a prop.
    function place(x,z,angle,fn) {
        const start = g.v.length, c = Math.cos(angle), s = Math.sin(angle)
        fn()
        for (let i=start; i<g.v.length; i+=10) {
            const [u,,v,nx,,nz] = g.v.slice(i,i+6)
            g.v[i] = x + c*u + s*v
            g.v[i+2] = z + c*v - s*u
            g.v[i+3] = c*nx + s*nz
            g.v[i+5] = c*nz - s*nx
        }
    }
    function section(name,fn) {
        const first = g.x.length, start = g.v.length
        fn()
        const min = [Infinity,Infinity,Infinity], max = min.map(v => -v)
        for (let i=start; i<g.v.length; i+=10) {
            for (let axis=0; axis<3; ++axis) {
                min[axis] = Math.min(min[axis],g.v[i+axis])
                max[axis] = Math.max(max[axis],g.v[i+axis])
            }
            // These solids have no texture coordinates. Store warm task and
            // cool ambient light in UV, tagged by bit 3 of the stock index.
            let warm=0
            for(const [x,y,z] of taskLights){
                const a=x-g.v[i], b=y-g.v[i+1], c=z-g.v[i+2], r2=a*a+b*b+c*c
                const facing=(a*g.v[i+3]+b*g.v[i+4]+c*g.v[i+5])/Math.sqrt(.02+r2)
                warm+=.13*Math.max(.035,facing)*Math.min(1,Math.max(0,b)*5)/(.25+r2)
            }
            g.v[i+7]+=8
            g.v[i+8]=warm
            g.v[i+9]=.017*(1+.56*g.v[i+4])
        }
        assert(max[1]<2.4 && min[1]>-.002, name+' lacks ground clearance')
        assert(min[0]>layout.EX+1.5 || min[2]>layout.EZ+1.5, name+' blocks an aisle')
        sections.push({name,first,count:g.x.length-first,
            min:min.map(a=>Math.floor(a*1000)/1000),max:max.map(a=>Math.ceil(a*1000)/1000)})
    }
    function pallet(x,y,z) {
        for (const a of [-.52,0,.52]) {
            box(x+a,y+.012,z,.145,.024,1,wood)
            for (const b of [-.432,0,.432]) box(x+a,y+.066,z+b,.13,.084,.13,wood)
        }
        for (let i=-3;i<=3;++i) box(x,y+.12,z+i*.143,1.2,.024,.129,wood,Math.abs(i)===3?.003:0)
    }
    function parcel(x,y,z,w,d,h,front=true) {
        box(x,y+h/2,z,w,h,d,carton,.008)
        g.rect([x-.027,y+h+.002,z+d/2],[.054,0,0],[0,0,-d],wood)
        if(!front)return
        const face = (cx,cy,fw,fh,off,m) =>
            g.rect([cx-fw/2,cy-fh/2,z+d/2+off],[fw,0,0],[0,fh,0],m)
        face(x,y+h*.78,.052,.42*h,.002,wood)
        face(x+w*.245,y+h*.64,.135,.077,.002,enamel)
        for(let j=0;j<3;j++)face(x+w*.245,y+h*.69-j*.014,.098-.014*j,.006,.004,frame)
    }
    function load(x,z,layers) {
        pallet(x,0,z)
        for(let i=0;i<layers;i++) for(const a of sides) for(const b of sides)
            parcel(x+a*.285,.132+i*.354,z+b*.234,.555,.448,.35,b>0)
        for (const a of sides) {
            const h=layers*.354
            box(x+a*.37,.135+h,z,.021,.003,.927,frame)
            for(const b of sides)box(x+a*.37,.134+h/2,z+b*.461,.021,h,.003,frame)
        }
    }
    function jack() {
        for(const s of sides){
            box(s*.214,.091,-.45,.16,.054,1.22,amber,.014)
            cyl(s*.214,.045,-.947,.045,.12,rubber,0)
            cyl(s*.099,.098,.31,.098,.065,rubber,0,16)
            cyl(s*.099,.098,.31,.049,.07,zinc,0)
            box(s*.214,.24,.105,.149,.295,.074,amber,.025)
        }
        box(0,.32,.12,.568,.16,.128,amber,.032)
        box(0,.184,.208,.32,.052,.26,frame,.017)
        cyl(0,.32,.31,.077,.245,frame)
        cyl(0,.45,.31,.049,.16,rod)
        cyl(0,.484,.31,.08,.178,frame,0)
        cyl(0,.721,.31,.029,.5,zinc)
        box(0,.935,.31,.26,.044,.04,rubber,.014)
        for(const s of sides)box(s*.137,1.02,.31,.036,.2,.046,rubber,.012)
        cyl(0,1.118,.31,.026,.30,rubber,0,12)
        box(.063,.981,.31,.026,.06,.026,rust,.004)
    }
    function castors(x,z) {
        for(const a of sides)for(const b of sides) {
            const u=a*x,v=b*z
            cyl(u,.066,v,.066,.046,rubber,0)
            cyl(u,.066,v,.031,.052,zinc,0,8)
            box(u,.135,v,.065,.079,.088,frame,.009)
        }
    }
    function cabinetCart() {
        castors(.33,.215)
        box(0,.5,0,.80,.66,.52,frame,.025)
        for(let j=0;j<5;j++){
            const y=.236+j*.126
            box(0,y,.264,.731,.115,.025,blue,.006)
            box(0,y+.035,.286,.625,.015,.027,zinc)
        }
        box(0,.846,0,.832,.032,.558,rubber,.009)
        for (const s of sides)box(s*.405,.876,0,.021,.047,.544,grey)
        for (const s of sides)box(.46,.797,s*.17,.14,.026,.026,rod)
        cyl(.515,.797,0,.021,.395,rubber,2)
        box(-.131,.893,-.07,.389,.064,.267,rust,.011)
        box(-.131,.919,-.07,.335,.018,.218,frame)
        for(let j=-2;j<=2;j++) cyl(-.13+j*.057,.94,-.065,.014,.149,zinc,2,7)
    }
    function bench() {
        box(0,.85,0,2.32,.074,.892,wood,.01)
        for(const a of sides)for(const b of sides) {
            box(a*1.07,.413,b*.36,.064,.814,.064,frame,.006)
            box(a*1.07,.018,b*.36,.091,.036,.09,rubber)
        }
        for(const s of sides)box(0,.782,s*.356,2.182,.082,.064,zinc)
        box(0,.214,-.04,2.15,.043,.65,zinc,.009)
    }
    function tote(x,y,z,m) {
        box(x,y+.022,z,.57,.044,.391,m,.008)
        for(const s of sides){
            box(x+s*.276,y+.158,z,.025,.25,.38,m)
            box(x,y+.154,z+s*.188,.536,.244,.022,m)
            box(x,y+.277,z+s*.2,.601,.032,.023,m)
            box(x+s*.294,y+.277,z,.021,.032,.42,m)
            box(x,y+.218,z+s*.2,.157,.032,.006,rubber)
        }
    }
    function packing() {
        bench()
        for(const s of sides)box(s*1.041,1.365,-.39,.04,.955,.04,frame)
        box(0,1.857,-.39,2.138,.065,.055,grey)
        for(const s of sides)box(s*.786,1.853,-.165,.027,.034,.446,zinc)
        box(0,1.87,.055,1.862,.057,.121,frame,.013)
        box(0,1.841,.079,1.778,.033,.10,[M.led])
        for(let i=-1;i<=1;i++)tote(.648*i,.235,0,i===0?grey:blue)
        for (const a of sides) {
            box(-.63+a*.49,1.084,-.26,.032,.39,.04,frame,.005)
            box(-.63+a*.49,.904,-.26,.136,.034,.23,zinc)
        }
        cyl(-.63,1.24,-.26,.02,1.15,rod,0)
        cyl(-.63,1.24,-.26,.143,.79,carton,0,20)
        box(-.63,.896,.12,.791,.013,.52,carton)
        parcel(.39,.888,-.11,.55,.45,.39)
        box(.875,.921,.064,.347,.07,.346,grey,.014)
        box(.875,.971,.064,.32,.03,.32,zinc,.008)
        box(.875,.935,.244,.179,.042,.02,rubber)
        box(.855,.935,.257,.095,.026,.008,paint(4))
        cyl(.022,.913,.277,.076,.051,amber,1,16)
        cyl(.022,.94,.277,.049,.006,enamel)
    }
    function rollers() {
        for(const a of sides)for(const b of sides)
            box(a*.859,.396,b*.327,.052,.79,.052,frame)
        for(const s of sides) {
            box(0,.81,s*.331,2.13,.131,.058,blue,.009)
            box(s*.859,.21,0,.045,.044,.63,frame)
        }
        for(let j=-8;j<=8;j++)cyl(j*.121,.848,0,.048,.618,zinc,2,8)
        parcel(-.45,.897,0,.45,.43,.32)
        parcel(.211,.897,0,.527,.4,.27)
    }
    function service() {
        bench()
        for(const s of sides)box(s*1.055,1.249,-.383,.049,.76,.061,zinc)
        box(0,1.309,-.381,2.089,.637,.044,frame,.01)
        box(0,1.676,-.324,2.19,.045,.197,zinc,.004)
        box(0,1.643,-.239,1.813,.022,.042,[M.led])
        for(let j=-4;j<=4;j++) {
            const h=.16+.023*j
            box(j*.079-.393,1.369-h/2,-.326,.025,h,.023,zinc)
            cyl(j*.079-.393,1.379,-.326,.029,.02,rod,2,8)
        }
        for(let j=0;j<5;j++) {
            box(.112+j*.166,1.154,-.305,.149,.115,.158,j%2?blue:amber,.009)
            box(.112+j*.166,1.21,-.305,.123,.01,.13,rubber)
        }
        box(.676,.971,0,.547,.167,.33,blue,.019)
        box(.676,.955,.173,.187,.065,.018,zinc)
        cyl(-.757,.94,.19,.131,.097,frame)
        box(-.757,1.018,.19,.151,.105,.165,blue,.015)
        for(const s of sides)box(-.757+s*.092,1.111,.19,.061,.138,.18,zinc,.005)
        cyl(-.757,1.033,.19,.023,.472,rod,0)
        cyl(-.52,1.033,.19,.015,.211,rod,1)
        for(const s of sides)tote(s*.54,.235,0,grey)
    }
    function dryer(n) {
        box(0,.105,0,1.18,.21,.71,frame,.012)
        box(0,1.085,0,1.268,1.879,.772,grey,.025)
        box(0,1.114,.392,1.19,1.729,.023,frame,.01)
        for(const s of sides) {
            box(s*.54,1.124,.428,.052,1.664,.061,zinc,.006)
            box(s*.554,1.163,.48,.025,.301,.048,rubber,.006)
        }
        for(let j=0;j<3;j++) {
            const y=.438+j*.443
            box(0,y,.478,1.054,.033,.216,zinc)
            for(let k=-2;k<=2;k++) {
                const xyz=[k*.196,y+.192,.457]
                g.lathe([[.155,-.064],[.155,.064]],10,paint((k+2+j*3+n)%8),{at:xyz,axis:0})
                g.lathe([[.04,-.072],[.169,-.072],[.169,-.062]],10,spool,{at:xyz,axis:0})
                g.lathe([[.169,.062],[.169,.072],[.04,.072]],10,spool,{at:xyz,axis:0})
            }
        }
        box(0,1.865,.423,1.042,.163,.071,frame)
        box(0,1.788,.466,.931,.014,.029,[M.led])
        box(.288,1.864,.462,.315,.091,.014,rubber)
        box(.294,1.864,.473,.26,.061,.011,paint(4))
        for(let i=0;i<6;i++)box(-.412+i*.061,1.863,.464,.027,.084,.014,grey)
        for(let i=0;i<6;i++)box(.638,1.502+i*.048,-.03,.015,.018,.367,frame)
    }
    function electrical(number) {
        box(0,.098,0,.885,.194,.644,frame)
        box(0,1.109,0,.883,1.879,.639,enamel,.019)
        box(0,1.105,.324,.805,1.772,.032,grey,.011)
        for(const y of [.414,.465,.516,.567,1.716,1.767,1.818])
            box(0,y,.35,.526,.018,.037,frame)
        box(.294,1.063,.36,.042,.224,.06,rubber,.005)
        box(0,1.393,.35,.336,.215,.033,frame,.006)
        for(let i=-1;i<=1;i++)cyl(i*.09,1.39,.382,.024,.029,i===number?amber:rubber,2,8)
        box(0,2.069,0,.39,.055,.285,zinc,.008)
    }
    function recycling(m) {
        for(const a of sides)cyl(a*.263,.101,-.228,.101,.06,rubber,0,12)
        box(0,.486,0,.559,.898,.588,frame,.05)
        box(0,.969,0,.616,.102,.632,m,.027)
        box(0,1.033,-.007,.4,.037,.194,rubber,.01)
        box(0,.664,.295,.286,.171,.008,enamel)
        for(const a of sides)box(a*.137,.666,.302,.017,.139,.01,m)
    }
    section('inbound',()=>{
        place(-11.29,16.32,-.05,()=>load(0,0,3))
        place(-9.83,16.32,0,()=>load(0,0,2))
        place(-9.83,17.49,0,jack)
        place(-7.9,16.32,.025,()=>{for(let i=0;i<5;i++)pallet(0,i*.132,0)})
        place(-6.43,16.32,-.055,()=>pallet(0,0,0))
    })
    section('dispatch',()=>{
        place(5.62,16.02,0,packing)
        place(7.945,16.02,0,rollers)
        place(9.73,16.14,-.16,()=>recycling(blue))
        place(10.48,16.09,-.05,()=>recycling(amber))
    })
    section('staging',()=>{
        place(14.27,15.77,.14,()=>load(0,0,2))
        place(16.08,15.79,-.018,()=>{for(let i=0;i<2;i++)pallet(0,i*.132,0)})
        place(16.058,16.96,-.018,jack)
    })
    section('maintenance',()=>{
        place(20.63,5.86,Math.PI/2,service)
        place(20.81,7.74,1.21,cabinetCart)
        place(20.52,9.19,Math.PI/2,()=>recycling(paint(4)))
        place(20.55,9.89,Math.PI/2,()=>recycling(blue))
    })
    section('filament',()=>{
        for(let i=0;i<2;i++)place(20.74,-3.91-1.333*i,Math.PI/2,()=>dryer(i*3))
        place(21.52,-2.18,1.3,cabinetCart)
        for(let i=-1;i<=1;i++)place(20.74,-8.91-i*.952,Math.PI/2,()=>electrical(i))
    })
    return sections
}

// Only the translucent diffusers belong to the mirror pass. Extending the
// same ceiling grid avoids a hard end to the highlights on the outer floor.
export function extendDiffusers(g, M, {HALL:h}) {
    const dx=h.x*2/7, dz=h.z*2/5
    for(let i=0;i<10;i++)for(let j=0;j<8;j++){
        if(i<7 && j<5)continue
        g.rect([-h.x+(i+.5)*dx-1,h.h+.35,-h.z+j*dz+.45],
            [2,0,0],[0,0,dz-.9],[M.skylight,0])
    }
}

// Build contact and directional visibility once during the export. The light
// atlas keeps the original texel density and all existing machine lighting.
// Added props cast shadows even beyond the bounds of the live shadow camera.
export function perimeterLighting(g, sections, layout, sun, floor) {
    const w=floor.w+352, h=floor.h+320
    const sx=floor.w/(2*layout.HALL.x), sz=floor.h/(2*layout.HALL.z)
    const ao=new Float32Array(w*h), shadow=new Float32Array(w*h)
    function project(mask,dx,dz) {
        const points = []
        for(let i=sections[0].first;i<g.x.length;i+=3) {
            for(let k=0;k<3;k++) {
                const off=g.x[i+k]*10, y=g.v[off+1]
                points[k]=[(g.v[off]+y*dx)*sx+floor.w*.5,
                           (g.v[off+2]+y*dz)*sz+floor.h*.5,y]
            }
            const [[x0,z0,y0],[x1,z1,y1],[x2,z2,y2]]=points
            const ax=x1-x0,az=z1-z0,bx=x2-x0,bz=z2-z0,det=ax*bz-az*bx
            if(Math.abs(det)<1e-7)continue
            const xMin=Math.floor(Math.min(x0,x1,x2)),xMax=Math.ceil(Math.max(x0,x1,x2))
            const zMin=Math.floor(Math.min(z0,z1,z2)),zMax=Math.ceil(Math.max(z0,z1,z2))
            assert(xMin>=0 && zMin>=0 && xMax<=w && zMax<=h,'Props exceed baked atlas')
            for(let z=zMin;z<zMax;z++)for(let x=xMin;x<xMax;x++){
                const a=((x+.5-x0)*bz-(z+.5-z0)*bx)/det
                const b=((z+.5-z0)*ax-(x+.5-x0)*az)/det
                if(a<0||b<0||a+b>1)continue
                const height=y0+a*(y1-y0)+b*(y2-y0)
                const value=mask===shadow?1:1/(1+2.9*height)
                const p=z*w+x
                mask[p]=Math.max(mask[p],value)
            }
        }
    }
    project(ao,0,0)
    project(shadow,-sun[0]/sun[1],-sun[2]/sun[1])
    // Three sliding box filters approximate each penumbra in linear time.
    function blur(mask,r) {
        let a=mask.slice(),b=new Float32Array(w*h)
        for(let pass=0;pass<6;pass++){
            const step=pass%2?w:1
            // All triangles are further than 3*r texels from atlas edges.
            let sum=0
            for(let x=0;x<step;x++) {
                sum=0
                for(let i=x+r*step;i<a.length-r*step;i+=step){
                    sum+=a[i+r*step]-a[i-r*step]
                    b[i]=(sum+a[i-r*step])/(2*r+1)
                }
            }
            ;[a,b]=[b,a]
        }
        return a
    }
    const penumbra=blur(shadow,1), near=blur(ao,2), far=blur(ao,7)
    function extend(rgb,day) {
        const bpp=day?4:3, light=Buffer.alloc(w*h*bpp)
        // Continue the unoccluded aisles. Do not copy dark silhouettes of
        // machine beds, pallets or shelving into the new floor area.
        for(let z=0;z<h;z++)for(let x=0;x<w;x++){
            const factor=Math.max(0,Math.min(1,Math.max(x-floor.w+9,z-floor.h+17)/16))
            const tx=x<floor.w-10?x:Math.round(floor.w*.5+sx*(15.3+Math.sin(x*.034)*.55))
            const tz=z<floor.h-17?Math.max(44,z):Math.round(floor.h*.5+sz*(10.34+Math.sin(z*.053)*.51))
            const orig=(Math.min(z,floor.h-1)*floor.w+Math.min(x,floor.w-1))*3
            const sample=(tz*floor.w+tx)*3,q=z*w+x
            const shade=Math.max(.26,1-.24*ao[q]-.36*near[q]-.31*far[q])
            let falloff=0
            if(!day && (x>=floor.w-68 || z>=floor.h-48)) {
                const wx=(x-floor.w*.5)/sx, wz=(z-floor.h*.5)/sz
                for(const [cx,,cz] of taskLights)
                    falloff+=Math.exp(-.45*((wx-cx)**2+(wz-cz)**2))
            }
            for(let k=0;k<3;k++){
                const indirect=rgb[orig+k]*(1-factor)+rgb[sample+k]*factor
                const spill=falloff*(k===0?18600:k===1?13700:9500)
                light[q*bpp+k]=Math.round(Math.min(255,Math.sqrt(indirect*indirect+spill)*shade))
            }
            if(day)light[q*bpp+3]=Math.round(255*(1-Math.max(0,Math.min(1,penumbra[q]))))
        }
        return light
    }
    return {w,h,extend}
}

export function perimeterShader(name,pass,src,floor) {
    if(name==='hall' && ['main','refl','env'].includes(pass)) {
        // Beyond the old wall the probe sampler used to clamp to a thin,
        // dark strip. Extend the closest lit aisle to the new work bays.
        return src.replace('vec3 gi(vec3 p,vec3 n){',
            'vec3 gi(vec3 p,vec3 n){\n  if(vM.y>=8.)p.xz=min(p.xz,uHall.xy-vec2(2.45,2.1));')
            .replace('uStock[int(vM.y+.5)]','uStock[int(vM.y+.5)&7]')
            .replace('  float up=smoothstep(',`  if(vM.y>=8.) {
    vec3 task=vec3(1.,.8,.52)*vU.x+vec3(.72,.84,1.)*vU.y;
    c+=k.alb*task*mix(1.,.61,uK.x);
    if(M==11)c+=vec3(1.,.88,.69)*mix(.65,1.4,uK.x);
  }
  float up=smoothstep(`)
    }
    if(name!=='floor' || pass!=='main')return src
    const fn=`vec4 flGI(vec2 p){
  vec2 size=vec2(textureSize(uFlD,0));
  vec2 pixel=(p/uHall.xy*.5+.5)*vec2(${floor.w}.,${floor.h}.);
  // Past the transport lanes, fold only the empty last strip of the atlas.
  vec2 t=max(pixel-(size-64.),vec2(0.));
  vec2 uv=(pixel-t+64.-abs(mod(t,128.)-64.))/size;
  vec3 c=vec3(0);float sun=1.;
  if(uK.x>.002){vec4 a=texture(uFlD,uv);c+=a.rgb*a.rgb*uFlS.x*uK.x;sun=a.a;}
  if(uK.x<.998){vec3 a=texture(uFlN,uv).rgb;c+=a*a*uFlS.y*(1.-uK.x)*uK.z*NTINT;}
  return vec4(c,sun);
}`
    return src.replace(/vec3 flGI\(vec2 p\)\{[^\n]+/,fn)
        .replace('vec3 c=k.alb*(flGI(p.xz)*1.0+', 'vec4 irradiance=flGI(p.xz);vec3 c=k.alb*(irradiance.rgb+')
        .replace('float s=sunVis(p,vec3(0,1,0));','float s=sunVis(p,vec3(0,1,0))*irradiance.w;')
        .replace('yl*=mix(.25,1.,worn);',`// Broken paint at the edges of the access lanes
  vec2 marks=abs(p.yx-vec2(14.37,19.08));
  vec2 dash=step(vec2(.25),fract(p/1.65));
  float edge=min(max(marks.x,abs(p.x-2.)-15.),max(marks.y,abs(p.y)-10.8));
  float stroke=1.-smoothstep(.025,.025+px,edge);
  yl=max(yl,stroke*(marks.x<marks.y?dash.x:dash.y)*.67);
  yl*=mix(.25,1.,worn);`)
        .replace('float ext=length(max(p-uHall.xy,0.));c*=exp(-ext*mix(.17,.085,uK.x));',
                 'float ext=length(max(abs(p)-uHall.xy-vec2(8.),0.));c*=mix(.56,1.,exp(-ext*.038));')
}
