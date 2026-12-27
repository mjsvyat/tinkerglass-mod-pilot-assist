"""The world from the drone's camera, by Blender: an independent check of scene.c's projection, and a background to
see the overlay on. blender -b -P test/blender.py -- FOLDER (with frame.c's frames.json and *.rgba)
SPDX-License-Identifier: AGPL-3.0-or-later"""
import bpy, json, math, os, random, sys
import numpy as np
from mathutils import Matrix, Vector
from bpy_extras.object_utils import world_to_camera_view

D = sys.argv[sys.argv.index("--") + 1]
J = json.load(open(os.path.join(D, "frames.json")))
bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene
sc.render.engine = "CYCLES"; sc.cycles.samples = 24; sc.cycles.use_denoising = True; sc.cycles.max_bounces = 3
sc.render.resolution_x, sc.render.resolution_y, sc.render.resolution_percentage = 1920, 1080, 100
sc.view_settings.view_transform = "Standard"
random.seed(4)

def mat(name, rgb, emit=0):
    m = bpy.data.materials.new(name); m.use_nodes = True
    b = m.node_tree.nodes["Principled BSDF"]; b.inputs["Base Color"].default_value = (*rgb, 1); b.inputs["Roughness"].default_value = 0.9
    if emit: b.inputs["Emission Color"].default_value = (*rgb, 1); b.inputs["Emission Strength"].default_value = emit
    return m
def add(mesh_op, material, **kw):
    mesh_op(**kw); o = bpy.context.object; o.data.materials.append(material); return o

w = bpy.data.worlds.new("w"); sc.world = w; w.use_nodes = True
w.node_tree.nodes["Background"].inputs[0].default_value = (0.42, 0.62, 0.85, 1); w.node_tree.nodes["Background"].inputs[1].default_value = 0.8
bpy.ops.object.light_add(type="SUN", rotation=(0.7, 0.3, 0.5)); bpy.context.object.data.energy = 3

g = mat("grass", (0.12, 0.2, 0.06)); nt = g.node_tree
noise = nt.nodes.new("ShaderNodeTexNoise"); noise.inputs["Scale"].default_value = 0.15; noise.inputs["Detail"].default_value = 8
ramp = nt.nodes.new("ShaderNodeValToRGB"); ramp.color_ramp.elements[0].color = (0.07, 0.13, 0.03, 1); ramp.color_ramp.elements[1].color = (0.24, 0.26, 0.1, 1)
geo = nt.nodes.new("ShaderNodeNewGeometry")
nt.links.new(geo.outputs["Position"], noise.inputs["Vector"]); nt.links.new(noise.outputs["Fac"], ramp.inputs["Fac"]); nt.links.new(ramp.outputs["Color"], nt.nodes["Principled BSDF"].inputs["Base Color"])
add(bpy.ops.mesh.primitive_plane_add, g, size=4000)
leaf, bark, white = mat("leaf", (0.05, 0.12, 0.03)), mat("bark", (0.1, 0.06, 0.03)), mat("flag", (0.85, 0.25, 0.05))
path = [Vector(p) for p in J["path"]]
for _ in range(170):
    a, r = random.uniform(0, 2 * math.pi), random.uniform(0, 260)
    x, y = r * math.cos(a), 45 + r * math.sin(a)
    if min((Vector((x, y, 0)) - Vector((p.x, p.y, 0))).length for p in path[::20]) < 11: continue
    h = random.uniform(5, 11)
    add(bpy.ops.mesh.primitive_cylinder_add, bark, radius=0.2, depth=h * 0.5, location=(x, y, h * 0.25))
    add(bpy.ops.mesh.primitive_ico_sphere_add, leaf, subdivisions=2, radius=h * 0.3, location=(x, y, h * 0.65)).scale.z = 1.3
for i in range(200, 850, 90):                      # flags on the ground below the path
    add(bpy.ops.mesh.primitive_cone_add, white, radius1=0.5, depth=2.5, location=(path[i].x, path[i].y, 1.25))

line = bpy.data.curves.new("true", "CURVE"); line.dimensions = "3D"; line.bevel_depth = 0.05
sp = line.splines.new("POLY"); pts = path[100:]; sp.points.add(len(pts) - 1)
for q, p in zip(sp.points, pts): q.co = (*p, 1)
true = bpy.data.objects.new("true", line); line.materials.append(mat("true", (1, 0.75, 0), 4)); sc.collection.objects.link(true)

cam = bpy.data.objects.new("cam", bpy.data.cameras.new("cam")); sc.collection.objects.link(cam); sc.camera = cam
cam.data.clip_end = 5000; cam.data.sensor_fit = "HORIZONTAL"
rot = lambda deg, axis: Matrix.Rotation(math.radians(deg), 4, axis)

def picture(file):
    im = bpy.data.images.load(file); a = np.empty(1920 * 1080 * 4, np.float32); im.pixels.foreach_get(a); bpy.data.images.remove(im)
    return a.reshape(1080, 1920, 4)[::-1, :, :3].copy()
def save(a, file):
    im = bpy.data.images.new("o", 1920, 1080); b = np.ones((1080, 1920, 4), np.float32); b[..., :3] = a[::-1]
    im.pixels.foreach_set(b.ravel()); im.filepath_raw = file; im.file_format = "PNG"; im.save(); bpy.data.images.remove(im)

for s in J["shots"]:
    px = 960 if s["wide"] else 720
    # turned as a body turns: heading, then pitch, then roll; the camera is tilted up in it
    cam.matrix_world = Matrix.Translation(s["at"]) @ rot(-s["heading"], "Z") @ rot(s["pitch"], "X") @ rot(s["roll"], "Y") @ rot(s["tilt"], "X") @ rot(90, "X")
    cam.data.angle = 2 * math.atan(960 / (px / math.tan(math.radians(110.4 / 2))))
    bpy.context.view_layer.update()
    worst = 0
    for i, x, y in s["seen"]:
        v = world_to_camera_view(sc, cam, path[i * 2])
        if abs(x) < 6000 and abs(y) < 6000: worst = max(worst, math.hypot(v.x * 1920 - x, (1 - v.y) * 1080 - y))
    print(f"CHECK {s['name']}: {len(s['seen'])} points, Blender and scene.c differ by {worst:.3f} px at most")
    o = np.fromfile(os.path.join(D, s["name"] + ".rgba"), np.uint8).reshape(1080, 1920, 4).astype(np.float32) / 255
    rgb, al = o[..., 2::-1], o[..., 3:]
    for check in ((0, 1) if s["name"] == "trail" else (0,)):
        true.hide_render = not check; cam.data.clip_start = 6 if check else 0.1        # not the line that goes through the camera
        if s["video"]:
            sc.render.filepath = os.path.join(D, "bg.png"); bpy.ops.render.render(write_still=True); a = picture(sc.render.filepath)
            if not s["wide"]: a[:, :240] = a[:, 1680:] = 0
        else: a = np.zeros((1080, 1920, 3), np.float32) + 0.03
        save(a * (1 - al) + rgb * al, os.path.join(D, s["name"] + ("_check" if check else "") + ".png"))
