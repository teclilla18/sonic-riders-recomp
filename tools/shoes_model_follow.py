"""The joint list (motion-map.ini "follow" lines) of a model exported by tools/shoes_model_blender.py: every joint of
its bip_* armature named to the joint of the racer skeleton whose turn it takes (docs/notes/running-shoes.md).

    python tools/shoes_model_follow.py <character.glb> <out motion-map.ini>
"""
import json
import struct
import sys


def node(n):
    side = 0 if n.endswith("_L") or "_L." in n else 1 if n.endswith("_R") or "_R." in n else -1
    b = n.lower()
    # a second naming (Hips / Spine / UpperArm_L ...)
    if b.startswith("shoulder"): return (30, 40)[side]
    if b.startswith("upperarm"): return (31, 41)[side]
    if b.startswith(("forearm", "elbow")): return (32, 42)[side]
    if b.startswith(("hand", "wrist", "thumb", "index", "middle", "ring", "pinky")) and side >= 0: return (33, 43)[side]
    if b.startswith(("thigh", "knee")): return (60, 65)[side]
    if b.startswith(("calf", "socks")): return (61, 66)[side]
    if b.startswith("foot"): return (62, 67)[side]
    if b.startswith("toe"): return (63, 68)[side]
    if b == "spine": return 6
    if b == "spine1": return 8
    if b in ("neck", "head") or b.startswith(("hair", "lip", "teeth", "eyelid", "eyelash", "brow")): return 9
    if b.startswith("bip_collar"): return (30, 40)[side]
    if b.startswith("bip_upperarm"): return (31, 41)[side]
    if b.startswith("bip_lowerarm"): return (32, 42)[side]
    if b.startswith(("bip_hand", "bip_index", "bip_middle", "bip_pinky", "bip_thumb", "bip_ring")): return (33, 43)[side]
    if b.startswith("bip_hip"): return (60, 65)[side]
    if b.startswith("bip_knee"): return (61, 66)[side]
    if b.startswith("bip_foot"): return (62, 67)[side]
    if b.startswith("bip_toe") or "toe_" in b: return (63, 68)[side]
    if b == "bip_spine_0": return 6
    if b == "bip_spine_1": return 7
    if b == "bip_spine_2": return 8
    if b in ("bip_neck", "bip_head") or b.startswith(("ear", "mouth", "tongue", "ponytail", "eye", "backhair", "cheek")): return 9
    return 5   # pelvis, dress, hip helpers, tail


def main():
    d = open(sys.argv[1], "rb").read()
    j = json.loads(d[20:20 + struct.unpack_from("<I", d, 12)[0]])
    names = [j["nodes"][i]["name"] for i in j["skins"][0]["joints"]]
    pairs = ["%d:%d" % (i, node(n)) for i, n in enumerate(names)]
    with open(sys.argv[2], "w", newline="\n") as f:
        f.write("# every joint takes the turn of a joint of the racer skeleton; its own bone lengths are kept\n")
        for k in range(0, len(pairs), 24):
            f.write("follow = " + " ".join(pairs[k:k + 24]) + "\n")
        f.write("follow_bones = own\n")
    print(len(pairs), "joints")


if __name__ == "__main__":
    main()
