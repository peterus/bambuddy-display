"""Lay-in check for the magnetic cable of the 5" charging cradle.

The TOPK cable is finished: magnetic head on one end, USB-A plug on the
other. It must be laid in from one side along its whole path and never be
threaded through a hole, tunnel or ring. This script checks that in the
model, with the cable as solids in the cradle (device) frame:

  head     box mag_l x mag_w x mag_h, front face at head_x0
  relief   cylinder relief_d, relief_l long, behind the head
  cable    tube cable_d: an arc of radius cab_r from the end of the relief
           down into the tower's cable slot, the run down the slot, a second
           arc of cab_r out of the tower's outer face, and 30 mm on the table

Tests (each prints PASS, FAIL or SKIP; the exit code is 1 if one fails, or if
one is skipped without --allow-missing):

  A_head_into_arm   head + relief + cable start go into the spring arm by a
                    pure translation along -z (the pocket is open toward +z);
                    nothing of them may be inside the arm on the way in.
  A_cap_on_arm      the head cap goes on along -z: it must not run into the
                    arm, and its two ribs must overlap the head and the strain
                    relief by the amount they were designed for (PRESS_*).
  B_arm_into_cradle arm + cap + head + the whole cable go into the cradle by a
                    pure translation along -y (down from the top of the tower
                    bay); the cable drops into the open slot. Run with the
                    arm in its docked pose and in its rest pose (what it is
                    when you assemble it: no device in the cradle). The heads
                    of the cap screws (CAP_HEAD_*) are part of the moving set.
  B_arm_travel      with the arm bent from its docked pose to the largest
                    deflection of the insertion sweep (ARM_TRAVEL), the carrier,
                    the cap, the head and the strain relief stay clear of the
                    tower. (The cable behind them flexes; it is not checked.)
  B_cable_bends     both bends (cab_r) fit between the head axis and the table
                    with a straight run between them, and the clamp sits on
                    that straight run.
  C_clamp           the clamp goes onto the outer face along -x without
                    running into the cradle, and the gap between its rib and
                    the bottom of the slot takes the cable (not crushed).

Points of moving solids are pulled 0.05 mm inwards along their surface
normals, so faces that only touch do not count. The rib press is measured on
the true surfaces, with the head centred in its pocket.

Dimensions are read from the SolidCraft model (enclosure-5in.sc, its user
parameters), except for the constants below and the cap screw positions; `--set name=value` overrides one (for models that lack a
parameter, e.g. the old cradle for the self-test). The bodies come from
STEP files exported from that model in TABLE pose (after CrToWorld1..3):

  STEPDIR/t_cradle.step  body "Cradle"
  STEPDIR/t_arm.step     body "MagArm" (not the print copy "MagArm (2)")
  STEPDIR/t_cap.step     body "ArmCap"      (only optional with --allow-missing)
  STEPDIR/t_clamp.step   body "CableClamp"  (only optional with --allow-missing)

Usage:
  python cable_layin_check.py enclosure-5in.sc STEPDIR [--set k=v ...]
                              [--allow-missing]
                              [--cable-stl out.stl]

--cable-stl writes the modelled cable (docked pose, table frame) for
renders. Needs numpy, scipy, trimesh, rtree, gmsh and embreex. embreex (Embree
for trimesh) is required: without it trimesh needs about 1 MB of memory per
query point on the cradle mesh, tens of GB for this check. The script refuses
to start then.
"""
import argparse, ast, json, math, operator, os, re, sys, tempfile, zipfile
import numpy as np, trimesh, gmsh

SHRINK = 0.05        # mm, moving points pulled inwards
CONTACT = 0.01       # mm, depth up to which a point counts as touching only

# Designed overlap of the cap ribs, from the features in enclosure-5in.sc:
#   CapHeadRib    starts at zc + mag_h/2 - 0.1 mm     (rigid head: light contact)
#   CapReliefRib  starts at zc + relief_d/2 - 0.3 mm  (soft strain relief: clamped)
# Fixed numbers on purpose, not read from the model: a changed rib fails here.
PRESS_HEAD = 0.1     # mm
PRESS_RELIEF = 0.3   # mm
PRESS_TOL = 0.05     # mm, meshing tolerance
CAP_HEAD_D, CAP_HEAD_H = 3.8, 1.5   # mm, largest M2 cap screw head allowed
ARM_TRAVEL = 4.3     # mm out of the rest pose, from flexarm_sweep.py (4.22 mm)


# ---------------------------------------------------------------- parameters
FUNCS = {'sin': math.sin, 'cos': math.cos, 'tan': math.tan, 'sqrt': math.sqrt,
         'atan': math.atan, 'atan2': math.atan2, 'min': min, 'max': max, 'abs': abs}
BINOPS = {ast.Add: operator.add, ast.Sub: operator.sub,
          ast.Mult: operator.mul, ast.Div: operator.truediv}


def arith(expr, names):
    """Value of an arithmetic expression. Numbers, known names, + - * / and the
    functions in FUNCS only: a model file must not be able to run code.
    Raises NameError for a parameter that is not known (yet)."""
    def ev(n):
        if isinstance(n, ast.Constant) and type(n.value) in (int, float):
            return float(n.value)
        if isinstance(n, ast.Name):
            if n.id not in names:
                raise NameError(n.id)
            return names[n.id]
        if isinstance(n, ast.BinOp) and type(n.op) in BINOPS:
            return BINOPS[type(n.op)](ev(n.left), ev(n.right))
        if isinstance(n, ast.UnaryOp) and isinstance(n.op, (ast.UAdd, ast.USub)):
            return -ev(n.operand) if isinstance(n.op, ast.USub) else ev(n.operand)
        if isinstance(n, ast.Call) and isinstance(n.func, ast.Name) \
                and n.func.id in FUNCS and not n.keywords:
            return float(FUNCS[n.func.id](*map(ev, n.args)))
        raise SystemExit(f'unsupported expression in the model: {expr!r}')
    try:
        tree = ast.parse(expr.strip(), mode='eval')
    except SyntaxError:
        raise SystemExit(f'cannot read the expression {expr!r}')
    return ev(tree.body)


def model_params(sc_path, overrides):
    """Evaluate the user parameters of a .sc file (mm, angles in radians)."""
    with zipfile.ZipFile(sc_path) as z:
        doc = json.loads(z.read('document.json'))
    exprs = {p['name']: p['expr'] for p in doc['params']}
    for k, v in overrides.items():
        print(f'SET   {k} = {v}' + ('' if k in exprs else '  (NOTE: not a parameter of this model)'))
        exprs[k] = v
    vals, todo = {}, dict(exprs)
    while todo:
        done = []
        for k, e in todo.items():
            py = re.sub(r'([0-9.]+)\s*deg\b', r'(\1*pi/180)', str(e))
            py = re.sub(r'(?<![A-Za-z_])mm\b', '', py)
            try:
                vals[k] = arith(py, {'pi': math.pi, **vals})
                done.append(k)
            except NameError:
                pass
        if not done:
            raise SystemExit('cannot evaluate parameters: ' + ', '.join(todo))
        for k in done:
            del todo[k]
    return vals


# -------------------------------------------------------------------- meshes
def rot(axis, a):
    return trimesh.transformations.rotation_matrix(a, axis)


def step_mesh(path, inv):
    gmsh.initialize()
    gmsh.option.setNumber('General.Terminal', 0)
    gmsh.model.occ.importShapes(path)
    gmsh.model.occ.synchronize()
    gmsh.option.setNumber('Mesh.MeshSizeFromCurvature', 24)
    gmsh.option.setNumber('Mesh.MeshSizeMax', 2)
    gmsh.model.mesh.generate(2)
    tmp = os.path.join(tempfile.mkdtemp(), 'm.stl')
    gmsh.write(tmp)
    gmsh.finalize()
    m = trimesh.load(tmp)
    m.merge_vertices(digits_vertex=5)
    m.fix_normals()
    if not m.is_watertight:
        raise SystemExit(path + ': mesh is not watertight')
    m.apply_transform(inv)
    return m


def inside(m, pts):
    """Which points are inside the mesh by more than CONTACT mm. A point on a
    side face right at an edge is pulled sideways only (SHRINK), so where two
    parts rest on each other it can lie a micrometre inside. With many hits it
    is no mere contact, and all of them count."""
    res = m.contains(pts)
    hit = np.where(res)[0]
    if 0 < len(hit) <= 50:
        res[hit] = trimesh.proximity.closest_point(m, pts[hit])[1] > CONTACT
    return res


def surface_points(m, n):
    """Vertices + n surface samples, pulled SHRINK inwards along the normals."""
    pts, fi = trimesh.sample.sample_surface(m, n, seed=0)
    pts = np.vstack([pts - SHRINK * m.face_normals[fi],
                     m.vertices - SHRINK * m.vertex_normals])
    return pts


# --------------------------------------------------------------- cable model
def seg(p0, p1, step=0.5):
    p0, p1 = np.asarray(p0, float), np.asarray(p1, float)
    n = max(2, int(np.linalg.norm(p1 - p0) / step) + 1)
    return [p0 + (p1 - p0) * i / (n - 1) for i in range(n)]


def arc(c, r, a0, a1, step=0.5):
    """Arc in the plane z = c[2]."""
    n = max(3, int(abs(a1 - a0) * r / step) + 1)
    return [np.array([c[0] + r * math.cos(a), c[1] + r * math.sin(a), c[2]])
            for a in np.linspace(a0, a1, n)]


def clean(path):
    """Drop repeated points (the pieces share their end points)."""
    out = [np.asarray(path[0], float)]
    for p in path[1:]:
        if np.linalg.norm(p - out[-1]) > 1e-6:
            out.append(np.asarray(p, float))
    return np.array(out)


def tube_points(path, r, n=16, shrink=SHRINK):
    """Surface points of a tube of radius r - shrink along a polyline."""
    path = clean(path)
    pts = []
    for i in range(len(path)):
        tng = path[min(i + 1, len(path) - 1)] - path[max(i - 1, 0)]
        tng = tng / np.linalg.norm(tng)
        u = np.cross(tng, [0, 0, 1.0])
        if np.linalg.norm(u) < 1e-6:
            u = np.cross(tng, [0, 1.0, 0])
        u /= np.linalg.norm(u)
        v = np.cross(tng, u)
        for k in range(n):
            a = 2 * math.pi * k / n
            pts.append(path[i] + (r - shrink) * (math.cos(a) * u + math.sin(a) * v))
    return np.array(pts)


def tube_mesh(path, r):
    path = clean(path)
    parts = [trimesh.creation.cylinder(radius=r, segment=[a, b], sections=16)
             for a, b in zip(path[:-1], path[1:])]
    parts += [trimesh.creation.icosphere(subdivisions=1, radius=r).apply_translation(p)
              for p in path[1:-1]]
    return trimesh.util.concatenate(parts)


# ---------------------------------------------------------------------- main
def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('sc')
    ap.add_argument('stepdir')
    ap.add_argument('--set', action='append', default=[], metavar='NAME=EXPR')
    ap.add_argument('--allow-missing', action='store_true',
                    help='accept a missing cap or clamp (old models)')
    ap.add_argument('--cable-stl')
    a = ap.parse_args()
    if not trimesh.ray.has_embree:
        raise SystemExit('embreex is missing: without Embree this check needs tens '
                         'of GB of memory. Install it: pip install embreex')
    P = model_params(a.sc, dict(s.split('=', 1) for s in a.set))
    t = P['tilt']
    # device frame -> table pose = CrToWorld1 (x 90 deg), 2 (z 180), 3 (x -tilt)
    fwd = rot([1, 0, 0], -t) @ rot([0, 0, 1], math.pi) @ rot([1, 0, 0], math.pi / 2)
    inv = np.linalg.inv(fwd)

    def load(name):
        p = os.path.join(a.stepdir, name)
        return step_mesh(p, inv) if os.path.exists(p) else None

    cradle, arm, cap, clamp = (load(n) for n in
                               ('t_cradle.step', 't_arm.step', 't_cap.step', 't_clamp.step'))
    if cradle is None or arm is None:
        raise SystemExit('t_cradle.step and t_arm.step are required')

    hx, L, W, H = P['head_x0'], P['mag_l'], P['mag_w'], P['mag_h']
    yc, zc = P['usb_y'], P['zc']
    rr, rc, R = P['relief_d'] / 2, P['cable_d'] / 2, P['cab_r']
    x_rel = hx + L + P['relief_l']           # end of the strain relief
    xv = x_rel + R                           # cable centre in the slot run

    # table plane = lowest point of the cradle in table pose; the cable tail
    # lies on it. height(p) = (fwd @ p)[2] is linear in the device y.
    table_z = (cradle.vertices @ fwd[:3, :3].T)[:, 2].min()
    if abs(fwd[2, 0]) > 1e-9:
        raise SystemExit('device x is not horizontal in table pose')
    # tail centre at table_z + rc:  fwd[2,1] * y + fwd[2,2] * zc = table_z + rc
    y_tail = (table_z + rc - fwd[2, 2] * zc) / fwd[2, 1]
    y_turn = y_tail + R

    def cable_path(dx):
        x0 = x_rel + dx
        top = arc([x0, yc - R, zc], R, math.pi / 2, 0)        # tangent +x -> -y
        run = seg([x0 + R, yc - R, zc], [x0 + R, y_turn, zc])
        bot = arc([x0 + 2 * R, y_turn, zc], R, math.pi, 1.5 * math.pi)  # -y -> +x
        tail = seg([x0 + 2 * R, y_turn - R, zc], [x0 + 2 * R + 30, y_turn - R, zc])
        return top + run + bot + tail

    def head_solids(dx):
        head = trimesh.creation.box(extents=[L - 2 * SHRINK, W - 2 * SHRINK, H - 2 * SHRINK])
        head.apply_translation([hx + dx + L / 2, yc, zc])
        head_pts = np.vstack([head.vertices, trimesh.sample.sample_surface(head, 3000, seed=0)[0]])
        rel_path = seg([hx + dx + L, yc, zc], [x_rel + dx, yc, zc])
        return head, head_pts, tube_points(rel_path, rr), rel_path

    def screw_heads(dx):
        """The two cap screw heads, on top of the cap plate (z from the cap
        body). x and y repeat the expressions of the features CapHoleTop and
        CapHoleBot: keep them the same when the holes move."""
        out = []
        for side in (1, -1):
            c = trimesh.creation.cylinder(radius=CAP_HEAD_D / 2, height=CAP_HEAD_H, sections=32)
            c.apply_translation([hx + 11 + dx, yc + side * (W / 2 + 0.15 + 2.6),
                                 cap.bounds[1][2] + CAP_HEAD_H / 2])
            out.append(surface_points(c, 500))
        return np.vstack(out)

    results, skipped = [], []

    def skip(name, why):
        skipped.append(name)
        print(f'SKIP  {name}: {why}')

    def report(name, ok, detail):
        results.append(ok)
        print(f'{"PASS" if ok else "FAIL"}  {name}: {detail}')

    def hits(n, s):
        return f'{n} points inside, worst at {s:.2f} mm' if n else 'no contact'

    def sweep(fixed, pts, direction, s_max, step):
        worst = (0, 0.0)
        for s in np.arange(0.0, s_max + 1e-9, step):
            n = int(inside(fixed, pts + s * np.asarray(direction, float)).sum())
            if n > worst[0]:
                worst = (n, s)
        return worst

    arm_pre = P['arm_pre']
    # the STEP holds the arm in its rest pose (ArmRestPose moved it +arm_pre);
    # docked = the device pushed the head back by arm_pre
    poses = {'docked': -arm_pre, 'rest': 0.0}
    print(json.dumps({'tilt_deg': round(math.degrees(t), 3), 'cab_r': R,
                      'cable_d': P['cable_d'], 'x_slot_run': round(xv, 2),
                      'table_z': round(float(table_z), 3), 'y_turn': round(float(y_turn), 3),
                      'bend_radius_over_d': round(R / P['cable_d'], 1)}))

    # A: head into the open arm pocket, the arm alone, docked geometry
    head, head_pts, rel_pts, rel_path = head_solids(0.0)
    arm_d = arm.copy().apply_translation([-arm_pre, 0, 0])
    short = tube_points(seg([x_rel, yc, zc], [x_rel + 8, yc, zc]), rc)
    n, s = sweep(arm_d, np.vstack([head_pts, rel_pts, short]), [0, 0, 1], 30, 0.25)
    report('A_head_into_arm', n == 0,
           'head, relief and cable start drop into the pocket along -z' if n == 0 else
           f'{n} surface points inside the arm at {s:.2f} mm above the seat')

    if cap is not None:
        cap_d = cap.copy().apply_translation([-arm_pre, 0, 0])
        cap_pts = surface_points(cap_d, 3000)
        n, s = sweep(arm_d, cap_pts, [0, 0, 1], 20, 0.25)
        # true surfaces (no SHRINK): how deep each one sits inside its rib
        head_true = trimesh.creation.box(extents=[L, W, H])
        head_true.apply_translation([hx + L / 2, yc, zc])
        rel_true = tube_points(rel_path, rr, shrink=0.0)
        ok, txt = n == 0, []
        for what, q, want in (
                ('head', trimesh.sample.sample_surface(head_true, 3000, seed=0)[0], PRESS_HEAD),
                ('relief', rel_true, PRESS_RELIEF)):
            press = float(max(0.0, trimesh.proximity.signed_distance(cap_d, q).max()))
            ok = ok and abs(press - want) <= PRESS_TOL
            txt.append(f'{what} {press:.2f} mm (designed {want} +/- {PRESS_TOL})')
        report('A_cap_on_arm', ok,
               f'cap vs arm: {hits(n, s)}; '
               'rib press: ' + ', '.join(txt))
    else:
        skip('A_cap_on_arm', 'no t_cap.step')

    # B: arm (+cap, head, whole cable) into the cradle along -y
    for pose, dx in poses.items():
        arm_p = arm.copy().apply_translation([dx, 0, 0])
        mov = [surface_points(arm_p, 6000)]
        if cap is not None:
            mov.append(surface_points(cap.copy().apply_translation([dx, 0, 0]), 2000))
            mov.append(screw_heads(dx + arm_pre))
        _, hp, rp, _ = head_solids(dx + arm_pre)
        mov += [hp, rp, tube_points(cable_path(dx + arm_pre), rc)]
        n, s = sweep(cradle, np.vstack(mov), [0, 1, 0], 90, 0.5)
        report(f'B_arm_into_cradle[{pose}]', n == 0,
               'arm, cap, head and cable go in along -y; the cable drops into the open slot'
               if n == 0 else f'{n} points inside the cradle at {s:.1f} mm above the seat')

    mov = [surface_points(arm, 6000)]
    if cap is not None:
        mov.append(surface_points(cap, 2000))
        mov.append(screw_heads(arm_pre))
    _, hp, rp, _ = head_solids(arm_pre)
    mov = np.vstack(mov + [hp, rp])
    # the root is screwed to the tower and the leaf bends: carrier level only
    mov = mov[mov[:, 1] > yc - W / 2 - 5.35 + SHRINK]
    lo, hi = -arm_pre, ARM_TRAVEL
    n, s = sweep(cradle, mov + [lo, 0, 0], [1, 0, 0], hi - lo, 0.25)
    report('B_arm_travel', n == 0,
           f'carrier, cap, head and relief are clear of the tower from {lo} to +{hi} mm'
           if n == 0 else f'{n} points inside the cradle at {lo + s:+.2f} mm from the rest pose')

    run_top = yc - R                         # the straight run, y_turn .. run_top
    ok = y_turn <= run_top
    txt = f'straight run from {y_turn:.2f} to {run_top:.2f} mm (device y)'
    if clamp is not None:
        c0, c1 = clamp.bounds[0][1], clamp.bounds[1][1]
        ok = ok and y_turn <= c0 and c1 <= run_top
        txt += f', clamp from {c0:.2f} to {c1:.2f} mm'
    report('B_cable_bends', ok, txt)

    # C: clamp onto the outer face along -x, cable fits under its rib
    if clamp is not None:
        cl_pts = surface_points(clamp, 3000)
        n, s = sweep(cradle, cl_pts, [1, 0, 0], 20, 0.25)
        cy = P['clamp_y']
        rib_x = clamp.vertices[np.abs(clamp.vertices[:, 1] - cy) < 6][:, 0].min()
        hit, _, _ = cradle.ray.intersects_location([[rib_x - 0.01, cy, zc]], [[-1, 0, 0]])
        wall_x = hit[:, 0].max() if len(hit) else float('nan')
        gap = rib_x - wall_x
        ok = n == 0 and P['cable_d'] - 0.2 <= gap <= P['cable_d'] + 1.0
        report('C_clamp', ok,
               f'clamp vs cradle: {hits(n, s)}; '
               f'slot bottom to rib {gap:.2f} mm for a {P["cable_d"]} mm cable')
    else:
        skip('C_clamp', 'no t_clamp.step')

    if a.cable_stl:
        m = trimesh.util.concatenate([head, tube_mesh(rel_path, rr),
                                      tube_mesh(cable_path(0.0), rc)])
        m.apply_transform(fwd)
        m.export(a.cable_stl)

    missing = bool(skipped) and not a.allow_missing
    ok = all(results) and not missing
    print(f'RESULT: {"PASS" if ok else "FAIL"} ({results.count(True)} passed, '
          f'{results.count(False)} failed, {len(skipped)} skipped'
          + ('; a skipped test needs --allow-missing)' if missing else ')'))
    sys.exit(0 if ok else 1)


if __name__ == '__main__':
    main()
