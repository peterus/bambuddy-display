"""STEP to print STL for one part of the 5" enclosure, standing on z = 0.

Usage: python layin_stl.py IN.step OUT.stl [none|flat]

  none  keep the orientation of the STEP file (default)
  flat  turn the largest planar face down

Needs numpy, trimesh and gmsh.
"""
import os, sys, tempfile
import gmsh, numpy as np, trimesh

if len(sys.argv) not in (3, 4) or sys.argv[3:] not in ([], ['none'], ['flat']):
    raise SystemExit(__doc__)
src, dst = sys.argv[1:3]
mode = sys.argv[3] if len(sys.argv) == 4 else 'none'

with tempfile.TemporaryDirectory() as tmp:
    raw = os.path.join(tmp, 'raw.stl')
    gmsh.initialize()
    gmsh.option.setNumber('General.Terminal', 0)
    gmsh.model.occ.importShapes(src)
    gmsh.model.occ.synchronize()
    gmsh.option.setNumber('Mesh.MeshSizeFromCurvature', 24)
    gmsh.option.setNumber('Mesh.MeshSizeMax', 4)
    gmsh.option.setNumber('Mesh.MeshSizeMin', 0.1)
    gmsh.model.mesh.generate(2)
    gmsh.write(raw)
    gmsh.finalize()
    m = trimesh.load(raw)
m.merge_vertices(digits_vertex=5)
m.fix_normals()
if mode == 'flat':  # largest planar facet down
    n = m.facets_normal[int(np.argmax(m.facets_area))]
    m.apply_transform(trimesh.geometry.align_vectors(n, [0, 0, -1]))
m.apply_translation([0, 0, -m.bounds[0][2]])
if not m.is_watertight:
    raise SystemExit(f'{src}: mesh is not watertight')
print(os.path.basename(dst), 'vol', round(m.volume, 1), 'bbox', m.bounds.round(2).tolist())
m.export(dst)
