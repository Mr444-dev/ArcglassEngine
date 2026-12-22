"""Original two-joint actuator for Studio's animation and blending checks."""
from pathlib import Path
from math import sin, cos, pi
import struct
import json

blob = bytearray()
views, accessors, primitives = [], [], []


def add(data, shape, byte=False):
    offset = len(blob)
    for row in data:
        blob.extend(struct.pack("<" + ("B" if byte else "f") * len(row), *row))
    views.append(dict(buffer=0, byteOffset=offset, byteLength=len(blob)-offset))
    index = len(accessors)
    accessors.append(dict(bufferView=index, type=shape, count=len(data),
                          componentType=5121 if byte else 5126,
                          min=list(map(min, zip(*data))), max=list(map(max, zip(*data)))))
    return index


for metal in range(3):
    positions, normals, weights = [], [], []
    for step in range(40):
        if (2 if step % 5 == 0 else step % 2) != metal:
            continue
        for i in range(24):
            for a, b in [(0,0),(0,1),(1,1),(0,0),(1,1),(1,0)]:
                y = (step + b) / 10 - 2
                t = (i+a) * pi / 12
                r = .36 + .05 * cos(y * pi * 10)
                positions.append((r*cos(t), y, r*sin(t)))
                normals.append((cos(t), 0, sin(t)))
                w = min(1, max(0, .5+y*.55))
                weights.append((1-w,w,0,0))
    primitives.append(dict(material=metal, attributes=dict(
        POSITION=add(positions,"VEC3"), NORMAL=add(normals,"VEC3"),
        JOINTS_0=add([(0,1,0,0)]*len(positions),"VEC4",True), WEIGHTS_0=add(weights,"VEC4"))))

times = add([(0,),(.5,),(1,),(1.5,),(2,)],"SCALAR")
clips = []
for axis in [0,2]:
    rotations = []
    for angle in [0,.62,0,-.62,0]:
        q = [0,0,0,cos(angle)]
        q[axis] = sin(angle)
        rotations.append(q)
    clips.append(dict(samplers=[dict(input=times,output=add(rotations,"VEC4"))],
                      channels=[dict(sampler=0,target=dict(node=2,path="rotation"))]))
scene = dict(asset=dict(version="2.0"), scene=0, scenes=[dict(nodes=[0,1])],
             nodes=[dict(name="Flex", mesh=0,skin=0),dict(children=[2]),dict(name="Joint")],
             meshes=[dict(primitives=primitives)], skins=[dict(joints=[1,2],skeleton=1)],
             buffers=[dict(byteLength=len(blob))], bufferViews=views, accessors=accessors,
             materials=[dict(pbrMetallicRoughness=dict(baseColorFactor=c+[1],metallicFactor=.55,roughnessFactor=.3))
                        for c in [[.1,.18,.23],[.69,.75,.81],[1,.27,.03]]], animations=clips)
data=json.dumps(scene,separators=(',',':')).encode()
data+=b' '*(-len(data)%4)
out=struct.pack('<4sIIII',b'glTF',2,28+len(data)+len(blob),len(data),0x4E4F534A)
Path('editor/studio/Flex.glb').write_bytes(out+data+struct.pack('<II',len(blob),0x004E4942)+blob)
