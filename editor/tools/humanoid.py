"""在导入时把以人形语义骨骼定义的共享动作烘焙到目标 GLB。"""
import json
import math
import struct
from mathutils import Quaternion, Vector

ALIASES = {
    "Hips": ["C_Hip_a", "Pelvis"], "Chest": ["C_Spine_c","Spine2","Spine"],
    "Head": ["C_Head_a"], "Neck": ["C_Neck_a"],
}
for side in ("Left","Right"):
    for role, target in (("Arm","UpperArm"),("ForeArm","Forearm"),("Hand","Hand"),
                         ("UpLeg","UpperLeg"),("Leg","Foreleg"),("Foot","Foot")):
        ALIASES[side+role] = [side[0]+"_"+target+"_a",side+target]

def pose(name, t):
    wave = math.sin(2*math.pi*t)
    pulse = math.sin(math.pi*t)
    result = {"Chest":(2*wave,0,0),"Head":(-wave,0,0)}
    lift = 0.005*wave
    for side, sign in (("Left",1),("Right",-1)):
        swing = sign*wave
        result[side+"Arm"] = (0,0,0)
        result[side+"ForeArm"] = (-12,0,0)
        if name in ("Walk","Run"):
            speed = 1 if name=="Walk" else 1.55
            result["Chest"] = (7*speed,10*wave,0)
            result[side+"Arm"] = (swing*28*speed,0,0)
            result[side+"ForeArm"] = (-18*speed*speed,0,0)
            bend = max(0,sign*math.cos(2*math.pi*t))
            result[side+"UpLeg"] = (-speed*(27*swing+14*bend),0,0)
            result[side+"Leg"] = (speed*(5+37*bend),0,0)
            result[side+"Foot"] = (-speed*13*bend,0,0)
            lift = -0.026*speed*math.cos(4*math.pi*t)
        elif name.startswith("Jump"):
            bend = pulse if name!="Jump" else 0.55+0.35*sign
            result[side+"UpLeg"] = (-38*bend,0,0)
            result[side+"Leg"] = (64*bend,0,0)
            result[side+"Arm"] = (-50*bend,0,sign*22*bend)
            lift = -0.12*bend if name!="Jump" else 0
        elif name.startswith("Swim"):
            result["Hips"] = (75 if name=="Swim" else 14,0,0)
            result["Head"] = (-32,0,0)
            result[side+"Arm"] = (-80+70*swing,0,sign*35)
            result[side+"UpLeg"] = (18*swing,0,0)
        elif name in ("Attack","Attack2","Heavy","SpellCast"):
            strike = math.sin(2*math.pi*t)
            result["Chest"] = (12*pulse,40*strike,0)
            if side=="Right" or name in ("Heavy","SpellCast","Attack2"):
                result[side+"Arm"] = (-118*pulse-38*strike,sign*40*strike,sign*15*pulse)
                result[side+"ForeArm"] = (-12-36*pulse,0,0)
        elif name == "CombatWound":
            result["Chest"] = (-22*pulse,0,5*pulse)
        elif name == "Death":
            result["Hips"] = (-85*t*t,0,0)
            lift = -0.83*t*t
    return result,lift

def bake(path, profile):
    raw = path.read_bytes()
    length = struct.unpack_from("<I",raw,12)[0]
    doc = json.loads(raw[20:20+length])
    data = bytearray(raw[28+length:])
    nodes = doc["nodes"]
    parent = {c:i for i,n in enumerate(nodes) for c in n.get("children",[])}
    lookup = {nodes[i]["name"].split(":")[-1].lower():i for i in doc["skins"][0]["joints"]}
    mapping = {}
    for role, aliases in ALIASES.items():
        specified = profile.get("bones",{}).get(role)
        if specified and specified.lower() not in lookup:
            raise ValueError("骨骼不存在 " + specified)
        for key in [specified,role]+aliases:
            if key and key.lower() in lookup:
                mapping[role] = lookup[key.lower()]
                break
    if len(set(mapping.values())) != len(mapping):
        raise ValueError("多个角色部位映射到了同一骨骼")
    if not {"Hips","Chest","LeftArm","RightArm","LeftUpLeg","RightUpLeg"} <= mapping.keys():
        raise ValueError("人形映射不完整，请在导入配置中指定 bones")
    def rest(i):
        x,y,z,w = nodes[i].get("rotation",[0,0,0,1])
        return Quaternion((w,x,y,z))
    def frame(i):
        return frame(parent[i]) @ rest(parent[i]) if i in parent else Quaternion()
    def accessor(values, kind):
        start = len(data)
        for value in values:
            data.extend(struct.pack("<"+"f"*len(value), *value))
        doc["bufferViews"].append(dict(buffer=0,byteOffset=start,byteLength=len(data)-start))
        entry = dict(bufferView=len(doc["bufferViews"])-1, componentType=5126,count=len(values),type=kind)
        if kind=="SCALAR":
            entry.update(min=values[0],max=values[-1])
        doc["accessors"].append(entry)
        return len(doc["accessors"])-1
    clips = {"Stand":2.4,"Walk":0.94,"Run":0.65,"Jump":0.7,"JumpStart":0.2,"JumpEnd":0.24,
             "Swim":1.2,"SwimIdle":2,"Attack":0.44,"Attack2":0.48,"Heavy":0.72,
             "SpellCast":1.0,"CombatWound":0.3,"Death":1.1}
    doc["animations"] = []
    for name,duration in clips.items():
        count = max(8,round(duration*24))
        times = accessor([[duration*j/count] for j in range(count+1)],"SCALAR")
        animation = dict(name=name,channels=[],samplers=[])
        def channel(index, target, samples, kind):
            animation["channels"].append(dict(sampler=len(animation["samplers"]),target=dict(node=index,path=target)))
            animation["samplers"].append(dict(input=times,output=accessor(samples,kind),interpolation="LINEAR"))
        keys = [pose(name,j/count) for j in range(count+1)]
        for role,index in mapping.items():
            basis = frame(index)
            if role=="Hips":
                origin = Vector(nodes[index].get("translation",[0,0,0]))
                scale = 1
                ancestor = index
                while ancestor in parent:
                    ancestor = parent[ancestor]
                    scale *= nodes[ancestor].get("scale",[1,1,1])[1]
                channel(index,"translation",[origin+basis.inverted() @ Vector((0,lift/scale,0)) for _,lift in keys],"VEC3")
            if role not in keys[0][0]:
                continue
            correction = Quaternion()
            if role in ("LeftArm","RightArm") and role.replace("Arm","ForeArm") in mapping:
                child = mapping[role.replace("Arm","ForeArm")]
                direction = frame(child) @ Vector(nodes[child]["translation"])
                correction = direction.rotation_difference(Vector((0.22 if role=="LeftArm" else -0.22,-1,0)))
            samples = []
            for angles,_ in keys:
                q = Quaternion()
                for axis,angle in zip(((1,0,0),(0,1,0),(0,0,1)),angles[role]):
                    q = Quaternion(axis,math.radians(angle)) @ q
                rot = (basis.inverted() @ q @ correction @ basis @ rest(index)).normalized()
                samples.append([rot.x,rot.y,rot.z,rot.w])
            channel(index,"rotation",samples,"VEC4")
        doc["animations"].append(animation)
    doc["buffers"][0]["byteLength"] = len(data)
    encoded = json.dumps(doc,separators=(",",":")).encode()
    encoded += b" "*(-len(encoded)%4)
    path.write_bytes(struct.pack("<4sIII4s",b"glTF",2,len(encoded)+len(data)+28,len(encoded),b"JSON")
                     +encoded+struct.pack("<I4s",len(data),b"BIN\0")+data)
    return {k:nodes[v]["name"] for k,v in mapping.items()}
