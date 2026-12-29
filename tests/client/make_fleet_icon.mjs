// Offline, multi-resolution Windows icon. Coverage sampling keeps the four
// original squares sharp even at 16px and at fractional desktop scale factors.
import {writeFileSync} from "node:fs"
import {crc32,deflateSync} from "node:zlib"
function chunk(key,bytes){
    const tag=Buffer.from(key),buf=Buffer.alloc(bytes.length+12)
    buf.writeUInt32BE(bytes.length)
    tag.copy(buf,4);bytes.copy(buf,8)
    buf.writeUInt32BE(crc32(buf.subarray(4,-4)),buf.length-4)
    return buf
}
function png(size){
    const h=Buffer.alloc(13)
    h.writeUInt32BE(size);h.writeUInt32BE(size,4);h[8]=8;h[9]=6
    const stride=4*size+1,data=Buffer.alloc(stride*size)
    const margin=Math.max(1,Math.round(size*.063)),gap=Math.max(2,2*Math.round(size*.056))
    const side=(size-2*margin-gap)/2,r=side*.17
    for(let y=0;y<size;y++)for(let x=0;x<size;x++){
        const off=y*stride+1+x*4
        const cx=(x<size/2?margin:size/2+gap/2)+side/2
        const cy=(y<size/2?margin:size/2+gap/2)+side/2
        let inside=0
        for(let i=0;i<8;i++)for(let j=0;j<8;j++){
            const a=Math.max(0,Math.abs(x+(i+.5)/8-cx)-side/2+r)
            const b=Math.max(0,Math.abs(y+(j+.5)/8-cy)-side/2+r)
            if(a*a+b*b<=r*r)inside++
        }
        const color=(x<size/2 && y<size/2)?[229,132,88]:[187,176,161]
        data.set([...color,Math.round(inside*255/64)],off)
    }
    return Buffer.concat([Buffer.from('89504e470d0a1a0a','hex'),chunk('IHDR',h),chunk('IDAT',deflateSync(data)),chunk('IEND',Buffer.alloc(0))])
}
const sizes=[16,20,24,32,40,48,64,96,128,256],images=sizes.map(png)
const header=Buffer.alloc(6+16*sizes.length)
header.writeUInt16LE(1,2);header.writeUInt16LE(images.length,4)
let offset=header.length
images.forEach((image,i)=>{
    const j=6+i*16
    header[j]=header[j+1]=sizes[i]%256
    header.writeUInt16LE(1,j+4);header.writeUInt16LE(32,j+6)
    header.writeUInt32LE(image.length,j+8);header.writeUInt32LE(offset,j+12);offset+=image.length
})
writeFileSync(new URL('../../src/client/fleet.ico',import.meta.url),Buffer.concat([header,...images]))
