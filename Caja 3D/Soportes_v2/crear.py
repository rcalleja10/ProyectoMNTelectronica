import bpy, bmesh, itertools, math
from pathlib import Path
from mathutils import Vector
out=Path(__file__).parent
bpy.ops.wm.read_factory_settings(use_empty=True)
s=bpy.context.scene
s.unit_settings.system='METRIC'
s.unit_settings.scale_length=.001
s.unit_settings.length_unit='MILLIMETERS'
bpy.context.preferences.filepaths.save_version=0
W,L,T=15.72,19.05,1.6
a=W/2+.30
z=42
def solid(name,boxes):
    axes=[sorted(set(v for b in boxes for v in b[i:i+2])) for i in (0,2,4)]
    cells=set()
    for b in boxes:
        cells.update(itertools.product(*(range(ax.index(lo),ax.index(hi)) for ax,lo,hi in zip(axes,b[::2],b[1::2]))))
    verts={}
    faces=[]
    for p in sorted(cells):
        for i in range(3):
            for d in (-1,1):
                q=list(p)
                q[i]+=d
                if tuple(q) in cells: continue
                f=[]
                for u,v in [(0,0),(1,0),(1,1),(0,1)]:
                    k=list(p)
                    k[i]+=int(d>0)
                    k[(i+1)%3]+=u
                    k[(i+2)%3]+=v
                    f.append(verts.setdefault(tuple(k),len(verts)))
                faces.append(f[::d])
    m=bpy.data.meshes.new(name)
    m.from_pydata([tuple(ax[j] for ax,j in zip(axes,k)) for k in verts],[],faces)
    bm=bmesh.new()
    bm.from_mesh(m)
    bmesh.ops.dissolve_limit(bm,angle_limit=.001,verts=list(bm.verts),edges=list(bm.edges))
    assert all(e.is_manifold and e.is_contiguous for e in bm.edges)
    assert bm.calc_volume(signed=True)>0
    bm.to_mesh(m)
    o=bpy.data.objects.new(name,m)
    s.collection.objects.link(o)
    o.color=(.045,.39,.45,1)
    bpy.context.view_layer.objects.active=o
    o.select_set(True)
    bpy.ops.wm.stl_export(filepath=str(out/(name+'.stl')),export_selected_objects=True,apply_modifiers=False,global_scale=1)
    o.select_set(False)
    print(name,tuple(o.dimensions))
    return o
def pair(b):
    return [b,(-b[1],-b[0],*b[2:])]
# Frente hacia -Y. Guías laterales abiertas por detrás.
base=[(-17,17,-6,26,0,3)]
rails=pair((6.95,a+2.4,0,L,0,z))+pair((a,a+2.4,0,L,z,z+3.6))
rails+=pair((7.05,a,0,L,z+T+.55,z+3.6))+pair((5.5,a+2.4,-2,0,0,z+3.6))
laser=solid('01_Laser_1572',base+rails)
laser.location.x=-24
laser['Ancho útil']=2*a
laser['Grosor previsto']=T
solid('00_Prueba_guias',[(x,X,0,6,max(0,h-z+2),H-z+2) for x,X,y,Y,h,H in rails if y==0]+[(-10,10,0,6,0,1)]).location=(-24,-18,0)
# Horquilla abierta por el frente para acceder a la tuerca.
ir=solid('02_IR_ajustable',[(-17,17,-5,36,0,3)]+pair((5,9,0,30,0,z))+pair((1.8,5,0,30,z-3,z)))
ir.location.x=24
ref=bpy.data.collections.new('REFERENCIAS · ocultar para ver las guías')
s.collection.children.link(ref)
def part(name,x,y,h,w,l,t,col,roundpart=False):
    if roundpart:
        bpy.ops.mesh.primitive_cylinder_add(vertices=48,radius=w/2,depth=l,location=(x,y,h),rotation=(math.pi/2,0,0))
    else:
        bpy.ops.mesh.primitive_cube_add(size=1,location=(x,y,h))
        bpy.context.object.dimensions=(w,l,t)
    o=bpy.context.object
    o.name=name
    o.color=(*col,1)
    ref.objects.link(o)
    s.collection.objects.unlink(o)
    o.select_set(False)
black=(.022,.03,.046)
gold=(.94,.52,.11)
gray=(.64,.72,.8)
for x,w,l,n in [(-24,W,L,3),(24,16,38,4)]:
    part('Placa orientativa',x,l/2+.1,z+T/2,w,l,T,black)
    part('Conector',x,l-1.6,z+T+1.3,2.54*n,2.5,2.6,black)
    for i in range(n):
        part('Pin',x+(i-(n-1)/2)*2.54,l+3,z+T+1.3,.65,7,.65,gray)
part('Emisor',-24,1,46.6,6,11,6,gold,True)
part('Salida',-24,-4.55,46.6,3,.2,3,black,True)
part('Receptor',20,1,47,5.8,7,6,black)
part('IR',27,2,47,5,9,5,gray,True)
for x in [20,28]:
    part('Ajuste',x,29,46.6,7,7,6,(.02,.16,.76))
    part('Regulador',x,29,50,5,5,1,gray)
part('Fijación orientativa',24,14,44.5,5,5,1.8,gray)
part('Tuerca',24,14,37.5,5,5,3,gray)
part('Tornillo',24,14,40,2.5,2.5,8,gray)
s.render.engine='BLENDER_WORKBENCH'
def style(sh):
    sh.color_type='OBJECT'
    sh.show_cavity=True
    sh.cavity_type='BOTH'
    sh.show_object_outline=True
    sh.show_specular_highlight=True
style(s.display.shading)
target=Vector((0,9,24))
bpy.ops.object.camera_add(location=(67,-135,119))
cam=bpy.context.object
cam.rotation_euler=(target-cam.location).to_track_quat('-Z','Y').to_euler()
cam.data.type='ORTHO'
cam.data.ortho_scale=130
s.camera=cam
cam.hide_set(True)
s.world=bpy.data.worlds.new('Fondo')
s.world.color=(.80,.85,.89)
s.render.resolution_x=1200
s.render.resolution_y=900
s.render.resolution_percentage=100
for area in bpy.context.screen.areas:
    if area.type=='VIEW_3D':
        v=area.spaces.active
        style(v.shading)
        v.overlay.show_overlays=False
        v.region_3d.view_rotation=cam.rotation_euler.to_quaternion()
        v.region_3d.view_location=target
        v.region_3d.view_distance=115
        v.region_3d.view_perspective='ORTHO'
s.render.filepath=str(out/'Montaje.png')
bpy.ops.wm.save_as_mainfile(filepath=str(out/'Soportes.blend'))
bpy.ops.render.render(write_still=True)
