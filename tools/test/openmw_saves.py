"""Every OpenMW save in a folder loaded by the game's PC build, and what it holds then compared with what OpenMW wrote:
items, skills, attributes, quests, journal, topics, the dead, factions, globals. The saves are only read.

    VITAWIND_OPENMW_SAVES=<folder with a folder for each character> python tools/test/openmw_saves.py --data out/vita/world

A character with a disease can differ in Fatigue: OpenMW lets Resist Magicka weaken it and rolls it, the game takes its least.
"""
import argparse
import collections
import os
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "convert"))
import ess
import esscells

SAVES = Path(os.environ.get("VITAWIND_OPENMW_SAVES", ""))
DATA = ROOT / "out/vita/world"
CASE = ROOT / "tools/test/cases/zz-openmw-save.txt"
SD = ROOT / "build/native/sd/data/vitawind"


def recs(d):
    o=0
    while o+16<=len(d):
        t,n,a,b=struct.unpack_from("<4sIII",d,o); yield t.decode("latin1"),d[o+16:o+16+n]; o+=16+n
def subs(b):
    o=0
    while o+8<=len(b):
        t,n=struct.unpack_from("<4sI",b,o); yield t.decode("latin1"),b[o+8:o+8+n]; o+=8+n
def rid(b):
    if not b: return ""
    t=b[0]
    if t==0: return ""
    if t==1: n=struct.unpack_from("<I",b,1)[0]; return b[5:5+n].decode("latin1")
    if t==2: return b[1:].decode("latin1")
    if t==4: return "gen:%d"%struct.unpack_from("<Q",b,1)[0]
    if t==6: return "ext:%d,%d"%struct.unpack_from("<ii",b,1)
    return "?%d:%s"%(t,b[1:].hex())


def check(omw,ours,quiet=False):
    d=open(omw,"rb").read(); R=list(recs(d)); g=esscells.read_engine_save(ours); bad=[]
    def eq(what,a,b,tol=0):
        ok=(abs(a-b)<=tol) if isinstance(a,(int,float)) and isinstance(b,(int,float)) else a==b
        if not ok: bad.append(f"{what}: OpenMW {a!r}, here {b!r}")
    play=[b for t,b in R if t=="PLAY"][0]; L=list(subs(play)); npc=[list(subs(b)) for t,b in R if t=="NPC_" and dict(subs(b))["NAME"].lower()==b"\x02player"][0]
    H=dict(subs([b for t,b in R if t=="SAVE"][0])); st=g["stats"]
    eq("name",H["PLNA"].rstrip(b"\0").decode(),st["name"]); eq("level",struct.unpack("<i",H["PLLE"])[0],st["level"])
    # inventory
    i=[k for k,(a,_) in enumerate(L) if a=="ICNT"][0]+1; inv=collections.Counter(); cur=None
    while L[i][0] not in("EQIP","SELE","FACT","DISP","STBA"):
        a,v=L[i]
        if a=="FRMR": cur=None
        elif a=="NAME" and cur is None: cur=rid(v).lower(); inv[cur]+=1
        elif a=="NAM9" and cur: inv[cur]+=struct.unpack("<i",v)[0]-1
        elif a=="LOCA": i+=1
        i+=1
    norm=lambda s: s.replace("omw_p_","gen:").replace("omw_i_","gen:").replace("omw_s_","gen:")
    mine=collections.Counter()
    for o in g["inventory"]: mine[norm(o["id"])]+=o["count"]
    for k in set(inv)|set(mine):
        if inv[k]!=mine[k]: bad.append(f"item {k}: OpenMW {inv[k]}, here {mine[k]}")
    nitems=len(inv)
    # stats
    k=i; vals=[]
    while L[k][0]!="AISE":
        if L[k][0]=="STBA": vals.append([struct.unpack("<f",L[k][1])[0],None])
        elif L[k][0]=="STCU": vals[-1][1]=struct.unpack("<f",L[k][1])[0]
        k+=1
    races={r["id"].lower():r for p in [1] for r in esscells.read_json(f"{DATA}/game_races.json")["races"]}
    classes={c["id"].lower():c for c in esscells.read_json(f"{DATA}/game_classes.json")["classes"]}
    sk=[s.get("specialization",-1) for s in esscells.read_json(f"{DATA}/game.json")["skills"]]
    c=st.get("custom_class") or classes[st["class"].lower()]
    A,S=ess.creation_stats(races[st["race"].lower()],c,st["female"],sk)
    # (OpenMW's base has the fortifies of abilities in it; here they go on top)
    SP=esscells.read_json(f"{DATA}/game_spells.json")["spells"]
    for a,v in npc:
        x=SP.get(rid(v).lower()) if a=="NPCS" else None
        if x and x["type"]==1:
            for e in x["effects"]:
                if e["effect"]==79: A[e["attribute"]]+=e["min"]
                elif e["effect"]==83: S[e["skill"]]+=e["min"]
    for n in range(27): eq(f"skill {n}",vals[n][0],S[n]+st["skill_bonus"][n],.51)
    for n in range(8): eq(f"attribute {n}",vals[27+n][0],A[n]+st["attr_bonus"][n],.51)
    if abs(vals[37][0]-st["bars"][5])>1.1: print("   fatigue: OpenMW attrs",[v[0] for v in vals[27:35]],"stored",vals[37][0],"| creation",A,"bonus",st["attr_bonus"],"sign",st["birthsign"],"here",st["bars"][5])
    eq("health max",round(vals[35][0],1),round(st["bars"][1],1),.2); eq("magicka max",vals[36][0],st["bars"][3],1.1); eq("fatigue max",vals[37][0],st["bars"][5],1.1)
    eq("health",vals[35][1] if vals[35][1] is not None else vals[35][0],st["bars"][0],4)
    # quests, journal, topics, the dead, factions, globals
    q={rid(dict(subs(b))["YETO"]).lower():struct.unpack("<i",dict(subs(b))["QSTA"])[0] for t,b in R if t=="QUES"}
    for n,v in q.items(): eq(f"quest {n}",v,g["journal_index"].get(n))
    fin={rid(dict(subs(b))["YETO"]).lower() for t,b in R if t=="QUES" and dict(subs(b)).get("QFIN")==b"\1"}
    eq("quests finished",sorted(fin),sorted(g["quests_finished"]))
    J=[dict(subs(b)) for t,b in R if t=="JOUR"]; J0=[j for j in J if struct.unpack("<i",j["JETY"])[0]==0]
    eq("journal entries",len(J0),len(g["journal"])); z=sum(1 for e in g["journal"] if e["index"]==0)
    for a,b in zip(J0,g["journal"]): 
        if rid(a["YETO"]).lower()!=b["quest"]: bad.append("journal order"); break
    T={rid(v).lower() for t,b in R if t=="DIAS" for a,v in subs(b) if a=="TOPI"}; m=T-set(g["topics"])
    if m: bad.append(f"topics missing {sorted(m)[:6]}")
    dc={}; 
    for t,b in R:
        if t=="DCOU":
            for a,v in subs(b):
                if a=="ID__": who=rid(v).lower()
                else: dc[who]=struct.unpack("<i",v)[0]
    for n,v in dc.items(): eq(f"dead {n}",v,g["dead_counts"].get(n))
    f=None; rk={}
    for a,v in L[i:k]:
        if a=="FACT": f=rid(v).lower()
        elif a=="FARA": rk[f]=struct.unpack("<i",v)[0]
    eq("faction ranks",rk,{a:b for a,b in g["faction_ranks"].items()})
    G={rid(dict(subs(b))["NAME"]).lower():struct.unpack("<f",dict(subs(b))["FLTV"])[0] for t,b in R if t=="GLOB"}
    moving={"gamehour","random100","dayspassed","day","month","year"}
    for n,v in G.items():
        if n not in moving and n in g["globals"] and abs(v-g["globals"][n])>.01: bad.append(f"global {n}: OpenMW {v}, here {g['globals'][n]}")
    sp={rid(v).lower() for a,v in npc if a=="NPCS"}; have={norm(s) for s in st["spells"]}
    print(("ok   " if not bad else "DIFF ")+str(Path(omw).relative_to(SAVES)),f"| items {nitems}, quests {len(q)} ({len(fin)} finished), journal {len(J0)} ({z} without a stage), topics {len(T)}, dead {len(dc)}, spells {len(have)} of {len(sp)} (the rest: race and sign: {sorted(sp-have)[:4]})")
    for b in bad[:14]: print("      ",b)
    return not bad


def main():
    global DATA
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--data", type=Path, default=DATA)
    a = ap.parse_args()
    DATA = a.data.resolve()
    saves = sorted(SAVES.glob("*/*.omwsave")) if os.environ.get("VITAWIND_OPENMW_SAVES") else []
    if not saves:
        sys.exit("No saves: set VITAWIND_OPENMW_SAVES to a folder with a folder of .omwsave files for each character")
    good = 0
    try:
        for p in saves:
            name = str(p.relative_to(SAVES))[:-8].replace(" ", "%")
            CASE.write_text(f"# start: Seyda Neen\n1 0 0 0 0 MSG\n0.5 0 0 0 0 LOAD:omw/{name}\n0.1 0 0 0\n")
            subprocess.run([sys.executable, "tools/test/run_test.py", CASE.stem, "--native", "--data", str(DATA), "--start",
                            "Seyda Neen"], cwd=ROOT, capture_output=True)
            log = (SD / "log.txt").read_bytes().decode("latin-1")
            if "save: loaded ux0:data/openmw" not in log:
                print("NOT LOADED", name, [x for x in log.split("\n") if "openmw save" in x][-2:])
                continue
            good += check(str(p), str(SD / "save.json"))
    finally:
        CASE.unlink(missing_ok=True)
    print(f"{good} of {len(saves)} the same in every number checked")
    return good != len(saves)


if __name__ == "__main__":
    sys.exit(main())
