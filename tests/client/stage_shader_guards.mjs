// Keep desktop fixes in both extractors so a fresh Stage 2 export cannot
// reintroduce non-finite reflection texels.
import assert from 'node:assert/strict'

function patch(source, before, after) {
    assert(source.includes(before), 'Unexpected Stage 2 GLSL near ' + before)
    return source.replace(before, after)
}

const normals = `
bool usableDirection(vec3 value){
    float squared=dot(value,value);
    return squared>1e-20 && !isinf(squared) && !isnan(squared);
}
vec3 unitOr(vec3 value,vec3 fallback){
    return usableDirection(value) ? normalize(value) : fallback;
}
`

function printNormals(source, dial) {
    // Evaluate derivatives before any cap/occlusion discard. Subpixel
    // triangles can still give two collinear screen-space derivatives.
    const weight = dial ? 'PR(vI,8).w' : 'vG.w'
    const inside = dial ? 'if(!ff){n=-n;inside=true;}' : 'bool ins=!ff;if(ins)n=-n;'
    let s = patch(source, '#ifdef P_PRE', normals+'#ifdef P_PRE')
    s = patch(s, 'void main(){\n#ifdef P_REFL', `void main(){
  vec3 faceArea=cross(dFdx(vW),dFdy(vW));
#ifdef P_REFL`)
    s = s.replaceAll('n=normalize(vN)', 'n=unitOr(vN,vec3(0.,1.,0.))')
    const original = 'vec3 gn=normalize(cross(dFdx(vW),dFdy(vW)));if(dot(gn,V)<0.)gn=-gn;'
        + inside + (dial ? '\n    ' : '') + 'n=normalize(mix(n,gn,' + weight + '));'
    s = patch(s, original, `${inside}
    // Keep the oriented mesh normal if no geometric normal is defined.
    if(usableDirection(faceArea)){
      vec3 gn=normalize(faceArea);
      if(dot(gn,V)<0.)gn=-gn;
      n=unitOr(mix(n,gn,${weight}),n);
    }`)
    return patch(s,'n=normalize(n+vec3(0,1,0)*sin(fract(k)*TAU)*-.42*fd);',
                   'n=unitOr(n+vec3(0,1,0)*sin(fract(k)*TAU)*-.42*fd,n);')
}

const finite = `
bool invalidSample(vec4 v) {
    return any(isnan(v)) || any(isinf(v));
}
`

// Before RGBA16F conversion a bad surface fragment can be discarded to keep
// the underlying surface and depth. An invalid additive bloom tap contributes
// no light. Preserve finite specular highlights: half-float conversion on the
// reference GPU saturates those, and rejecting them would dim the bloom.
export function guardFragment(name, pass, source) {
    const dial = pass === 'dial'
    let s = source
    if(name==='print' && pass!=='shadow')s=printNormals(s,dial)
    const surface = dial
        ? ['machine','print','tube','prop','stone','tower','floor','glass'].includes(name)
        : ['main','refl'].includes(pass) && ['floor','deck','mach','hall','print','tube','glass'].includes(name)
    const bloom = name==='down' || name==='up'
    if(surface || bloom || name==='comp'){
        assert(s.includes('void main(){') && s.includes('out vec4 oC'),name + '.' + pass)
        s=s.replaceAll('void main(){','void shadeStage(){')
        const reject = bloom ? 'oC=vec4(0.);' : name==='comp' ? 'oC=vec4(0.,0.,0.,1.);' : 'discard;'
        return s.trimEnd() + '\n' + finite + `void main(){
    shadeStage();
    if(invalidSample(oC)) ${reject}
    oC=clamp(oC,vec4(-65504.),vec4(65504.));
}
`
    }
    if(name==='final'){
        // Retain the base scene if a post-processing input is invalid.
        s=patch(s,'void main(){vec3 c=texture(uTex,vT).rgb;',finite+`void main(){
  vec4 base=texture(uTex,vT);
  vec3 c=invalidSample(base)?vec3(0.):base.rgb;
  `)
        s=patch(s,'c=mix(c,d.rgb,d.a*min(uPar2.x*4.,1.));',
                  'if(!invalidSample(d))c=mix(c,d.rgb,d.a*min(uPar2.x*4.,1.));')
        s=patch(s,dial?'c+=texture(uBloom,vT).rgb*uPar.y;':'vec3 b=texture(uBloom,vT).rgb;c=mix(c,b,uPar.y);',
                'vec4 glow=texture(uBloom,vT);if(!invalidSample(glow))' +
                (dial?'c+=glow.rgb*uPar.y;':'c=mix(c,glow.rgb,uPar.y);'))
    }
    return s
}
