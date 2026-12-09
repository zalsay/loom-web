#!/usr/bin/env python3
"""把 Microduck 的 STL 零件和 kinematics.json 打包成 web/assets/microduck/parts.{bin,json}。
用法：python3 tools/build-microduck.py /tmp/mduck web/assets/microduck
顶点按零件包围盒量化成 int16，非索引三角形；内部零件（PCB、轴承、电池等）不打包。
"""
import json, os, struct, sys

src, out = sys.argv[1], sys.argv[2]
SKIP = {
    'seeed_bearing__configuration__22x16x4.stl', 'seeed_bearing__configuration_default.stl',
    'banana_pcb_locker.stl', 'power_support.stl', 'np_f970.stl', 'motor_support.stl',
    'elec_rpi_robot_hat_pcb.stl', 'pcb__raspberry_pi_zero_2_w.stl', 'speaker.stl', 'bearing_roll.stl',
}
k = json.load(open(os.path.join(src, 'kinematics.json')))

def mesh_path(m):
    for p in (os.path.join(src, 'meshes', m), os.path.join(src, m)):
        if os.path.exists(p):
            return p
    return None

CELLS = int(os.environ.get('MDUCK_CELLS', '40'))

def simplify(vs):
    """顶点聚类精简：同一网格单元内的顶点合并为平均位置，丢弃退化三角形。"""
    mn = [min(vs[j::3]) for j in range(3)]
    ext = max(max(vs[j::3]) - mn[j] for j in range(3)) or 1e-6
    cell = ext / CELLS
    keys, acc = [], {}
    for i in range(0, len(vs), 3):
        key = tuple(int((vs[i + j] - mn[j]) / cell) for j in range(3))
        keys.append(key)
        a = acc.setdefault(key, [0.0, 0.0, 0.0, 0])
        a[0] += vs[i]; a[1] += vs[i + 1]; a[2] += vs[i + 2]; a[3] += 1
    rep = {k: (a[0] / a[3], a[1] / a[3], a[2] / a[3]) for k, a in acc.items()}
    out, seen = [], set()
    for t in range(0, len(keys), 3):
        a, b, c = keys[t:t + 3]
        if a == b or b == c or a == c:
            continue
        tri = tuple(sorted((a, b, c)))
        if tri in seen:
            continue
        seen.add(tri)
        for k in (a, b, c):
            out.extend(rep[k])
    return out or vs

used = sorted({g['mesh'] for b in k['bodies'] for g in b['geoms'] if g['mesh'] not in SKIP and mesh_path(g['mesh'])})
blob = bytearray()
meshes = {}
for m in used:
    d = open(mesh_path(m), 'rb').read()
    n = struct.unpack('<I', d[80:84])[0]
    vs = []
    for i in range(n):
        o = 84 + i * 50 + 12
        vs.extend(struct.unpack('<9f', d[o:o + 36]))
    vs = simplify(vs)
    mn = [min(vs[j::3]) for j in range(3)]
    size = [(max(vs[j::3]) - mn[j]) or 1e-6 for j in range(3)]
    q = [max(-32768, min(32767, round((v - mn[i % 3]) / size[i % 3] * 65535) - 32768)) for i, v in enumerate(vs)]
    meshes[m] = {'offset': len(blob), 'count': len(q), 'min': mn, 'size': size}
    blob += struct.pack('<%dh' % len(q), *q)

bodies = []
for b in k['bodies']:
    bodies.append({
        'name': b['name'], 'parent': b['parent'], 'pos': b['pos'], 'quat': b['quat'],
        'joint': (b.get('joint') or {}).get('name'),
        'geoms': [{'mesh': g['mesh'], 'pos': g['pos'], 'quat': g['quat']} for g in b['geoms'] if g['mesh'] in meshes],
    })

os.makedirs(out, exist_ok=True)
open(os.path.join(out, 'parts.bin'), 'wb').write(blob)
json.dump({'source': 'Microduck (Pollen Robotics) via IronSpiderMan/MicroDuckModels', 'meshes': meshes, 'bodies': bodies},
          open(os.path.join(out, 'parts.json'), 'w'), separators=(',', ':'))
missing = sorted({g['mesh'] for b in k['bodies'] for g in b['geoms'] if g['mesh'] not in SKIP and not mesh_path(g['mesh'])})
print('meshes', len(meshes), 'tris', sum(v['count'] for v in meshes.values()) // 9, 'bytes', len(blob), 'missing', missing)
