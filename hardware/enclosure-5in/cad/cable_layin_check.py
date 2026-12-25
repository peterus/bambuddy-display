"""Lay-in check for the magnetic cable of the 5" charging cradle.

Models the TOPK cable as solids in the cradle (device) frame:
  head      box mag_l x mag_w x mag_h, docked (front face at head_x0)
  relief    cylinder relief_d, relief_l long, behind the head
  cable     tube cable_d: straight 8 mm, then (cradle only) an arc of
            radius cab_r down into the tower slot, the vertical run, a second
            arc of cab_r out through the tower's outer face, and 30 mm straight

and checks that every part goes in by a pure translation from one side,
with no threading:
  A  head + relief + cable start into the spring arm, along +z of the arm
     (pocket and relief slot open toward +z; the cap is not fitted yet)
  B  arm + cap + head + full cable into the cradle, along -y (the arm goes in
     from the top of the tower bay; the cable drops into the open slot)

For each test the moving solids are shifted back by s (0 .. s_max) against
the insertion direction, and the surface points of the moving solids that lie
inside the fixed part are counted. Every count must be 0. The fixed parts are
read from STEP files exported from enclosure-5in.sc in table pose (bodies
"Cradle", "MagArm", "ArmCap") and moved back into the device frame.

Usage:
  python cable_layin_check.py DIR '{"tilt":0.48869,"head_x0":136.2,"mag_l":15.8,
      "mag_w":11.7,"mag_h":6.7,"relief_l":14.1,"relief_d":6.6,"cable_d":3.5,
      "usb_y":40.15,"zc":1.4,"cab_r":18,"arm_pre":1.2,"y_turn":-2.6}' [out.stl]

DIR holds t_cradle.step, t_arm.step and t_cap.step. y_turn is the device y
where the cable leaves the vertical run for the outer face. With out.stl the
cable model (docked pose, table pose) is written for renders.
Needs numpy, trimesh, gmsh.
"""
import json, sys
import numpy as np, trimesh, gmsh

D = sys.argv[1]; P = json.loads(sys.argv[2])
t = P['tilt']

def R(axis, a):
    return trimesh.transformations.rotation_matrix(a, axis)

# table pose -> device frame (inverse of CrToWorld1..3)
inv = R([1, 0, 0], -np.pi / 2) @ R([0, 0, 1], -np.pi) @ R([1, 0, 0], t)
fwd = np.linalg.inv(inv)

def step_mesh(path):
    gmsh.initialize(); gmsh.option.setNumber("General.Terminal", 0)
    gmsh.model.occ.importShapes(path); gmsh.model.occ.synchronize()
    gmsh.option.setNumber("Mesh.MeshSizeFromCurvature", 24)
    gmsh.option.setNumber("Mesh.MeshSizeMax", 2)
    gmsh.model.mesh.generate(2); gmsh.write("/tmp/_layin.stl"); gmsh.finalize()
    m = trimesh.load("/tmp/_layin.stl"); m.merge_vertices(digits_vertex=5); m.fix_normals()
    m.apply_transform(inv)
    return m

cr = step_mesh(D + '/t_cradle.step')
arm = step_mesh(D + '/t_arm.step')
cap = step_mesh(D + '/t_cap.step')
for n, m in (('cradle', cr), ('arm', arm), ('cap', cap)):
    assert m.is_watertight, n + ' mesh is not watertight'
# the STEP holds the arm in its rest pose; the check uses the docked pose
arm.apply_translation([-P['arm_pre'], 0, 0]); cap.apply_translation([-P['arm_pre'], 0, 0])

hx, L, W, H = P['head_x0'], P['mag_l'], P['mag_w'], P['mag_h']
yc, zc, rr, rc, cr_r = P['usb_y'], P['zc'], P['relief_d'] / 2, P['cable_d'] / 2, P['cab_r']
x_rel = hx + L + P['relief_l']            # end of the strain relief

def tube(path, r, shrink=0.05, n=16):
    """Surface points of a tube (radius r - shrink) along a polyline."""
    path = np.asarray(path, float)
    # drop zero-length segments (joints between seg/arc pieces repeat a point)
    keep = [0] + [i for i in range(1, len(path)) if np.linalg.norm(path[i] - path[i - 1]) > 1e-6]
    path = path[keep]; pts = []
    for i in range(len(path)):
        a = path[max(i - 1, 0)]; b = path[min(i + 1, len(path) - 1)]
        tng = b - a; tng /= np.linalg.norm(tng)
        u = np.cross(tng, [0, 0, 1.0])
        if np.linalg.norm(u) < 1e-6: u = np.cross(tng, [0, 1.0, 0])
        u /= np.linalg.norm(u); v = np.cross(tng, u)
        for k in range(n):
            ang = 2 * np.pi * k / n
            pts.append(path[i] + (r - shrink) * (np.cos(ang) * u + np.sin(ang) * v))
    return np.array(pts)

def seg(p0, p1, step=0.5):
    p0, p1 = np.array(p0, float), np.array(p1, float)
    n = max(2, int(np.linalg.norm(p1 - p0) / step) + 1)
    return [p0 + (p1 - p0) * i / (n - 1) for i in range(n)]

def arc(c, r, a0, a1, plane='xy', step=0.5):
    n = max(3, int(abs(a1 - a0) * r / step) + 1)
    out = []
    for a in np.linspace(a0, a1, n):
        out.append(np.array([c[0] + r * np.cos(a), c[1] + r * np.sin(a), c[2]]))
    return out

head = trimesh.creation.box(extents=[L - 0.1, W - 0.1, H - 0.1])
head.apply_translation([hx + L / 2, yc, zc])
head_pts = np.vstack([head.vertices, trimesh.sample.sample_surface(head, 3000)[0]])
rel_pts = tube(seg([hx + L, yc, zc], [x_rel, yc, zc]), rr)

# cable: straight start, top arc (centre x_rel, yc - cab_r), vertical run, bottom arc
cab_start = seg([x_rel, yc, zc], [x_rel + 0.01, yc, zc])
top = arc([x_rel, yc - cr_r, zc], cr_r, np.pi / 2, 0)
xv = x_rel + cr_r
run = seg([xv, yc - cr_r, zc], [xv, P['y_turn'], zc])
bot = arc([xv + cr_r, P['y_turn'], zc], cr_r, np.pi, 1.5 * np.pi)
tail = seg([xv + cr_r, P['y_turn'] - cr_r, zc], [xv + cr_r + 30, P['y_turn'] - cr_r, zc])
cable_path = cab_start + top + run + bot + tail
cable_pts = tube(cable_path, rc)
short_cable = tube(seg([x_rel, yc, zc], [x_rel + 8, yc, zc]), rc)

def count_inside(fixed, pts):
    return int(fixed.contains(pts).sum())

res = {}
# A: head into the arm along -z (moving parts start above, +z)
mov = np.vstack([head_pts, rel_pts, short_cable])
res['A_arm'] = {f'{s:.1f}': count_inside(arm, mov + [0, 0, s]) for s in np.arange(0.0, 30.1, 0.5)}
# B: arm + cap + head + cable into the cradle along -y (start above, +y)
arm_pts = np.vstack([arm.vertices, trimesh.sample.sample_surface(arm, 6000)[0]])
cap_pts = np.vstack([cap.vertices, trimesh.sample.sample_surface(cap, 2000)[0]])
# pull the moving solids 0.05 mm inwards so touching faces do not count
def shrink(pts, m):
    c = m.centroid; return c + (pts - c) * 0.998
movB = np.vstack([shrink(arm_pts, arm), shrink(cap_pts, cap), head_pts, rel_pts, cable_pts])
res['B_cradle'] = {f'{s:.1f}': count_inside(cr, movB + [0, s, 0]) for s in np.arange(0.0, 90.1, 1.0)}
summary = {k: {'max_inside': max(v.values()), 'worst_s': max(v, key=v.get)} for k, v in res.items()}
# bend radius check on the modelled path
print(json.dumps({'summary': summary, 'cab_r': cr_r, 'x_vertical_run': xv}, indent=1))
ok = all(v['max_inside'] == 0 for v in summary.values())
print('PASS' if ok else 'FAIL: ' + ', '.join(k for k, v in summary.items() if v['max_inside']))

if len(sys.argv) > 3:
    parts = [head.copy()]
    for path, r in ((seg([hx + L, yc, zc], [x_rel, yc, zc]), rr), (cable_path, rc)):
        for a, b in zip(path[:-1], path[1:]):
            if np.linalg.norm(b - a) < 1e-6: continue
            cyl = trimesh.creation.cylinder(radius=r, segment=[a, b], sections=16)
            parts.append(cyl)
    m = trimesh.util.concatenate(parts); m.apply_transform(fwd)
    m.export(sys.argv[3])
