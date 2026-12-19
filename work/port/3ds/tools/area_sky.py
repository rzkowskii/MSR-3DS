"""Export the owner's named Sky model and selected COMMON.GHD sky textures."""
import argparse
import re
import struct
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parent))
from area_to_msh import city_nodes,triangles,write_msh
import area_textures
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'scripts'))
import pica_tex

def chunks(data, root=20):
    if root == 20 and (len(data)<20 or struct.unpack_from('<I',data)[0]!=0x10001):
        raise ValueError('invalid chunk-tree header')
    seen=set()
    def visit(off,limit,depth):
        while True:
            if depth>128 or off in seen or off<root or off+8>limit:
                raise ValueError('invalid chunk link or depth')
            seen.add(off)
            flags,nxt=struct.unpack_from('<II',data,off)
            end=off+nxt if nxt else limit
            if not off+8<=end<=limit:raise ValueError('invalid chunk extent')
            yield off,(flags>>8)&65535,end
            if flags&0x80000000:
                if flags&0x40000000:
                    if off+12>end:raise ValueError('truncated child offset')
                    child=off+12+struct.unpack_from('<I',data,off+8)[0]
                else:child=off+8
                yield from visit(child,end,depth+1)
            if not nxt:break
            off=end
    yield from visit(root,len(data),0)

def named(data,kind,name):
    matches=[(off,end) for off,t,end in chunks(data) if t==kind and off+40<=end
             and data[off+8:off+40].split(b'\0')[0]==name.encode('ascii')]
    if len(matches)!=1:raise ValueError('expected exactly one named '+name+' chunk')
    return matches[0]

def texture_packet(data,name):
    off,end=named(data,0x13,name)
    return data[off+40:end]

def normalize(packet):
    """The pixels as the PowerVR samples them: ordinary twiddled VQ, bytes as in the file.

    The named-texture reader swaps codebook words 1 and 2 (0x8c0d2c8a) and the VQ upload 0x8c02bca8 swaps
    them back. For a sky: video memory of two archived
    retail race states holds Sky112 byte for byte as in COMMON.GHD (7 Dec 2026). Applying one swap here
    transposed every 2x2 texel block."""
    if len(packet)<20:raise ValueError('truncated sky texture header')
    flags,x,y,w,h=struct.unpack_from('<5I',packet)
    if (flags,x,y,w,h)!=(0x20000001,0,0,256,256) or len(packet)!=20+2048+w*h//4:
        raise ValueError('unsupported sky texture packet')
    return bytes(packet[20:])

def write_texture(common, selection, output):
    if re.fullmatch(r'Sky[1-3][1-4][1-3]', selection) is None:
        raise ValueError(f'invalid sky selection {selection!r}')
    w, h, rgba = area_textures.decode((256, 256, 0, 0, normalize(texture_packet(common, selection))))
    _, _, payload = pica_tex.encode('rgb565', w, h, rgba, premul=False)
    pica_tex.write_tex(output, 'rgb565', w, h, payload)


def export(area,common,pack,selection='Sky221',extra_textures=(),variants_city=None):
    off,end=named(area,0x1f,'Sky')
    if off+72>end:raise ValueError('truncated Sky model')
    nodes=city_nodes(area[:end],off+72)
    if any(s.material!=0 for _,_,_,ss in nodes for s in ss):
        raise ValueError('unknown Sky model material mapping')
    tris=list(triangles(nodes,2000))
    (pack/'models').mkdir(parents=True,exist_ok=True)
    (pack/'textures').mkdir(exist_ok=True)
    write_msh(pack/'models/stjames_sky.msh',tris,diagnostic_lighting=False,unindexed=True)
    write_texture(common, selection, pack/'textures/stjames_sky.tex')
    for name in extra_textures:
        write_texture(common, name, pack/'textures'/f'{name}.tex')
    (pack/'sky_selection.txt').write_text('MSRSKY1\n'+selection+'\n', encoding='utf-8', newline='\n')
    if variants_city is not None:
        # optional runtime choice (citytimeSkyChoice, lane 2.4): textures/sky_<SkyCPV>.tex, C = city index + 1
        n=0
        for ph in '1234':
            for v in '123':
                name='Sky%d%s%s'%(variants_city+1,ph,v)
                write_texture(common,name,pack/('textures/sky_%s.tex'%name));n+=1
        print('runtime sky variants for city index %d: %d textures'%(variants_city,n))
    print('source Sky: %d triangles; explicit texture %s'%(len(tris),selection))

# City digit of the sky name (0x8c076a20: city index + 1; San Francisco, London, Tokyo).
SKY_CITY={'FISHERMANS':1,'FINANCIAL':1,'PACIFIC':1,'STJAMES':2,'TRAFALGAR':2,'WESTMINSTER':2,
          'ASAKUSA':3,'SHIBUYA':3,'SHINJUKU':3}


def circuit_sky_names(circuit,phases):
    """Every sky the original can choose for this circuit's city in these phases (1 dawn, 2 day, 3 dusk,
    4 night). All three variants: clear weather draws one of three, fog or rain one of the last two."""
    area=circuit.split(' ',1)[0]
    if area not in SKY_CITY:raise ValueError('unknown area in circuit %r'%circuit)
    return ['Sky%d%d%d'%(SKY_CITY[area],phase,variant) for phase in phases for variant in (1,2,3)]


def scene_folders(pack):
    """(folder, circuit, scene) for every race scene under a pack: the folder itself and every sub-pack
    with its own manifest.txt (circuits/, vehicles/, night/). A manifest without scene_variant is a day pack."""
    for manifest in sorted(Path(pack).rglob('manifest.txt')):
        rows=manifest.read_text(encoding='utf-8').splitlines()
        if not rows or rows[0]!='MSR3':continue
        fields=dict(row.split('=',1) for row in rows[1:] if '=' in row and not row.startswith('#'))
        if fields.get('circuit_id') and fields.get('sky'):
            yield manifest.parent,fields['circuit_id'],fields.get('scene_variant','day')


def export_variants(common,pack,all_phases=False):
    """Build the sky textures, horizons and start gates for each scene. A day scene
    gets dawn, day and dusk; a night scene gets night: the original picks the geometry and the sky from
    the same clock, so it never shows a night sky over the day city."""
    folders=list(scene_folders(pack))
    if not folders:raise ValueError('no race scene manifest under %s'%pack)
    done={}
    for folder,circuit,scene in folders:
        phases=(1,2,3,4) if all_phases else (4,) if scene=='night' else (1,2,3)
        names=circuit_sky_names(circuit,phases)
        (folder/'textures').mkdir(exist_ok=True)
        for name in names:
            output=folder/'textures'/('sky_%s.tex'%name)
            if name in done:output.write_bytes(done[name])
            else:
                write_texture(common,name,output)
                done[name]=output.read_bytes()
        print('%s %s: %d sky textures in %s'%(circuit,scene,len(names),folder/'textures'))
    print('%d scene folders, %d distinct skies. Stamp the pack again (pack_all.py stamp).'%(len(folders),len(done)))


def main(argv):
    if '--circuit-variants' in argv:
        ap=argparse.ArgumentParser(description=export_variants.__doc__)
        ap.add_argument('--circuit-variants',action='store_true',required=True)
        ap.add_argument('common',type=Path);ap.add_argument('pack',type=Path)
        ap.add_argument('--all-phases',action='store_true',help='write all four phases into every scene folder')
        args=ap.parse_args(argv)
        import district_models
        export_variants(args.common.read_bytes(),args.pack,args.all_phases)
        district_models.build(scene_folders(args.pack), args.common.parent.parent / "AREAS")
        return
    ap=argparse.ArgumentParser(description=__doc__,
        epilog='Every sky of every circuit in a built pack: area_sky.py --circuit-variants COMMON.GHD PACK')
    ap.add_argument('area',type=Path);ap.add_argument('common',type=Path);ap.add_argument('pack',type=Path)
    ap.add_argument('--texture',default='Sky221',help='explicit named sky: London daytime variant 1 by default')
    ap.add_argument('--extra-texture', action='append', default=[], help='also export this sky to its own named texture file')
    ap.add_argument('--variants-city',type=int,choices=(0,1,2),help='also write all 12 Sky<city+1><phase><variant> textures for this city index (0 San Francisco, 1 London, 2 Tokyo)')
    args=ap.parse_args(argv);export(args.area.read_bytes(),args.common.read_bytes(),args.pack,args.texture,args.extra_texture,args.variants_city)

if __name__=='__main__':main(sys.argv[1:])
