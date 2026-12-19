"""Audio workshop insert for the wooden dog. Illustrative, not a drill template.
Run from repo root: uv run --offline --python 3.11 --with bpy==4.5.3 --with numpy==1.26.4 python tools/render_wooden_dog_audio.py
Set AUDIO_FRAMES to a scratch directory to render the full 12 fps sequence.
"""
from pathlib import Path
import bpy, math, os, subprocess
from mathutils import Vector

base = Path(__file__).resolve().parents[1] / 'docs/lab'
out = Path(os.getenv('AUDIO_OUT', base)).resolve()
out.mkdir(exist_ok=True, parents=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
s = bpy.context.scene
s.render.engine = 'CYCLES'
s.cycles.samples = 12
s.cycles.max_bounces = 4
s.cycles.use_denoising = True
s.render.fps = 12
s.render.resolution_x, s.render.resolution_y = 1440, 810
s.render.resolution_percentage = 100
s.render.image_settings.file_format = 'PNG'
s.render.image_settings.color_mode = 'RGB'
s.render.use_persistent_data = True
s.view_settings.look = 'AgX - Medium High Contrast'
s.frame_start, s.frame_end = 1, 216
s.world = bpy.data.worlds.new('Studio ambient')
s.world.color = (.36,.39,.43)
s['notes'] = 'Audio-only illustrative mounting. Frame ranges 1–36 / 37–72 / 73–108 / 109–144 / 145–180 / 181–216. Pin positions and dimensions schematic. No motor or SD card.'
bpy.context.preferences.filepaths.save_version=0
with bpy.data.libraries.load(str(base/'wooden-dog-realistic.blend'),link=False) as (src,dst):
    dst.materials=['Warm birch plywood with grain','Brushed metal','PCB solder mask']
wood,steel,green=dst.materials
for n in wood.node_tree.nodes:
    if n.type=='MAPPING': n.inputs['Scale'].default_value=(.9,6,5)
    if n.type=='VALTORGB':
        n.color_ramp.elements[0].color=(.34,.145,.052,1)
        n.color_ramp.elements[1].color=(.85,.58,.29,1)
    if n.type=='BUMP': n.inputs['Distance'].default_value=.0018

def mat(name,col,metal=0,rough=.42):
    m=bpy.data.materials.new(name);m.use_nodes=True;m.diffuse_color=(*col,1)
    bs=m.node_tree.nodes['Principled BSDF'];bs.inputs['Base Color'].default_value=(*col,1)
    bs.inputs['Roughness'].default_value=rough;bs.inputs['Metallic'].default_value=metal
    return m
ink=mat('Rubber',(.009,.014,.021),0,.53); carbon=mat('Cone paper',(.036,.044,.056),0,.75)
brass=mat('Gold plated',(.9,.46,.08),.76,.27); white=mat('Ivory',(.91,.87,.75))
dark=mat('Walnut edges',(.16,.052,.019)); violet=mat('Audio solder mask',(.165,.058,.29),.16,.31)
orange=mat('Amber',(.94,.25,.028)); blue=mat('Ocean',(.018,.23,.78)); mint=mat('Jade',(.018,.56,.35))
yellow=mat('Yellow',(.96,.6,.018)); plum=mat('Purple',(.51,.088,.55)); red=mat('Signal red',(.74,.028,.019))
ground=mat('Backdrop',(.53,.605,.58)); alloy=mat('Alloy',(.57,.61,.64),.76,.23)

def group(name,pos):
    ob=bpy.data.objects.new(name,None);s.collection.objects.link(ob);ob.location=pos;return ob

def part(ob,name,p,m,bevel=0):
    ob.name=name;ob.parent=p;ob.data.materials.append(m)
    if bevel:
        mod=ob.modifiers.new('Small radius','BEVEL');mod.width=bevel;mod.segments=3
        ob.modifiers.new('Normals','WEIGHTED_NORMAL')
    return ob

def box(name,p,loc,dims,m,b=.002):
    bpy.ops.mesh.primitive_cube_add(size=1,location=loc);o=bpy.context.object
    for v in o.data.vertices: v.co=Vector([x*y for x,y in zip(v.co,dims)])
    return part(o,name,p,m,b)

def disk(name,p,loc,r,h,m,b=.0008,rot=(0,0,0),sides=48):
    bpy.ops.mesh.primitive_cylinder_add(vertices=sides,radius=r,depth=h,location=loc,rotation=rot)
    return part(bpy.context.object,name,p,m,b)

def ring(name,p,loc,r,t,m):
    bpy.ops.mesh.primitive_torus_add(major_radius=r,minor_radius=t,major_segments=80,minor_segments=10,location=loc)
    o=part(bpy.context.object,name,p,m)
    for f in o.data.polygons:f.use_smooth=True
    return o

def bolt(p,x,y,z,r=.008):
    disk('Washer',p,(x,y,z+.001),r*1.42,.002,steel)
    disk('Bolt',p,(x,y,z+.004),r,.006,alloy)
    for a in (0,math.pi/2):box('Cross recess',p,(x,y,z+.0071),(r*1.35,r*.26,.0004),ink,0).rotation_euler.z=a

def text(p,label,x,y,z,size,material=white):
    c=bpy.data.curves.new(label,'FONT');c.body=label;c.align_x='CENTER';c.align_y='CENTER';c.size=size;c.extrude=.00014
    o=bpy.data.objects.new(label,c);s.collection.objects.link(o);o.location=(x,y,z);return part(o,label,p,material)

def animate(o,frame,delta):
    final=o.location.copy();o.location=final+Vector(delta);o.keyframe_insert('location',frame=frame)
    o.location=final;o.keyframe_insert('location',frame=frame+22)

def cable(name,coords,m,frame,r=.0035):
    c=bpy.data.curves.new(name,'CURVE');c.dimensions='3D';c.bevel_depth=r;c.bevel_resolution=3;c.use_fill_caps=True
    spline=c.splines.new('BEZIER');spline.bezier_points.add(len(coords)-1)
    for bp,co in zip(spline.bezier_points,coords):bp.co=co;bp.handle_left_type='AUTO';bp.handle_right_type='AUTO'
    ob=bpy.data.objects.new(name,c);s.collection.objects.link(ob);part(ob,name,None,m)
    c.bevel_factor_end=0;c.keyframe_insert('bevel_factor_end',frame=frame)
    c.bevel_factor_end=1;c.keyframe_insert('bevel_factor_end',frame=frame+15)
    return ob

# The open electronics deck follows the earlier dog's proportions, lifted onto four feet.
box('Studio floor',None,(0,0,-.035),(12,12,.07),ground,.001)
box('wooden dog chassis',None,(0,0,.327),(.88,.39,.046),wood,.009)
box('Laminated edge',None,(0,0,.315),(.881,.391,.005),dark,.001)
for sign in (-1,1):
    for x in (-.329,.337):
        y=sign*.196
        box('wooden articulated leg',None,(x,y,.178),(.084,.046,.306),wood,.012)
        box('wooden foot',None,(x+.014,y,.031),(.157,.097,.062),wood,.015)
        for z in (.279,.138):
            disk('Brass pivot',None,(x,y+sign*.028,z),.024,.014,brass,.002,(math.pi/2,0,0))
            disk('Hex socket',None,(x,y+sign*.036,z),.012,.004,steel,.001,(math.pi/2,0,0),6)
    box('Linkage',None,(.003,sign*.223,.138),(.683,.009,.032),dark,.004)
box('wooden neck block',None,(.408,0,.443),(.071,.188,.20),wood,.012)
box('wooden head',None,(.526,0,.563),(.242,.262,.211),wood,.038)
box('Muzzle',None,(.676,0,.528),(.117,.19,.102),wood,.025)
box('Nose',None,(.734,0,.564),(.051,.117,.064),ink,.02)
for side in (-1,1):
    box('Walnut ear',None,(.454,side*.138,.578),(.083,.038,.176),dark,.018).rotation_euler.y=.29
    disk('Eye',None,(.571,side*.131,.597),.021,.01,ink,.002,(math.pi/2,0,0))
    disk('Glint',None,(.577,side*.137,.604),.004,.002,white,.0001,(math.pi/2,0,0))
box('Tail',None,(-.5,0,.409),(.048,.056,.224),wood,.019).rotation_euler.y=-.72
for x in (-.406,.343):
    for y in (-.164,.164):bolt(None,x,y,.35)
# Main PCB and combination board are distinct removable components.
main=group('ESP32-S3 CAM',(-.083,0,.38));audio=group('LMD2718 + NS4168',(.232,0,.38))
for p,matl,w in ((main,green,.207),(audio,violet,.188)):
    box('FR4',p,(0,0,.006),(w,.259,.012),matl,.003)
    for i in (-1,1):
        for j in (-1,1):
            x,y=i*(w/2-.015),j*.112
            disk('Insulating support',None,(p.location.x+x,y,.365),.012,.03,white)
            bolt(p,x,y,.012,.006)
    for i in range(13):
        y=-.084+i*.014
        disk('PTH',p,(w/2-.011,y,.0128),.004,.0015,brass,0,sides=20)
        disk('Hole',p,(w/2-.011,y,.0136),.002,.0006,ink,0,sides=16)
    for i in range(6):
        box('SMD',p,(-.04+i*.014,-.076,.016),(.009,.015,.006),steel,.0007)
        box('Ceramic',p,(-.04+i*.014,-.076,.017),(.009,.008,.006),dark,.0007)
box('RF shield',main,(-.011,.032,.023),(.109,.114,.022),alloy,.005)
text(main,'ESP32-S3',-.011,.029,.0343,.019,ink)
for y in (-.04,.04):box('Side jack',main,(-.102,y,.023),(.031,.035,.021),steel,.003)
for x in (-.055,.03):
    box('Button base',main,(x,-.107,.018),(.022,.019,.011),steel)
    disk('Button cap',main,(x,-.107,.026),.006,.006,ink)
disk('Microphone bezel',audio,(.027,.064,.022),.034,.019,steel)
disk('LMD2718 port',audio,(.027,.064,.023),.03,.019,alloy)
disk('Acoustic opening',audio,(.027,.064,.033),.005,.002,ink)
text(audio,'MIC',-.029,.091,.013,.019)
box('NS4168 IC',audio,(.019,-.015,.022),(.061,.056,.018),ink)
for y in range(4):
    for side in (-1,1):box('IC leg',audio,(.019+.036*side,-.034+.013*y,.019),(.014,.005,.006),alloy,.001)
text(audio,'NS4168',.019,-.015,.0314,.011)
text(audio,'SPK',.05,-.106,.013,.018)
box('Keyed speaker socket',audio,(-.016,-.109,.024),(.058,.033,.024),white)
for p,x in ((main,.073),(audio,-.073)):
    box('Socket strip',p,(x,0,.021),(.022,.164,.018),ink)
    for i in range(6):disk('Header pin',p,(x,.075-i*.03,.033),.004,.01,brass,.0005,sides=16)
# Separate supply harness, not a link from the ESP board's 3V3 pin.
box('Supply connector',audio,(.061,-.072,.023),(.037,.028,.022),white,.003)
for i,offset in enumerate((.054,.068)):
    cable(('VCC','GND return')[i],[(.232+offset,-.072,.412),(.322,-.097,.429),(.334,-.137+i*.015,.375),(.264,-.161+i*.013,.355),(.16,-.16+i*.013,.361)],(red,ink)[i],146+i*3)
box('Insulated supply plug',None,(.142,-.154,.364),(.055,.034,.023),ink,.004)
for i,(key,color,f) in enumerate(zip(['IO42 CLK','IO14 DATA','Common GND','IO41 BCLK','IO1 LRCLK','IO38 DOUT'],[mint,blue,ink,yellow,orange,plum],[73,82,90,109,117,125])):
    y=.075-i*.03
    cable(key,[(-.01,y,.416),(.009,y,.446),(.074,y+.009,.455+.008*(i%2)),(.136,y,.446),(.159,y,.416)],color,f,.0045)
# The speaker belongs on the other end of the chassis; nothing touches its paper cone.
spk=group('Speaker rim + cone',(-.303,0,.35))
disk('Speaker basket',spk,(0,0,.017),.085,.034,ink,.005)
ring('Basket rim',spk,(0,0,.047),.082,.015,ink)
ring('Machined flange',spk,(0,0,.064),.092,.010,steel)
ring('Rubber suspension',spk,(0,0,.075),.083,.009,ink)
bpy.ops.mesh.primitive_cone_add(vertices=96,radius1=.022,radius2=.08,depth=.028,location=(0,0,.059),end_fill_type='NOTHING')
part(bpy.context.object,'Paper diaphragm',spk,carbon)
for j in range(4):ring('Cone groove',spk,(0,0,.052+.004*j),.036+.008*j,.00085,ink)
bpy.ops.mesh.primitive_uv_sphere_add(segments=48,ring_count=20,radius=.032,location=(0,0,.05));dome=part(bpy.context.object,'Dust cap',spk,carbon);dome.scale.z=.55
for x in (-.074,.074):
    for y in (-.074,.074):
        disk('Rim mount',spk,(x,y,.034),.018,.068,ink)
        bolt(spk,x,y,.068,.007)
for i,color in enumerate((red,ink)):
    cable(['Speaker +','Speaker -'][i],[(.205+.018*i,-.11,.415),(.19,-.143,.435+.01*i),(.069,-.174+.012*i,.378),(-.077,-.177+.012*i,.371),(-.25,-.15+.012*i,.373),(-.325,-.117,.377+.01*i),(-.32,-.08,.388+.01*i)],color,157+i*2,.004)
# Key poses: preview the parts, lower boards and speaker, place the harnesses, then inspect.
for obj,delta,frame in [(main,(0,0,.121),38),(audio,(0,0,.148),43),(spk,(0,0,.12),48)]:
    animate(obj,frame,delta)
for i,desc in enumerate(('Parts','Mount','MIC','SPK input','Power and speaker','Check')):s.timeline_markers.new(desc,frame=36*i+1)

def aim(o,at):o.rotation_euler=(Vector(at)-o.location).to_track_quat('-Z','Y').to_euler()
bpy.ops.object.camera_add();cam=bpy.context.object;s.camera=cam;cam.data.type='ORTHO'
for f,loc,target,span in [(1,(1,-2.6,2.35),(.045,0,.32),1.84),(36,(.62,-2.7,2.75),(.045,0,.32),1.79),(71,(.35,-2.5,2.95),(.045,0,.32),1.77),(86,(.12,-.94,2.9),(.063,0,.396),.735),(142,(.12,-.80,2.9),(.063,0,.396),.735),(157,(.08,-1.25,2.8),(-.035,-.015,.38),.94),(180,(.08,-1.25,2.8),(-.035,-.015,.38),.94),(209,(1.4,-2.8,2.1),(.054,0,.29),1.73),(216,(1.4,-2.8,2.1),(.054,0,.29),1.73)]:
    cam.location=loc;aim(cam,target);cam.data.ortho_scale=span
    cam.keyframe_insert('location',frame=f);cam.keyframe_insert('rotation_euler',frame=f);cam.data.keyframe_insert('ortho_scale',frame=f)
for name,loc,size,power,col in [('Key',(-1,-1.5,2.4),1.6,87,(1,.89,.73)),('Fill',(1.55,-.1,1.65),1.4,38,(.74,.85,1)),('Rim',(-.16,1.25,1.3),1.2,54,(1,.94,.80))]:
    bpy.ops.object.light_add(type='AREA',location=loc);lamp=bpy.context.object;lamp.name=name;lamp.data.energy=power;lamp.data.size=size;lamp.data.color=col;aim(lamp,(0,0,.28))

def still(f,name):
    s.frame_set(f);s.render.filepath=str(out/name);bpy.ops.render.render(write_still=True)
if os.getenv('AUDIO_FRAMES'):
    work=Path(os.environ['AUDIO_FRAMES']).resolve();work.mkdir(exist_ok=True,parents=True)
    s.render.resolution_x=960;s.render.resolution_y=540;s.cycles.samples=2;s.cycles.max_bounces=2
    s.render.image_settings.file_format='JPEG';s.render.image_settings.quality=94
    s.render.filepath=str(work/'frame_');s.render.use_overwrite=True
    bpy.ops.render.render(animation=True)
    subprocess.run(['ffmpeg','-nostdin','-loglevel','error','-y','-framerate','12','-start_number','1','-i',str(work/'frame_%04d.jpg'),'-frames:v','216','-c:v','libx264','-pix_fmt','yuv420p','-crf','17','-movflags','+faststart',str(out/'wooden-dog-audio.mp4')],check=True)
else:
    still(216,'wooden-dog-audio.png');still(177,'wooden-dog-audio-detail.png')
    s.frame_set(216);s.render.filepath='//audio_';bpy.ops.wm.save_as_mainfile(filepath=str(out/'wooden-dog-audio.blend'),compress=True)
