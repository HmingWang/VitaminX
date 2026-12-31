"""由编辑器在独立 Blender 后台进程中调用，不修改源文件。"""
import bpy
import json
import sys
from pathlib import Path

source, output, cache, profile = map(Path, sys.argv[sys.argv.index("--") + 1:])
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=str(source), use_anim=False)
rigs = [obj for obj in bpy.context.scene.objects if obj.type == 'ARMATURE']
if len(rigs) != 1:
    raise ValueError("需要一副已蒙皮的角色骨架")
rig = rigs[0]
meshes = [obj for obj in bpy.context.scene.objects if obj.type == 'MESH']
textures = source.parent / "Textures"
files = sorted(textures.glob("*.dds"))
config = json.loads(profile.read_text(encoding="utf-8-sig")) if profile.exists() else {}
slots = config.get("materials", {})
limit = config.get("size", 512)
if limit not in (256,512,1024,2048,4096):
    raise ValueError("贴图上限必须为 256 至 4096 之间的二次幂")
if not slots and any(f.name.endswith("_BodyA_Cout.dds") for f in files):
    # 缺少材质槽的分件模型按几何部位分配，可在项目内覆盖。
    parts = ["Hair", "BodyB", "BodyA", "Head", "Eye", "Eye", "Eye",
             "Head", "Mouth", "BodyC", "BodyC"]
    for index, part in enumerate(parts):
        candidates = [f for f in files if f.name.endswith("_"+part+"_Cout.dds")
                      or f.name.endswith("_"+part+"_C.dds") or f.name.endswith("_"+part+"_Player_C.dds")]
        if candidates:
            albedo = candidates[0]
            normal = albedo.name.replace("_Cout.", "_Nout.").replace("_C.", "_N.")
            slots["Submesh_"+str(index)] = {"color":albedo.name, "normal":normal if (textures/normal).exists() else "",
                                             "roughness":0.62, "metallic":0.0}
for part in meshes:
    if not part.data.materials and part.name not in slots:
        slots[part.name] = {"color":"","normal":"","roughness":0.65,"metallic":0.0}
if not profile.exists():
    profile.write_text(json.dumps({"materials":slots,"size":limit,"lod_ratio":1.0}, indent=2), encoding="utf-8")

images = {}
def image_node(nt, name, normal):
    if Path(name).name != name:
        raise ValueError("贴图必须位于模型的 Textures 目录")
    if name not in images:
        image = bpy.data.images.load(str(textures / name))
        if normal:
            image.colorspace_settings.name = 'Non-Color'
        if max(image.size) > limit:
            factor = limit / max(image.size)
            image.scale(*(max(1, int(v*factor)) for v in image.size))
        image.file_format = 'PNG'
        image.filepath_raw = str(cache.parent / (cache.stem + "-" + Path(name).stem + ".png"))
        image.save()
        images[name] = image
    tex = nt.nodes.new('ShaderNodeTexImage')
    tex.image = images[name]
    return tex.outputs['Color']

points = []
for obj in meshes:
    # 每个网格保持独立材质，避免合并后骨骼调色板溢出。
    if obj.name in slots or not obj.data.materials:
        spec = slots.get(obj.name, {})
        mat = bpy.data.materials.new(obj.name)
        if bpy.app.version < (5, 0, 0):
            mat.use_nodes = True
        nt = mat.node_tree
        bsdf = nt.nodes.get("Principled BSDF")
        bsdf.inputs["Roughness"].default_value = spec.get("roughness",0.65)
        bsdf.inputs["Metallic"].default_value = spec.get("metallic",0.0)
        if spec.get("color"):
            nt.links.new(image_node(nt,spec["color"],False),bsdf.inputs["Base Color"])
        if spec.get("normal"):
            normal = nt.nodes.new("ShaderNodeNormalMap")
            nt.links.new(image_node(nt,spec["normal"],True),normal.inputs["Color"])
            nt.links.new(normal.outputs["Normal"],bsdf.inputs["Normal"])
        obj.data.materials.clear()
        obj.data.materials.append(mat)
    # 导入时选定目标细节级别，在副本上按比例减面并保留蒙皮顶点组。
    ratio = float(config.get("lod_ratio",1.0))
    if not 0.05 <= ratio <= 1.0:
        raise ValueError("lod_ratio 应位于 0.05 到 1.0 之间")
    if ratio < 1 and len(obj.data.polygons)>1000:
        bpy.context.view_layer.objects.active = obj
        modifier = obj.modifiers.new("细节级别","DECIMATE")
        modifier.ratio = ratio
        bpy.ops.object.modifier_move_to_index(modifier=modifier.name,index=0)
        bpy.ops.object.modifier_apply(modifier=modifier.name)
        # 减面可能合并顶点组，导出前重新限制并归一化权重。
        if obj.vertex_groups:
            bpy.ops.object.vertex_group_limit_total(group_select_mode='ALL',limit=8)
            bpy.ops.object.vertex_group_normalize_all(group_select_mode='ALL',lock_active=False)
    world = obj.matrix_world
    points.extend(world @ v.co for v in obj.data.vertices)
# 按模型正面轮廓生成轻量资产缩略图。
thumb = bytearray([30,40,54]*256)
height = max(v.z for v in points)-min(v.z for v in points)
bottom = min(v.z for v in points)
for v in points:
    x,y = int(8+v.x*15/height),15-int((v.z-bottom)*15/height)
    if 0 <= x < 16 and 0 <= y < 16:
        pos = (y*16+x)*3
        thumb[pos:pos+3] = bytes([125,192,240])
cache.write_bytes(thumb)
if 'FINISHED' not in bpy.ops.export_scene.gltf(filepath=str(output),export_format='GLB',
        export_animations=False,export_skins=True,export_influence_nb=8,
        export_vertex_color='NONE',export_image_format='AUTO',export_yup=True):
    raise ValueError("导出角色失败")

# 只运行随编辑器发布的预设，项目文件仅提供数据。
if config.get("humanoid",True):
    import runpy
    library = runpy.run_path(str(Path(__file__).with_name("humanoid.py")))
    mapped = library["bake"](output,config)
    print("人形动画骨骼",mapped)
    if "bones" not in config:
        settings = json.loads(profile.read_text(encoding="utf-8-sig"))
        settings["bones"] = mapped
        profile.write_text(json.dumps(settings,indent=2,ensure_ascii=False),encoding="utf-8")
