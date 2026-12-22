"""The shaders the package carries (vita/shaders), so that a player's Vita needs no shader compiler: what is missing, and how to
get it. The pixel shaders are written by the game as it needs them (source/platform/combinershader.hpp); the PC build notes
every one it is asked for:

    VITAWIND_SHADERS=out/vita/cg python tools/test/run_native_all.py ...     # (or a few cases that show the new thing)
    python tools/vita/shaders.py out/vita/cg              # which of them vita/shaders lacks, and files there for nothing
    python tools/vita/shaders.py out/vita/cg --send       # the missing ones to the Vita (VITA_HOST): start the game once there
    python tools/vita/shaders.py out/vita/cg --fetch      # compiled, back into vita/shaders
"""
import argparse
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SHIPPED = ROOT / "vita" / "shaders"
COMPILE = "ux0:/data/vitawind/compile"


def fnv1a(data):
    h = 2166136261
    for b in data:
        h = (h ^ b) * 16777619 & 0xFFFFFFFF
    return h


def wanted(folder):
    """{the compiled file's name: (the shader's name, its Cg)} of everything the game can ask for."""
    out = {}
    cg = ROOT / "source/platform/vita/shaders"
    sources = {p.stem: p.read_bytes() for p in sorted(cg.glob("*.cg"))}
    world = sources["world_v"]
    for name, defs in (("world_skin_v", b"#define SKIN 1\n"), ("world_gamma_v", b"#define GAMMA 1\n"),
                       ("world_skin_gamma_v", b"#define SKIN 1\n#define GAMMA 1\n")):
        sources[name] = defs + world
    for p in sorted(Path(folder).glob("pixel_*.cg")):
        sources[p.stem] = p.read_bytes()
    for name, text in sources.items():
        out[f"{name}-{fnv1a(text):08x}.gxp"] = (name, text)
        if name.endswith("_f"):
            # (and compiled the fast way, filed under another hash: gxm.cpp programFrom)
            out[f"{name}-{fnv1a(text) ^ 0x5ad0f457:08x}.gxp"] = (name, text)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("folder", type=Path)
    ap.add_argument("--send", action="store_true")
    ap.add_argument("--fetch", action="store_true")
    a = ap.parse_args()
    want = wanted(a.folder)
    have = {p.name for p in SHIPPED.glob("*.gxp")}
    missing = sorted(set(want) - have)
    print(f"{len(want)} shaders wanted, {len(want) - len(missing)} in {SHIPPED.relative_to(ROOT)}; missing: {missing or 'none'}")
    print("there for nothing:", sorted(have - set(want)) or "none")
    if not (a.send or a.fetch) or not missing:
        return
    sys.path.insert(0, str(ROOT / "tools" / "vita"))
    import deploy
    ftp = deploy.connect()
    if a.send:
        deploy.make_folder(ftp, COMPILE)
        for n in missing:
            deploy.send(ftp, want[n][1], f"{COMPILE}/{want[n][0]}.cg")
        print(f"{len(missing)} sent: start Vita-Wind once, then --fetch")
    else:
        got = 0
        for n in missing:
            b = []
            try:
                ftp.retrbinary(f"RETR /ux0:/data/vitawind/shaders/{n}", b.append)
            except Exception as e:
                print(f"  {n}: {e}")
                continue
            (SHIPPED / n).write_bytes(b"".join(b))
            got += 1
        for name in deploy.listing(ftp, COMPILE) or {}:
            deploy.remove(ftp, f"{COMPILE}/{name}")
        print(f"{got} of {len(missing)} fetched")


if __name__ == "__main__":
    main()
