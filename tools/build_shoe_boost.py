"""Pack local movement cue recordings for the Running Shoe boost mixer."""
import argparse
import hashlib
from pathlib import Path
import struct
import wave

from build_air_jets import one, read


def build(root, out):
    cues = read(root, "Movement cues")
    index = {v["stream"]: v for v in read(root, "Waveform index")}
    data = bytearray(b"RBS1")
    for ids in [(60, 61), (62, 63), (64, 65), (76, 77), (160,), (86,)]:
        cue = "sd_airboost" if ids == (86,) else "sd_boost_run"
        tracks = cues[cue]
        if tracks["SequenceTable"]["NumTracks"] != len(tracks["tracks"]):
            raise ValueError(cue)
        parts = []
        for number in ids:
            entry = index[number]
            if number not in tracks["vgmstream matches"] or cue not in entry["cues"]:
                raise ValueError(f"Missing routing for {number}")
            with wave.open(str(one(root, Path(entry["file"]).name))) as w:
                pcm = w.readframes(w.getnframes())
                if w.getsampwidth() != 2 or hashlib.sha256(pcm).hexdigest() != entry["pcm_sha256"]:
                    raise ValueError(f"Check local recording {number}")
                loop = entry["loop"] or dict(start=0, end=0)
                header = (w.getframerate(), w.getnframes(), loop["start"], loop["end"], w.getnchannels())
                if parts and header != previous:
                    raise ValueError("Incompatible pair")
                previous = header
                parts.append(pcm)
        rate, frames, start, end, channels = header
        if channels * len(ids) > 2 or bool(end) != (ids[0] in (60, 64)):
            raise ValueError(ids)
        if len(parts) == 2:
            pcm = bytearray(frames * 4)
            for i, part in enumerate(parts):
                pcm[i*2::4], pcm[i*2+1::4] = part[::2], part[1::2]
        data += struct.pack("<5I", rate, frames, start, end, channels * len(ids))
        data += pcm
        print(cue, ids, header)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    build(args.work, args.out)
