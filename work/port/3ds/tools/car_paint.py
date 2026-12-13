"""Independent HSL paint shading for flagged owner hard-model textures.

The colour tuple is R,G,B,hue_shift,highlight_percent,shadow_percent,pivot.
Original masks preserve non-paint codebook/pixel words verbatim.
"""
import re
import struct

def f32(value):
    return struct.unpack('<f',struct.pack('<f',value))[0]


def read_colours(data, identity):
    previous=(None,[])   # (Group, resolved paint list) of the car before
    for block in data.decode('latin1').split('[CAR]')[1:]:
        ident=re.search(r'^Ident\s*=\s*(\S+)\s*$',block,re.M)
        group=re.search(r'^Group\s*=\s*(\S+)\s*$',block,re.M)
        group=group[1] if group else None
        result=[]
        pivot=None
        for match in re.finditer(r'^Colour\s*=\s*(?:"([^"]+)"[ \t]*([^\r\n]+)|0[ \t]*$)',block.replace('\r',''),re.M):
            if match[1] is None:
                # 0x8c016100..0x8c0161ba: "0" takes the previous car's entry when the Group matches, else ends the list.
                if group is None or previous[0]!=group or len(result)>=len(previous[1]):break
                result.append(previous[1][len(result)])
                pivot=result[-1][1][6]
                continue
            values=tuple(map(int,match[2].split()))
            # Loader 0x8c016bac colour case: sscanf "%d %d %d %d %d %d %d" (0x8c0ef3dc) into stack locals, bytes stored
            # B+4 G+5 R+6 shift+8 highlight+9 shadow+10 pivot+11. A 6-value line (SPIDER "Sports Yellow", JENSEN "Green")
            # leaves the pivot local unwritten: INFERRED to hold the previous Colour line's pivot (same frame slot).
            if len(values)==6 and pivot is not None: values+=(pivot,)
            if len(values)!=7 or not all(0<=v<=255 for v in values[:3]) or not -128<=values[3]<=127 or not all(0<=v<=100 for v in values[4:6]) or not 0<values[6]<=63:
                raise ValueError('invalid paint definition')
            pivot=values[6]
            result.append((match[1],values))
        if ident and ident[1]==identity:
            if not result:raise ValueError('selected car has no paint definitions')
            return result
        previous=(group,result)
    raise ValueError('selected car not found in owner definitions')


def paint_word(shade, colour):
    r,g,b,shift,highlight,shadow,pivot=colour
    if not 0<=shade<=63 or not 0<pivot<=63:
        raise ValueError('invalid paint shade or pivot')
    r,g,b=[f32(v/255) for v in (r,g,b)]
    hi,lo=max(r,g,b),min(r,g,b)
    light=f32(f32(hi+lo)/2)
    delta=f32(hi-lo)
    saturation=0 if not delta else f32(delta/(f32(hi+lo) if light<=0.5 else f32(f32(2-hi)-lo)))
    if not delta: h=0
    elif hi==r: h=f32(f32(g-b)/delta)
    elif hi==g: h=f32(2+f32(f32(b-r)/delta))
    else: h=f32(4+f32(f32(r-g)/delta))
    h=f32(h*60)
    if h<0:h=f32(h+360)
    one=f32(1-light);up=f32(highlight/100);down=f32(shadow/100)
    upper=f32(one*up)
    lower=f32(light*down)
    if shade>pivot:
        output_light=f32(light+f32(f32(f32((shade-pivot)/(63-pivot))*one)*up))
    else:
        output_light=f32(light-f32(f32(f32(1-f32(shade/pivot))*light)*down))
    # The game's hue denominator uses (1-L) for both ranges, while its
    # low-shade lightness branch uses L. Preserve that asymmetry.
    maximum=f32(light+upper)
    span=f32(maximum-f32(light-f32(one*down)))
    hue=f32(h+f32(f32(f32(maximum-output_light)/span)*shift)) if span else h
    hue=hue%360
    q=f32(output_light*f32(1+saturation)) if output_light<=0.5 else f32(f32(output_light+saturation)-f32(output_light*saturation))
    p=f32(f32(2*output_light)-q)
    def channel(angle):
        angle=f32(angle)
        if angle<0:angle=f32(angle+360)
        if angle>=360:angle=f32(angle-360)
        if angle<60:return f32(p+f32(f32(q-p)*f32(angle/60)))
        if angle<180:return q
        if angle<240:return f32(p+f32(f32(q-p)*f32(f32(240-angle)/60)))
        return p
    rgb=[output_light]*3 if not saturation else [channel(hue+120),channel(hue),channel(hue-120)]
    red,green,blue=[int(f32(max(0,min(1,c))*255)) for c in rgb]
    return (red>>3)<<11 | (green>>2)<<5 | blue>>3


def remap(entry, colour):
    w,h,flags,format_id,raw=entry
    if not flags&0x8000: return entry
    if format_id not in (0,2,3):
        raise ValueError('paint texture colour format not verified')
    count=1024 if flags&15==0 else w*h
    if flags&15 not in (0,3,4) or len(raw)<count*2:
        raise ValueError('invalid paint pixel extent')
    mask=raw[-count:] if flags&0x4000 else bytes(count)
    if flags&0x4000 and len(raw)<count*3:
        raise ValueError('paint texture mask extent overlaps pixels')
    output=bytearray(raw)
    palette=[paint_word(i,colour) for i in range(64)]
    for i in range(count):
        if not mask[i]:
            word,=struct.unpack_from('<H',raw,i*2)
            struct.pack_into('<H',output,i*2,palette[(word>>5)&63])
    return w,h,flags,format_id,bytes(output)
