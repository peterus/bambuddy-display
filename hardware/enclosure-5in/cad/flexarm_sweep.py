"""Flex-arm insertion sweep for the 5" charging cradle.

Lowers the device into the cradle in 0.25 mm steps and finds, for each height,
the smallest outward deflection of the flex arm (head, carrier and hood moved
as one rigid part) that keeps it clear of the case. Three sections through the
head band (device z = usb_z - 3, 0, +3 mm) are checked with shapely.

Inputs: STL exports from enclosure-5in.sc, in table pose, into DIR:
  sw_dev.stl     bodies "Bezel (2)" + "Lid (2)" (the seated device copy)
  sw_arm.stl     body "MagArm" (rest pose)
  sw_head.stl    body "HeadRef (2)" (docked head; shifted by arm_pre here)
  sw_cradle.stl  body "Cradle"

Usage:
  python flexarm_sweep.py DIR '{"tilt":0.48869,"arm_pre":1.2,"zc":1.4,
      "arm_y0":-10,"L":42.65,"arm_t":2,"arm_b":10}' sweep.png

tilt = 90 deg - cr_angle (rad); zc = usb_z + cr_gap; L = free leaf length
(carrier underside - arm_y0). Prints the maximum deflection, the steepest
ramp slope, which part touches, overlaps with the tower bay and in the docked
pose, and the leaf strain and force (PETG, E = 2000 MPa).
Needs numpy, trimesh, shapely and matplotlib.
"""
import numpy as np, trimesh, json, sys
from shapely.geometry import Polygon, box
from shapely.ops import unary_union
from shapely import affinity
import matplotlib; matplotlib.use('Agg'); import matplotlib.pyplot as plt
D=sys.argv[1]; P=json.loads(sys.argv[2])
t=P['tilt']
def R(axis,a):
    return trimesh.transformations.rotation_matrix(a,axis)
inv = R([1,0,0],-np.pi/2) @ R([0,0,1],-np.pi) @ R([1,0,0],t)
def load(n):
    m=trimesh.load(D+'/'+n); m.apply_transform(inv); return m
dev,arm,head,cr=[load(n) for n in ['sw_dev.stl','sw_arm.stl','sw_head.stl','sw_cradle.stl']]
head.apply_translation([P['arm_pre'],0,0])   # head at the arm's rest pose
zc=P['zc']
def sec(m,z):
    s=m.section(plane_origin=[0,0,z],plane_normal=[0,0,1])
    if s is None: return Polygon()
    p,T=s.to_2D(to_2D=np.eye(4))
    polys=[g for g in p.polygons_full if g.area>1e-6]
    u=unary_union(polys)
    return u.buffer(0)
res={}
S=np.round(np.arange(60,-0.001,-0.25),3)
fig,ax=plt.subplots(figsize=(9,5))
worst={'d':0}
for dz in (-3.0,0.0,3.0):
    z=zc+dz
    Dv=sec(dev,z); A=sec(arm,z); H=sec(head,z); C=sec(cr,z)
    mov=unary_union([A,H])
    movC=mov.intersection(box(-1e3,P['arm_y0']+5,1e3,1e3))  # without root/leaf base for the bay check
    ds=[];contact=[];bay=[]
    for s in S:
        dv=affinity.translate(Dv,0,s)
        d=0.0
        while d<12 and affinity.translate(mov,d,0).intersection(dv).area>1e-4: d+=0.02
        ds.append(d)
        if d>0:
            a=affinity.translate(A,d-0.05,0).intersection(dv).area; h=affinity.translate(H,d-0.05,0).intersection(dv).area
            contact.append('hood/carrier' if a>=h else 'head')
        else: contact.append('-')
        bay.append(affinity.translate(movC,d,0).intersection(C).area)
    ds=np.array(ds)
    slope=np.abs(np.diff(ds))/0.25
    # docked check: magnet pulls the head arm_pre further in (tip excluded)
    dock=affinity.translate(mov,-P['arm_pre'],0).intersection(Dv).area
    res[f'z{dz:+.0f}']={'d_max':float(ds.max()),'s_at_dmax':float(S[ds.argmax()]),'max_slope':float(slope.max()),
        's_at_max_slope':float(S[1:][slope.argmax()]),'contacts':sorted(set(contact)),'bay_overlap_max':float(max(bay)),'docked_overlap':float(dock)}
    if ds.max()>worst['d']: worst={'d':float(ds.max())}
    ax.plot(S,ds,label=f'device z = usb_z {dz:+.0f} mm')
L=P['L'];tt=P['arm_t'];b=P['arm_b'];E=2000.0
dmax=max(r['d_max'] for r in res.values())
res['leaf']={'L':L,'t':tt,'b':b,'deflection':dmax,'strain_pct':100*3*tt*dmax/(2*L*L),'force_N':3*E*(b*tt**3/12)*dmax/L**3}
ax.set_xlabel('device height above the seated position s [mm]'); ax.set_ylabel('flex-arm deflection [mm]')
ax.set_title('Flex-arm insertion sweep (0 = rest pose; seated: magnet pulls %.1f mm further in)'%P['arm_pre'])
ax.invert_xaxis(); ax.grid(True,lw=.3); ax.legend()
plt.savefig(sys.argv[3],dpi=110,bbox_inches='tight')
print(json.dumps(res,indent=1))
