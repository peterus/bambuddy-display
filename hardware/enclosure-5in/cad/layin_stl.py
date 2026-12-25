import gmsh, sys, trimesh, numpy as np
src, dst, mode = sys.argv[1], sys.argv[2], sys.argv[3]
gmsh.initialize(); gmsh.option.setNumber("General.Terminal", 0)
gmsh.model.occ.importShapes(src); gmsh.model.occ.synchronize()
gmsh.option.setNumber("Mesh.MeshSizeFromCurvature", 24); gmsh.option.setNumber("Mesh.MeshSizeMax", 4); gmsh.option.setNumber("Mesh.MeshSizeMin", 0.1)
gmsh.model.mesh.generate(2); gmsh.write("/tmp/encl/_l.stl"); gmsh.finalize()
m = trimesh.load("/tmp/encl/_l.stl"); m.merge_vertices(digits_vertex=5); m.fix_normals()
if mode == 'flat':  # largest planar facet down
    i = int(np.argmax(m.facets_area)); n = m.facets_normal[i]
    m.apply_transform(trimesh.geometry.align_vectors(n, [0, 0, -1]))
m.apply_translation([0, 0, -m.bounds[0][2]])
print(dst.split('/')[-1], 'watertight', m.is_watertight, 'vol', round(m.volume, 1), 'bbox', m.bounds.round(2).tolist())
m.export(dst)
