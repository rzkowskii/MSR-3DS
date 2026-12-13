"""Independent preparation of hard-model reflection normals.

Returns rewritten strip indices and vertex W/U/V normal fields. Original XYZ
positions remain unchanged. The bias is explicit; draw-time reflection mapping
and blend state are separate interfaces.
"""
import math
import struct

def f32(x):
    try:return struct.unpack('<f',struct.pack('<f',x))[0]
    except OverflowError:return math.copysign(math.inf,x)
def fma(a,b,c):return f32(a*b+c)
def dot(a,b):return f32(sum(x*y for x,y in zip(a,b)))
def unit(v):
    length=f32(math.sqrt(dot(v,v)))
    if not length:return (math.nan,)*3
    scale=f32(1/length)
    return tuple(f32(x*scale) for x in v)

def prepare(vertices,strips,centre=(0,0,0),bias=(0,0,0)):
    if not 0<len(vertices)<2048 or any(len(v)!=6 or not all(math.isfinite(x) for x in v) for v in vertices):
        raise ValueError('invalid reflection vertices')
    if len(centre)!=3 or len(bias)!=3 or not all(math.isfinite(x) for x in (*centre,*bias)):
        raise ValueError('invalid reflection centre or bias')
    vertices=[tuple(map(f32,v)) for v in vertices]
    centre=tuple(map(f32,centre));bias=tuple(map(f32,bias))
    alias=[]
    for i,v in enumerate(vertices):
        match=i
        for j in range(i):
            d=[f32(v[k]-vertices[j][k]) for k in range(3)]
            squared=fma(d[2],d[2],fma(d[0],d[0],f32(d[1]*d[1])))
            if squared<f32(0.00001):match=j;break
        alias.append(match)
    rewritten=[]
    for strip in strips:
        if len(strip)<3 or any(not 0<=i<len(vertices) for i in strip):
            raise ValueError('invalid reflection strip')
        rewritten.append(tuple(alias[i] for i in strip))
    accum=[[0.0]*3 for _ in vertices]
    for strip in rewritten:
        for j in range(len(strip)-2):
            ids=strip[j:j+3];a,b,c=[vertices[i] for i in ids]
            e=[f32(b[k]-a[k]) for k in range(3)]
            g=[f32(c[k]-a[k]) for k in range(3)]
            third=[f32(c[k]-b[k]) for k in range(3)]
            if any(dot(v,v)==0 for v in (e,g,third)):continue
            cross=[f32(f32(e[1]*g[2])-f32(e[2]*g[1])),
                   f32(f32(e[2]*g[0])-f32(e[0]*g[2])),
                   f32(f32(e[0]*g[1])-f32(e[1]*g[0]))]
            face=unit([x if j&1 else -x for x in cross])
            for i in ids:
                sign=1 if dot(accum[i],face)>f32(-0.3) else -1
                accum[i]=[f32(accum[i][k]+sign*face[k]) for k in range(3)]
    accum=[unit(v) for v in accum]
    out=[list(v) for v in vertices]
    for strip in rewritten:
        for i in strip:
            adjusted=[fma(bias[k],f32(vertices[i][k]+centre[k]),accum[i][k]) for k in range(3)]
            normal=(0.0,)*3 if dot(adjusted,adjusted)<f32(0.000001) else tuple(-x for x in unit(adjusted))
            out[i][3:6]=normal
    return out,rewritten
