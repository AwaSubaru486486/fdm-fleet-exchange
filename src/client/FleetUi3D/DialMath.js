.pragma library
const pi = Math.PI, half = pi/2, tau = 2*pi, rad = pi/180
const rings = [0,3,7,12,18,25], order = [0,1,3,2]
function station(i) {
    let j=0
    const k=i%25
    while(k>=rings[j+1]) ++j
    const sector=order.indexOf(Math.floor(i/25)), r=5.3+1.5*j
    const a=-pi+sector*half+.6/r+(k-rings[j]+.5)*(half-1.2/r)/(3+j)
    return {x:Math.cos(a)*r,z:Math.sin(a)*r,y:.30+(4-j)*.42,a:a,j:j,id:i+1}
}
const seats = Array.from({length:100}, (_,i)=>station(i))
function device(col) {return order[Math.floor(col/25)]*25+col%25+1}
function circle(r,y,n=24) {
    return Array.from({length:n},(_,i)=>[r*Math.cos(i/n*tau),y,r*Math.sin(i/n*tau)])
}
const panorama = circle(12.7,0).concat(circle(4.2,9.15,12))
const overhead = circle(16.1,0)
function fit(rig,core,kind,id) {
    const vw=Math.max(1,rig.viewWidth-rig.insetLeft-rig.insetRight),h=rig.viewHeight
    if(kind==="approach"){
        // Look in from the open side of this seat, clear of the central tower.
        const s=seats[id-1]
        return [s.x,s.y+.66,s.z,Math.log(12.4*Math.max(1,Math.min(1.6,1.02*h/vw))),
                half-s.a+.24,38*rad,25*rad,0]
    }
    if(kind==="focus") {
        const s=seats[id-1]
        return [s.x,s.y+.72,s.z,Math.log(5*Math.max(1,Math.min(1.7,1.05*h/vw))),half-s.a+.40,12*rad,27*rad,1]
    }
    if(kind==="tower") {
        let a=core.cam[4]
        for(let k=0;k<3;k++){
            const d=a-k*tau/3,e=d-Math.round(d/tau)*tau
            if(Math.abs(e)<.5)a+=(e<0?-1:1)*(.5-Math.abs(e))
        }
        return [0,2.53+5.2*.52,0,Math.log(19),a,9*rad,24*rad,.5]
    }
    const top=kind==="dialTop", pts=top?overhead:panorama
    const pad=top?[.02,.02,.01]:[.03,.035,.012]
    const c=[0,top?0:2.2,0,Math.log(46),top?0:.56,top?half:24*rad,24*rad,0]
    for(let k=0;k<16;k++){
        const o=core.optics(c)
        let a=1e9,b=-1e9,t=1e9,u=-1e9
        for(const p of pts){
            const q=core.proj(o,p)
            a=Math.min(a,q[0]); b=Math.max(b,q[0])
            t=Math.min(t,q[1]); u=Math.max(u,q[1])
        }
        const m=2*o.d*o.t/h,ey=(t+u-h*(1+pad[0]-pad[1]))/2
        if(top)c[2]+=ey*m
        else c[1]-=ey*m/Math.max(.3,Math.cos(c[5]))*.8
        c[3]+=Math.log(Math.max((b-a)/(vw*(1-2*pad[2])),(u-t)/(h*(1-pad[0]-pad[1]))))*.8
    }
    return c
}
// Same wall profile as tower.vert. Interpolate the actual mesh samples so
// the pointer follows the fluted silhouette, including the four deeper joints.
const wallY = Array.from({length:289},(_,i)=>1.44+.405*Math.cos(4.7*i/288-.9)+.0009*(i%2))
const ribX = [0,.045,.115,.25,.5]
const ribs = [.005,.008].map(depth=>ribX.map(x=>{
    const t=Math.min(1,x/.13)
    return .0012*(1-Math.cos(tau*x))-depth*(1-t*t*(3-2*t))
}))
function wallRadius(s,v) {
    const nearest=Math.round(s), u=Math.abs(s-nearest), layer=v*288
    const i=u<.045?0:u<.115?1:u<.25?2:3, j=Math.min(287,Math.floor(layer))
    const r=ribs[nearest%25===0?1:0]
    return wallY[j]+(wallY[j+1]-wallY[j])*(layer-j)
         + r[i]+(r[i+1]-r[i])*(u-ribX[i])/(ribX[i+1]-ribX[i])
}
function towerHit(eye,d,limit) {
    // First clip to the actual height and the circumscribed cylinder.
    let lo=0, hi=limit
    if(Math.abs(d[1])<1e-10) {
        if(eye[1]<2.53 || eye[1]>7.73)return null
    } else {
        const a=(2.53-eye[1])/d[1], b=(7.73-eye[1])/d[1]
        lo=Math.max(lo,Math.min(a,b))
        hi=Math.min(hi,Math.max(a,b))
    }
    const A=d[0]*d[0]+d[2]*d[2], B=eye[0]*d[0]+eye[2]*d[2]
    const C=eye[0]*eye[0]+eye[2]*eye[2]-1.85*1.85
    if(A>1e-12) {
        const q=B*B-A*C
        if(q<0)return null
        const root=Math.sqrt(q)
        lo=Math.max(lo,(-B-root)/A)
        hi=Math.min(hi,(-B+root)/A)
    } else if(C>0)return null
    // Normalized pointer ray. Approach the first wall from either side of
    // the open top. The largest rib slope is under 1.3, so a half-distance
    // step cannot cross a neighboring column on an oblique view.
    for(let i=0,t=lo;i<64 && t<=hi;++i) {
        const x=eye[0]+t*d[0], z=eye[2]+t*d[2]
        const v=Math.max(0,Math.min(1,(eye[1]+t*d[1]-2.53)/5.2))
        const s=(Math.atan2(z,x)+pi)*100/tau
        const radius=wallRadius(s,v), gap=Math.sqrt(x*x+z*z)-radius
        if(Math.abs(gap)<.00008 || (v>.999999 && gap<=0 && gap>=-.045*radius))
            return {id:0,col:Math.floor(s)%100,row:Math.min(143,Math.floor(v*144)),depth:t}
        t+=Math.abs(gap)*.5
    }
    return null
}
function pick(core,x,y) {
    const o=core.optics(core.cam), d=core.ray(o,x,y), eye=o.eye
    const tower=towerHit(eye,d,1e9)
    // When both ray endpoints are inside the inner aisle or above every
    // printer, none of the hundred printer boxes can hide the picked wall.
    if(tower && (eye[0]*eye[0]+eye[2]*eye[2]<4.4*4.4 ||
                 Math.min(eye[1],eye[1]+tower.depth*d[1])>3.64))return tower
    let best=tower?tower.depth:1e9,id=0
    for(const s of seats){
        const c=Math.cos(s.a),n=Math.sin(s.a)
        const local=v=>[v[0]*n-v[2]*c,v[1],v[0]*c+v[2]*n]
        const t=core.hitBox(local([eye[0]-s.x,eye[1]-s.y,eye[2]-s.z]),local(d),
                            [-.58,-.05,-.62],[.58,1.66,.56])
        if(t>=0 && t<best){best=t;id=s.id}
    }
    if(tower && !id)return tower
    if(!id)for(let j=0;j<5;j++) {
        const k=(.30+(4-j)*.42-eye[1])/d[1]
        if(k<=0||k>best)continue
        const px=eye[0]+k*d[0],pz=eye[2]+k*d[2],r=Math.hypot(px,pz)
        if(r<5.3+1.5*j-.7 || r>5.3+1.5*j+.8)continue
        const seat=seats.find(s=>s.j===j && Math.hypot(px-s.x,pz-s.z)<.95)
        if(seat){best=k;id=seat.id}
    }
    return {id:id,col:-1,row:-1}
}

// Eye, target, vertical field of view and leg duration, from the original aisle tour.
const aisle = [[[15.2,1.55,0.1],[9,0.95,-0.7],0.6,3600],[[9.2,1.45,0.12],[4,0.8,-1.5],0.62,5200],[[2.4,1.4,-0.1],[-2.6,0.85,1.5],0.62,5800],[[-5.2,1.5,0.05],[-9.6,0.7,1.4],0.6,5800],[[-11.6,6.2,9.4],[-5.6,0.4,3.9],0.48,5600],[[0.3,2.7,12.4],[-0.7,0.7,6.6],0.55,5400],[[0.12,1.5,7.6],[1.2,0.85,2.8],0.62,4600],[[-0.1,1.45,0.8],[-1.2,0.8,-4],0.62,5600],[[0.1,1.6,-4.4],[1.3,0.7,-8.8],0.6,4800],[[11,7,-10.2],[5,0.3,-4.4],0.48,5600]]
function route(n) {
    const [eye,t,fov,ms]=aisle[n%aisle.length]
    const x=eye[0]-t[0],y=eye[1]-t[1],z=eye[2]-t[2],dist=Math.hypot(x,y,z)
    return {pose:{x:t[0],y:t[1],z:t[2],dist:dist,az:Math.atan2(x,z),el:Math.asin(y/dist),fov:fov},ms:ms}
}
