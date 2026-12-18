"""Illustrative Blender/Cycles-style product render for the wooden dog workshop.

Dimensions are presentation proportions, not a manufacturing drawing. The firmware
port names and safety instructions remain in the Markdown/SVG documents.
"""
import bpy, math, os
from mathutils import Vector

OUT = os.path.abspath(os.environ.get("WOODEN_DOG_OUT", "docs/lab"))
os.makedirs(OUT, exist_ok=True)
for obj in list(bpy.data.objects): bpy.data.objects.remove(obj, do_unlink=True)
for datablocks in (bpy.data.materials, bpy.data.curves, bpy.data.meshes, bpy.data.cameras, bpy.data.lights):
    pass

# ---------- materials ----------
def mat_principled(name, color, rough=.45, metallic=0.0):
    m=bpy.data.materials.new(name); m.diffuse_color=(*color,1); m.use_nodes=True
    bs=m.node_tree.nodes.get('Principled BSDF'); bs.inputs['Base Color'].default_value=(*color,1); bs.inputs['Roughness'].default_value=rough; bs.inputs['Metallic'].default_value=metallic
    return m

def wood_mat():
    m=bpy.data.materials.new('Warm birch plywood with grain'); m.use_nodes=True; n=m.node_tree.nodes; l=m.node_tree.links; bs=n.get('Principled BSDF')
    tex=n.new('ShaderNodeTexNoise'); tex.inputs['Scale'].default_value=5.2; tex.inputs['Detail'].default_value=5; tex.inputs['Roughness'].default_value=.72
    mapping=n.new('ShaderNodeMapping'); coord=n.new('ShaderNodeTexCoord'); l.new(coord.outputs['Generated'],mapping.inputs['Vector']); l.new(mapping.outputs['Vector'],tex.inputs['Vector']); mapping.inputs['Scale'].default_value=(5.5,1.2,1.0)
    ramp=n.new('ShaderNodeValToRGB'); ramp.color_ramp.elements[0].color=(.12,.035,.012,1); ramp.color_ramp.elements[1].color=(.72,.31,.09,1); ramp.color_ramp.elements[0].position=.25; ramp.color_ramp.elements[1].position=.72
    l.new(tex.outputs['Fac'],ramp.inputs['Fac']); l.new(ramp.outputs['Color'],bs.inputs['Base Color']); bs.inputs['Roughness'].default_value=.38
    bump=n.new('ShaderNodeBump'); bump.inputs['Strength'].default_value=.18; bump.inputs['Distance'].default_value=.06; l.new(tex.outputs['Fac'],bump.inputs['Height']); l.new(bump.outputs['Normal'],bs.inputs['Normal'])
    return m
wood=wood_mat(); green=mat_principled('PCB solder mask',(0.025,.19,.12),.3); darkgreen=mat_principled('PCB edge',(0.012,.07,.045),.42); yellow=mat_principled('TT motor yellow plastic',(.93,.55,.06),.3); cream=mat_principled('Motor end cap',(.78,.72,.52),.38); black=mat_principled('Black IC and rubber',(.012,.015,.014),.28); white=mat_principled('Ceramic and labels',(.82,.84,.78),.3); metal=mat_principled('Brushed metal',(.28,.32,.30),.22,.75); copper=mat_principled('Copper wire',(.44,.12,.035),.3,.5); blue=mat_principled('Wire blue',(.02,.16,.36),.34); purple=mat_principled('Wire violet',(.32,.08,.45),.35); orange=mat_principled('Wire orange',(.78,.23,.035),.35); gray=mat_principled('Wire ground',(.16,.19,.18),.5); paper=mat_principled('Paper backdrop',(.16,.21,.17),.8)

# ---------- geometry ----------
def cube(name, loc, scale, material, bevel=.01):
    bpy.ops.mesh.primitive_cube_add(location=loc); o=bpy.context.object; o.name=name; o.scale=(scale[0]/2,scale[1]/2,scale[2]/2); bpy.ops.object.transform_apply(location=False,rotation=False,scale=True)
    if material:o.data.materials.append(material)
    if bevel:
        mod=o.modifiers.new('soft manufactured edge','BEVEL'); mod.width=bevel; mod.segments=3
    return o

def cyl(name, loc, radius, depth, material, vertices=48, rot=None, bevel=.006):
    bpy.ops.mesh.primitive_cylinder_add(vertices=vertices, radius=radius, depth=depth, location=loc, rotation=rot or (0,0,0)); o=bpy.context.object; o.name=name
    if material:o.data.materials.append(material)
    if bevel:
        mod=o.modifiers.new('rounded edge','BEVEL'); mod.width=bevel; mod.segments=2
    return o

def screw(loc, r=.012):
    cyl('silver screw head',loc,r,.006,metal,32,bevel=.002)
    cyl('screw slot', (loc[0],loc[1],loc[2]+.004), r*.55,.002,black,16,rot=(0,0,math.pi/4),bevel=0)

def wire(name,a,b,material,r=.006):
    c=bpy.data.curves.new(name,'CURVE'); c.dimensions='3D'; c.bevel_depth=r; c.bevel_resolution=3; s=c.splines.new('BEZIER'); s.bezier_points.add(1)
    for p,co in zip(s.bezier_points,(a,b)): p.co=co; p.handle_left_type='AUTO'; p.handle_right_type='AUTO'
    o=bpy.data.objects.new(name,c); bpy.context.collection.objects.link(o); o.data.materials.append(material); return o

def pcb(name,loc,size,mat=green):
    b=cube(name,loc,size,mat,.012)
    # copper pads and through holes
    for x in (-size[0]*.38,size[0]*.38):
        for y in (-size[1]*.38,size[1]*.38): screw((loc[0]+x,loc[1]+y,loc[2]+size[2]/2+.003),.009)
    for i in range(8):
        for side in (-1,1): cyl('gold contact pad',(loc[0]+side*(size[0]/2-.012),loc[1]-size[1]/2+.025+i*size[1]/7,loc[2]+size[2]/2+.004),.007,.002,metal,16,bevel=0)
    return b

# ---------- workshop table and dog ----------
cube('matte workshop table',(0,0,-.035),(2.5,1.75,.07),paper,.025)
# wooden chassis and four legs
cube('wooden dog chassis',(0,.08,.17),(.78,.36,.12),wood,.018)
cube('wooden neck block',(.36,.08,.33),(.22,.30,.34),wood,.018)
cube('wooden head',(.52,.08,.42),(.30,.28,.22),wood,.02)
for x in (-.29,.29):
  for y in (-.12,.27):
    cube('wooden articulated leg',(x,y,.04),(.075,.075,.30),wood,.014); cube('wooden foot',(x,y-.01,-.12),(.15,.11,.055),wood,.01); screw((x,y,.195),.012)
# wood grain stripes across chassis
for y in (-.08,.02,.12,.22): wire('dark wood grain',(-.36,y,.235),(.36,y+.008,.235),copper,.002)
# motor and driver on top
cube('motor mount',(-.02,.08,.32),(.26,.28,.11),wood,.012)
cube('motor silver gearbox',(-.13,.08,.42),(.18,.23,.19),metal,.014)
cube('TT yellow motor',(-.02,.08,.42),(.25,.22,.22),yellow,.018)
cyl('motor output shaft',(.13,.08,.42),.035,.065,metal,48,rot=(0,math.pi/2,0),bevel=.008)
for y in (-.09,.25): screw((-.02,y,.535),.009)
# PCB main and driver as separate physical boards
pcb('ESP32-S3 CAM',(0,.55,.30),(.31,.22,.025),green)
cube('ESP32 metal module',(0,.56,.34),(.16,.10,.035),metal,.005)
for x in (-.09,.09):
 for y in (.50,.60): screw((x,y,.345),.007)
pcb('L9110S driver',(.25,.08,.55),(.27,.20,.025),darkgreen)
cube('L9110S black IC',(.25,.08,.585),(.075,.09,.035),black,.004)
cube('screw terminal',(.31,.08,.59),(.055,.14,.045),cream,.006)
for y in (.01,.15): screw((.31,y,.615),.007)
# labelled port-like pins without claiming physical positions
for x,mat in [(.13,green),(.16,orange),(.19,gray)]: cube('signal header',(x,.08,.59),(.018,.10,.02),metal,.002)
# wires main to driver
wire('GPIO47 to INA',(.14,.48,.33),(.24,.18,.60),green,.006)
wire('GPIO21 to INB',(.17,.48,.33),(.27,.18,.60),orange,.006)
wire('GND to GND',(.20,.48,.33),(.30,.18,.60),gray,.006)
wire('motor supply VCC',(.34,-.13,.52),(.31,-.01,.60),orange,.009)
wire('motor output A',(.14,.08,.42),(.18,.08,.60),copper,.008)
# remote and power module
cube('remote black shell',(-.48,.55,.23),(.16,.08,.035),black,.014); cube('remote button',(-.48,.55,.26),(.04,.03,.012),white,.006); cube('remote button up',(-.48,.57,.26),(.02,.015,.012),green,.004)
cube('protected power module',(.56,.52,.18),(.25,.17,.09),black,.012); cube('power label',(.56,.52,.23),(.17,.08,.008),white,.002)
wire('prepared power lead',(.43,.52,.22),(.25,.08,.60),orange,.009); wire('prepared ground lead',(.43,.48,.20),(.20,.08,.60),gray,.009)
# optional mic resting next to setup
pcb('optional microphone board',(.52,-.35,.22),(.24,.16,.025),purple); cyl('microphone capsule',(.52,-.35,.27),.055,.018,metal,48,bevel=.007); wire('mic CLK',(.43,-.36,.24),(.14,.55,.33),blue,.005); wire('mic DATA',(.47,-.38,.24),(.17,.55,.33),purple,.005); wire('mic GND',(.51,-.40,.24),(.20,.55,.33),gray,.005)

# ---------- camera and lighting ----------
bpy.ops.object.camera_add(location=(1.65,-2.15,1.65)); cam=bpy.context.object; bpy.context.scene.camera=cam
def track(obj,pt): obj.rotation_euler=(Vector(pt)-obj.location).to_track_quat('-Z','Y').to_euler()
track(cam,(0,.10,.25)); cam.data.lens=52
bpy.ops.object.light_add(type='AREA', location=(.35,-.65,2.3)); key=bpy.context.object; key.name='large softbox'; key.data.energy=420; key.data.shape='DISK'; key.data.size=1.4; track(key,(0,.1,.2))
bpy.ops.object.light_add(type='AREA', location=(-1.1,.75,1.1)); fill=bpy.context.object; fill.data.energy=220; fill.data.size=1.1; track(fill,(0,.1,.2))
bpy.ops.object.light_add(type='AREA', location=(1.2,.4,.55)); rim=bpy.context.object; rim.data.energy=140; rim.data.size=.65; track(rim,(.15,.08,.35))
scene=bpy.context.scene; scene.render.engine='BLENDER_EEVEE_NEXT'; scene.render.resolution_x=1100; scene.render.resolution_y=760; scene.render.resolution_percentage=100
scene.render.image_settings.file_format='PNG'; scene.render.filepath=os.path.join(OUT,'wooden-dog-realistic-hero.png'); scene.render.film_transparent=False
scene.world.color=(.018,.025,.02)
scene.render.image_settings.color_mode='RGBA'; scene.view_settings.look='AgX - Medium High Contrast'
scene['source']='Procedural illustrative workshop render; dimensions are presentation proportions, not manufacturing measurements.'
bpy.ops.wm.save_as_mainfile(filepath=os.path.join(OUT,'wooden-dog-realistic.blend'))
bpy.ops.render.render(write_still=True)
try:
    bpy.ops.wm.gltf_export(filepath=os.path.join(OUT,'wooden-dog-realistic.glb'), export_format='GLB')
except Exception as e: print('GLB export skipped:',e)
print('WROTE',scene.render.filepath)
