from pathlib import Path
from mathutils import Vector
import bpy
import bmesh

OUT = Path(__file__).parent
L, W, H = 180, 71, 70
WALL, FLOOR, LID = 3, 3, 3
USB_W, USB_H, USB_Z = 12, 8, 15
BUTTON_X, BUTTON_Y = 44, W / 2
BUTTON_BODY = 6.4
BUZZER_X, BUZZER_Y = 130, W / 2

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.context.preferences.filepaths.save_version = 0
scene = bpy.context.scene
scene.unit_settings.system = 'METRIC'
scene.unit_settings.scale_length = .001
scene.unit_settings.length_unit = 'MILLIMETERS'


def box(name, x, y, z, dx, dy, dz):
    bpy.ops.mesh.primitive_cube_add(size=1, location=(x,y,z))
    obj = bpy.context.object
    obj.name = name
    obj.dimensions = (dx,dy,dz)
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    return obj


def cylinder(name, x, y, z, diameter, height):
    bpy.ops.mesh.primitive_cylinder_add(vertices=64, radius=diameter/2,
                                       depth=height, location=(x,y,z))
    bpy.context.object.name = name
    return bpy.context.object


def boolean(obj, tool, operation):
    bpy.context.view_layer.objects.active = obj
    modifier = obj.modifiers.new(tool.name, 'BOOLEAN')
    modifier.operation = operation
    modifier.solver = 'EXACT'
    modifier.object = tool
    bpy.ops.object.modifier_apply(modifier=modifier.name)
    bpy.data.objects.remove(tool, do_unlink=True)


def cut(obj, tool):
    boolean(obj, tool, 'DIFFERENCE')


def add(obj, tool):
    boolean(obj, tool, 'UNION')


def export(obj, color):
    mesh = bmesh.new()
    mesh.from_mesh(obj.data)
    assert all(edge.is_manifold and edge.is_contiguous for edge in mesh.edges), obj.name
    assert mesh.calc_volume(signed=True) > 0, obj.name
    pending = set(mesh.verts)
    stack = [pending.pop()]
    while stack:
        vertex = stack.pop()
        for edge in vertex.link_edges:
            neighbor = edge.other_vert(vertex)
            if neighbor in pending:
                pending.remove(neighbor)
                stack.append(neighbor)
    assert not pending, obj.name
    mesh.free()
    obj.color = color
    bpy.ops.object.select_all(action='DESELECT')
    bpy.context.view_layer.objects.active = obj
    obj.select_set(True)
    bpy.ops.wm.stl_export(filepath=str(OUT/(obj.name+'.stl')), export_selected_objects=True)


body_height = H - LID
base = box('01_Caja', L/2,W/2,body_height/2,L,W,body_height)
cut(base, box('Interior', L/2,W/2,(body_height+FLOOR+1)/2,
              L-2*WALL,W-2*WALL,body_height-FLOOR+1))
cut(base, box('Paso USB', WALL/2,W/2,USB_Z,WALL+2,USB_W,USB_H))
for x in (24,87,156):
    for y in (6.6,W-6.6):
        add(base, box('Guía de protoboard',x,y,FLOOR+.95,12,1.6,2.1))
for x in (6.6,L-6.6):
    add(base, box('Tope de protoboard',x,W/2,FLOOR+.95,1.6,14,2.1))
base['Protoboard'] = '164 × 55 mm. Hueco útil 165,2 × 56,2 mm.'
base['USB'] = '12 × 8 mm. Centro a 15 mm de la cara inferior.'
export(base,(.055,.27,.39,1))

# La cara exterior se apoya en la cama. Las pestañas quedan hacia arriba.
lid = box('02_Tapa',L/2,W/2,LID/2,L,W,LID)
for x in (19,L-19):
    for y in (4.38,W-4.38):
        add(lid,box('Pestaña lateral',x,y,4.35,21,2.0,2.9))
for x in (4.38,L-4.38):
    add(lid,box('Pestaña frontal',x,W/2,4.35,2.0,20,2.9))

# El pulsador queda suspendido boca abajo y deja dos lados para sus terminales.
cut(lid,cylinder('Paso del actuador',BUTTON_X,BUTTON_Y,1.5,5.6,5))
for side in (-1,1):
    x=BUTTON_X+side*7.7
    add(lid,cylinder('Torre para M2',x,BUTTON_Y,5.7,5.5,5.6))
    cut(lid,cylinder('Taladro guía M2',x,BUTTON_Y,6.65,1.65,4.1))
    add(lid,box('Apoyo del pulsador',BUTTON_X+side*(BUTTON_BODY/2+.63),
                BUTTON_Y,4.24,2.72,5.2,2.68))

# Dos puentes pasan una brida alrededor del buzzer, por encima de las ranuras de sonido.
for side in (-1,1):
    add(lid,box('Puente para brida',BUZZER_X+side*11,BUZZER_Y,5.15,5,10,4.5))
    cut(lid,box('Paso de brida',BUZZER_X+side*11,BUZZER_Y,4.13,6,3.8,1.85))
for dy in (-5.7,5.7):
    add(lid,box('Apoyo del buzzer',BUZZER_X,BUZZER_Y+dy,4.1,14,2.6,2.4))
for dx in (-3.5,0,3.5):
    cut(lid,cylinder('Salida de sonido',BUZZER_X+dx,BUZZER_Y,1.5,2.2,5))
lid['Buzzer'] = 'Centrar la salida sonora entre los apoyos. Brida de hasta 3,5 mm de ancho.'
lid['Pulsador'] = 'Táctil 6 × 6 mm, montado bajo tapa. Dos tornillos autorroscantes M2.'
export(lid,(.10,.48,.56,1))

plunger=cylinder('03_Pulsador',0,0,.7,7.8,1.4)
add(plunger,cylinder('Vástago',0,0,3.73,5.0,4.86))
export(plunger,(.94,.39,.09,1))
clamp=box('04_Puente_pulsador',0,0,1.35,21,5.8,2.7)
for x in (-7.7,7.7):
    cut(clamp,cylinder('Paso M2',x,0,1.35,2.35,4))
export(clamp,(.10,.48,.56,1))

lid.location.y+=87
plunger.location=(147,79,.7)
clamp.location=(165,79,1.35)
bpy.ops.object.select_all(action='DESELECT')
target=Vector((90,78,27))
rotation=(Vector((-10,232,302))-target).to_track_quat('Z','Y')
for area in bpy.context.screen.areas:
    if area.type=='VIEW_3D':
        view=area.spaces.active
        view.shading.color_type='OBJECT'
        view.shading.show_cavity=True
        view.overlay.show_overlays=False
        view.region_3d.view_rotation=rotation
        view.region_3d.view_location=target
        view.region_3d.view_distance=315
        view.region_3d.view_perspective='ORTHO'
bpy.ops.wm.save_as_mainfile(filepath=str(OUT/'Caja_Protoboard.blend'))
scene.render.engine='BLENDER_WORKBENCH'
scene.display.shading.color_type='OBJECT'
scene.display.shading.show_cavity=True
scene.display.shading.cavity_type='BOTH'
scene.world=bpy.data.worlds.new('Fondo')
scene.world.color=(.82,.85,.89)
bpy.ops.object.camera_add(location=(-10,232,302))
camera=bpy.context.object
camera.rotation_euler=(target-camera.location).to_track_quat('-Z','Y').to_euler()
camera.data.type='ORTHO'
camera.data.ortho_scale=285
scene.camera=camera
scene.render.resolution_x=1200
scene.render.resolution_y=1000
scene.render.resolution_percentage=100
scene.render.filepath=str(OUT/'Vista.png')
bpy.ops.render.render(write_still=True)
