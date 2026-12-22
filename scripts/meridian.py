"""Generate Arcglass's original orbital observatory. Python standard library only."""
import json
import struct
from math import sin, cos, pi
from pathlib import Path

blob = bytearray()
scene = dict(asset=dict(version="2.0"), scene=0, scenes=[dict(nodes=[])],
             nodes=[], meshes=[], accessors=[], bufferViews=[], materials=[])
for color, metal, rough, glow in [
    ([.82,.81,.76],.32,.32,0), ([.07,.095,.135],.85,.29,0),
    ([1,.31,.06],.34,.26,0), ([.19,.88,1],.2,.19,2),
    ([.014,.042,.084],.6,.12,0), ([1,.49,.09],.4,.28,2)]:
    scene["materials"].append(dict(pbrMetallicRoughness=dict(
        baseColorFactor=color+[1], metallicFactor=metal, roughnessFactor=rough),
        emissiveFactor=[min(1,x*glow) for x in color]))

def part(name, mat, center, profile, axis=0, segments=64):
    start=len(blob)
    points=[]
    for (r,y),(s,z) in zip(profile,profile[1:]):
        length=((z-y)**2+(r-s)**2)**.5
        for j in range(segments):
            for k,v in [(0,0),(0,1),(1,1),(0,0),(1,1),(1,0)]:
                a=(j+k)*2*pi/segments
                radius,height=(r,y) if not v else (s,z)
                p=[radius*cos(a),height,radius*sin(a)]
                n=[cos(a)*(z-y)/length,(r-s)/length,sin(a)*(z-y)/length]
                if axis:
                    for q in (p,n):
                        q[1],q[2]=q[1]*cos(axis)-q[2]*sin(axis),q[1]*sin(axis)+q[2]*cos(axis)
                points.append(p)
                blob.extend(struct.pack('<6f',*p,*n))
    i=len(scene['meshes'])
    scene['bufferViews'].append(dict(buffer=0,byteOffset=start,byteLength=len(blob)-start,byteStride=24))
    for offset in [0,12]:
        attr=dict(bufferView=i,byteOffset=offset,componentType=5126,count=len(points),type='VEC3')
        if not offset:
            attr.update(min=list(map(min,zip(*points))),max=list(map(max,zip(*points))))
        scene['accessors'].append(attr)
    scene['meshes'].append(dict(primitives=[dict(attributes=dict(POSITION=i*2,NORMAL=i*2+1),material=mat)]))
    if name in ('Guide light','Azimuth hoop','Deck inlay','Fork','Collar','Retention ring'):
        name+=f' {1+sum(n["name"].startswith(name) for n in scene["nodes"]):02d}'
    scene['nodes'].append(dict(name=name,mesh=i,translation=center))
    scene['scenes'][0]['nodes'].append(i)

def disk(name,mat,c,r,h,axis=0):
    part(name,mat,c,[(0,-h),(r*.94,-h),(r,-h*.7),(r,h*.7),(r*.94,h),(0,h)],axis)

disk('Dock',1,[0,-.8,0],3.7,.28)
disk('Deck',0,[0,-.51,0],3.45,.05)
for radius,mat in [(3.62,3),(3.1,1),(2.93,2),(2.38,1),(1.83,1)]:
    part('Deck inlay',mat,[0,-.45,0],[(radius+.025,0),(radius,0)])
disk('Bearing',1,[0,-.17,0],1.22,.31)
disk('Power bus',3,[0,.14,0],1.09,.043)
disk('Rotator',0,[0,.30,0],1,.13)
for x in [-.84,.84]:
    disk('Fork',0,[x,1.04,0],.238,.8)
    disk('Collar',2,[x,1.52,0],.245,.085)
tilt=1.28
def optics(name,m,r,z,h):
    disk(name,m,[0,1.82+z*cos(tilt),z*sin(tilt)],r,h,tilt)
optics('Primary barrel',0,.78,0,1.28)
for z in [-1.12,-.91,.54,.79,1.17]:
    optics('Retention ring',1,.81,z,.055)
optics('Copper bezel',2,.83,1.29,.095)
optics('Optical baffle',1,.735,1.38,.05)
optics('Front lens',4,.62,1.43,.04)
optics('Lens rim',3,.655,1.435,.012)
for j in range(12):
    a=j*pi/6
    disk('Guide light',5,[3.25*cos(a),-.42,3.25*sin(a)],.065,.044)
for j in range(3):
    radius=2.15+j*.25
    part('Azimuth hoop', [2,1,3][j],[0,1.76,-1.47],[(radius-.035,-.04),(radius,-.04),(radius,.04),(radius-.035,.04),(radius-.035,-.04)],pi/2,120)
import sys
showcase='--showcase' in sys.argv
if showcase:
    scene["materials"][0]["pbrMetallicRoughness"].update(baseColorFactor=[.075,.104,.15,1],metallicFactor=.78)
    scene["materials"][2]["pbrMetallicRoughness"].update(baseColorFactor=[.97,.45,.12,1],metallicFactor=.86)
    for i in range(48):
        a=i*pi/24
        x,z=3.53*cos(a),3.53*sin(a)
        part(f'Fin {i:02}',2 if i%4==0 else 1,[x,-.55,z],[(.063,-.33),(.063,.13),(.035,.17),(0,.17)],0,8)
    for i in range(16):
        a=i*pi/8
        x,z=2.7*cos(a),2.7*sin(a)
        for k,r in enumerate([.17,.12,.08]):
            part(f'Relay {i:02}.{k}',[1,2,3][k],[x,-.43+k*.13,z],[(r,-.06),(r,.06),(0,.06)],0,12)
    for i in range(3):
        r=2.9+.15*i
        part(f'Tracker {i}',[2,3,1][i],[0,1.76,-1.47],[(r-.012,-.02),(r,.02),(r-.012,.02)],pi/2,120)
    for i in range(72):
        a=i*pi/36
        part(f'Encoder {i:02}',5 if i%6==0 else 2,[2.78*cos(a),1.76+2.78*sin(a),-1.47],[(.025,-.03),(.025,.03),(0,.03)],pi/2,8)
groups={}
for i,node in enumerate(scene['nodes']):
    key='01   Platform' if i<10 else '02   Optical assembly' if i<24 else '03   Guide lights' if i<36 else '04   Azimuth rings'
    if i>=39:key='05   Cooling' if i<87 else '06   Relays' if i<135 else '07   Tracking'
    groups.setdefault(key,[]).append(i)
scene['scenes'][0]['nodes']=[]
for key,children in groups.items():
    scene['scenes'][0]['nodes'].append(len(scene['nodes']))
    scene['nodes'].append(dict(name=key,children=children))
scene['buffers']=[dict(byteLength=len(blob))]
data=json.dumps(scene,separators=(',',':')).encode()
data+=b' '*(-len(data)%4)
out=struct.pack('<4sIIII',b'glTF',2,28+len(data)+len(blob),len(data),0x4E4F534A)
Path('editor/studio/Solstice.glb' if showcase else 'editor/studio/Meridian.glb').write_bytes(out+data+struct.pack('<II',len(blob),0x004E4942)+blob)
