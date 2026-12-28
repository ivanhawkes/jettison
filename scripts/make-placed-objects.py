# Makes levels of placed objects over the 8 km ground (make-wide-ground.py), for J192's measurements: hard links of its content
# with N objects of 100 models in the 12 clusters loaded about (60, 60), 40 of a hundred in one of them.
#
#   python3 scripts/make-placed-objects.py <repository> <out> <N>...
import json,os,random,re,shutil,subprocess,sys
from pathlib import Path
repo,out=Path(sys.argv[1]),Path(sys.argv[2]); os.chdir(repo)
text=(repo/"scripts/make-wide-ground.py").read_text(); counts=[int(n) for n in sys.argv[3:]]
sys.argv=["x"]; exec(compile(text[:text.index("def way(")],"ground","exec"))
wide=repo/"build/wide-ground/content"
BASES=["crate","road/post","road/barrier","road/kerb","landforms/boulder-1","landforms/boulder-2"]
near=[(r,c) for r in range(-2,2) for c in range(-2,2)]
def reach(r,c):
    dx=max(c*1024-60,60-(c+1)*1024,0); dz=max(r*1024-60,60-(r+1)*1024,0); return math.hypot(dx,dz)
loaded=[rc for rc in near if reach(*rc)<=1250]; print(len(loaded),"clusters loaded")
for n in counts:
    to=out/f"stress-{n}"; shutil.rmtree(to,ignore_errors=True); subprocess.run(["cp","-al",wide,to],check=True)
    (to/"models/stress").mkdir()
    for m in range(100):
        base=BASES[m%len(BASES)]
        for end in (".glb",".meshlets"): shutil.copy(wide/f"models/{base}{end}",to/f"models/stress/m-{m:02}{end}")
    rng=random.Random(192); groups={}
    share={rc:int(n*.4) if rc==(0,0) else int(n*.6/(len(loaded)-1)) for rc in loaded}
    (to/"groups/stress").mkdir()
    for (r,c),many in share.items():
        lines=["version: 3","entities:",'  - {"id": "place"}']
        for i in range(many):
            x,z=rng.uniform(4,1020),rng.uniform(4,1020); a=rng.uniform(0,360); y=float(height_at(np.float64(c*1024+x),np.float64(r*1024+z)))
            s=round(rng.uniform(.7,1.3),3)
            lines.append("  - "+json.dumps({"id":f"o-{i}","parent":"place","transform":{"translation":[round(x,3),round(y,3),round(z,3)],"rotation":[0.0,round(a,2),0.0],"scale":[s,s,s]},"mesh":{"model":f"models/stress/m-{rng.randrange(100):02}.glb"}}))
        path=f"groups/stress/r{r}-c{c}.yaml"; (to/path).write_text("\n".join(lines)+"\n"); groups[(r,c)]=path
    index=to/"defs/terrain/hills.yaml"; t=index.read_text(); index.unlink()
    parts=re.split(r"(?m)^(?=  - row: )",t)
    for k,p in enumerate(parts[1:],1):
        r,c=int(re.search(r"- row: (-?\d+)",p)[1]),int(re.search(r"column: (-?\d+)",p)[1])
        if (r,c) in groups: parts[k]=re.sub(r"(?m)^    groups: \[.*\]$",f"    groups: [{groups[(r,c)]}]",p,count=1); assert groups[(r,c)] in parts[k]
    index.write_text("".join(parts))
    up=lambda x,z: float(height_at(np.float64(x),np.float64(z)))
    def seq(name,s): (to/f"cinematics/{name}.sequence.yaml").write_text("version: 1\nshots:\n"+s)
    seq("stress-still",f"  - {{duration: 600, rail: [[60.0, {up(60,60)+25:.1f}, 60.0]], lookAt: [512, {up(512,512):.1f}, 512], fov: [60]}}\n")
    seq("stress-come",f"  - {{duration: 20, easing: linear, rail: [[3400.0, 220, 512.0], [2150.0, 220, 512.0]], lookAt: [512, 20, 512], fov: [60]}}\n"
                      f"  - {{duration: 10, easing: linear, rail: [[2150.0, 220, 512.0], [2650.0, 220, 512.0]], lookAt: [512, 20, 512], fov: [60]}}\n")
    print(n,sum(share.values()),"objects",to)
