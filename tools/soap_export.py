"""Re-export the five editable locomotion tracks while keeping every other clip."""
from pathlib import Path
import sys
import struct
import bpy
import numpy as np
from mathutils import Matrix

sys.path.insert(0, str(Path(__file__).resolve().parent))
from blender_rrmot import load_skeleton

model, bank, out = map(Path, sys.argv[sys.argv.index("--")+1:])
signature, parents, bind = load_skeleton(model.read_bytes())
rest = list(map(Matrix, bind))
rig = bpy.data.objects["Riders Sonic"]
scene = bpy.context.scene
data = bytearray(bank.read_bytes())
assert struct.unpack_from("<4sIII", data) == (b"RSK2", signature, 21, 14)
offset = 37
names = {1:"Walk", 2:"Run", 3:"Dash", 12:"Speedwalk", 13:"Jog"}
for slot in range(14):
    count, fps = struct.unpack_from("<If", data, offset)
    offset += 8
    if slot in names:
        assert count == 81 and fps == 60
        rig.animation_data.action = bpy.data.actions["RR • " + names[slot]]
        rotations, heights = [], []
        for frame in range(80):
            scene.frame_set(frame)
            row = []
            for i in data[16:37]:
                p = rig.pose.bones[f"Joint {i}"]
                q = (rest[parents[i]].inverted() @ rest[i]).to_quaternion() @ p.matrix_basis.to_quaternion()
                row.append([q.x, q.y, q.z, q.w])
            rotations.append(row)
            heights.append(rig.location.z)
        rotations.append(rotations[0])
        heights.append(heights[0])
        assert np.isfinite(rotations).all() and np.max(np.abs(heights)) < .5
        q = np.array(rotations, "<f4")
        original = np.frombuffer(data, "<f4", count*84, offset).reshape(count,21,4)
        q[(q*original).sum(-1)<0] *= -1
        print(names[slot], "largest quaternion component change", np.abs(q-original).max())
        data[offset:offset+count*340] = q.tobytes() + np.array(heights, "<f4").tobytes()
    offset += count*340
assert offset == len(data)
out.write_bytes(data)
