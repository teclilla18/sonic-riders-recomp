"""Sonic Frontiers skeletons (.skl.pxd) and animations decoded by acl_dump -> joint names, parents, world matrices per frame."""
import struct
import numpy as np
def mat(t, q, s):
    x, y, z, w = q / np.linalg.norm(q); m = np.eye(4)
    m[:3, :3] = np.array([[1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)], [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)], [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)]]) * s
    m[:3, 3] = t; return m
def skeleton(path):
    d = open(path, "rb").read(); o = 0x40; q = lambda f, a: struct.unpack_from("<" + f, d, a)
    pp, n = q("QQ", o + 8); np_, _ = q("QQ", o + 0x28); tp, _ = q("QQ", o + 0x48)
    par = np.frombuffer(d, "<i2", n, o + pp).tolist(); names = []
    for i in range(n):
        a = o + q("Q", o + np_ + 16 * i)[0]; names.append(d[a:d.index(b"\0", a)].decode())
    T = np.frombuffer(d, "<f4", 12 * n, o + tp).reshape(n, 12)
    return names, par, T
def world(par, loc):
    W = []
    for i, p in enumerate(par): W.append(loc[i] if p < 0 else W[p] @ loc[i])
    return np.array(W)
def rest(sk): return world(sk[1], [mat(t[:3], t[4:8], t[8:11]) for t in sk[2]])
def clip(path, sk):
    d = open(path, "rb").read(); n, k, dur = struct.unpack_from("<iif", d, 0); a = np.frombuffer(d, "<f4", -1, 12).reshape(k, n, 10)
    return dur, np.array([world(sk[1], [mat(f[i, 4:7], f[i, :4], f[i, 7:10]) if i < n else mat(sk[2][i][:3], sk[2][i][4:8], sk[2][i][8:11]) for i in range(len(sk[0]))]) for f in a])
