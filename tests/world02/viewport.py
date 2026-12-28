"""Drive a saved Atlas with physical Scene pointer events, without preselection."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import tempfile

from PIL import Image
from harbour import CELLS, run


def launch(editor, project, out, api, size, route):
    out.mkdir(exist_ok=True, parents=True)
    env = dict(JUDAS_GRAPHICS=api, JUDAS_EDITOR_AUTOTEST=str(out / "view"),
               JUDAS_EDITOR_AUTOTEST_COMMANDS=route)
    if size == "1920x1080":
        env["JUDAS_EDITOR_AUTOTEST_1080"] = "1"
    with tempfile.TemporaryDirectory(dir=out) as profile:
        for k in ("CONFIG", "DATA", "CACHE", "STATE"):
            env[f"XDG_{k}_HOME"] = str(Path(profile) / k.lower())
        data = run(out, "editor", [editor, project], env)
    assert "[drawable] " + size in data and ("renderer=Vulkan" in data) == (api == "vulkan")
    assert "FAIL" not in data and "[editor navigation]" in data
    return data


def silhouette(out, rect, label, axes):
    # Reconstruct the Atlas rays independently of the editor picker. At
    # this distance neither all-green land nor a blue sphere suffices.
    import numpy as np
    x, y, w, h = rect
    with Image.open(out / ("view." + label + ".png")) as shot:
        image = np.asarray(shot.convert("RGB").crop((x,y,x+w,y+h)))
    eye, right, up = np.array(axes).reshape(3,3)
    v, u = np.ogrid[:h,:w]
    x = u+.5-w/2
    y = h/2-v-.5
    distance = x*x+y*y
    radius = min(w,h)*.42
    inside = distance < (.95*radius)**2
    outside = (distance > (1.07*radius)**2) & (v>55) & (v<h-52) & (u>12) & (u<w-12)
    r,g,b = image.transpose((2,0,1)).astype(int)
    sky = (b>170)&(b>g+14)&(g>r+25)
    ground = (g>r)&(b>15)&(b<170)&(g>=b)
    water = (b>g)&(b<183)&(b>r+7)
    coverage = (ground|water)[inside].mean()
    background = sky[outside].mean()
    assert coverage>.93 and background>.94, (label,coverage,background)

    # The two authored bands of atlas.py cross the sea at -9 m. Restrict
    # classification to the central disc and away from the shallow margins,
    # where a single pixel can straddle several metres of shore.
    sample = distance < (.28*h)**2
    vv,uu = np.where(sample)
    xy = np.array([x[0,uu],y[vv,0]])*(2*math.tan(math.pi/6)/h)
    rays = np.cross(up,right)[:,None]+np.array([right,up]).T@xy
    lengths = (rays*rays).sum(axis=0)
    offset = (rays*eye[:,None]).sum(axis=0)
    radius = 16384.
    sea = radius-9
    t = (-offset-np.sqrt(offset**2-lengths*(eye@eye-sea**2)))/lengths
    a,b,c = eye[:,None]+rays*t
    phase = (a+b-c)*math.pi*11.5/((math.sqrt(.75)-.5)*sea)
    altitude = 9*np.sin(phase)-4.5*np.sin(2*phase)
    deep = water[sample][altitude < -10.5].mean()
    land = ground[sample][altitude > -6].mean()
    assert deep>.85 and land>.93, (label,deep,land)
    return dict(deep_water=float(deep),dry_land=float(land),disc=float(coverage),sky=float(background),
                samples=int(sample.sum()))


def samples(data, out):
    rect = list(map(int,re.search(r"^\[Scene\] (.*)$",data,re.M)[1].split()))
    rows = [list(map(float,r.split())) for r in re.findall(r"^\[Globe\] (.*)$",data,re.M)]
    assert rows and rows[-1][0] >= 465
    axes = {label: list(map(float,cam.split())) for label,cam in
            re.findall(r"^\[Orbit\] (\w+) (.*)$",data,re.M)}
    sea = {label: silhouette(out,rect,label,axes[label]) for label in ("orbit","far","return","home")}
    (out/"sea.json").write_text(json.dumps(sea,indent=2))
    print(out.name,"sea and land",sea,flush=True)
    x, y, w, h = rect
    for label in ("entry","landing","focus","harbour"):
        with Image.open(out / ("view."+label+".png")) as shot:
            area = shot.convert("RGB").crop((x+w//6,y+h//5,x+5*w//6,y+5*h//6))
            colours = area.getcolors(area.width*area.height)
            assert sum(n for n,(r,g,b) in colours if g > r+8 and g > b+5) > area.width*area.height*.4
            if label in ("entry","harbour"):
                # Both close views must actually recover the road and ponds.
                assert sum(n for n,(r,g,b) in colours if 32<r<86 and abs(g-r)<16 and abs(g-b)<22) > 7000
                assert sum(n for n,(r,g,b) in colours if b>70 and b-r>40 and g-r>27 and b>g) > 6000
    assert "clicking the Harbour marker visits the authored road: PASS" in data
    # Whole editor-frame deltas, with screenshots and their next frames
    # outside the measured ranges. These are short interaction checks.
    result = {}
    for label, start, end in (("wheel",39,76),("idle",81,114),("orbit",123,146)):
        t = [r[-1] for r in rows if start <= r[0] <= end]
        assert len(t) == end-start+1
        result[label] = dict(intervals=t, p50_p95_p99_max=[
            round(sorted(t)[math.ceil(len(t)*q)-1],3) for q in (.50,.95,.99,1)])
    (out / "timing.json").write_text(json.dumps(result,indent=2))
    print(out.name, {k:v["p50_p95_p99_max"] for k,v in result.items()}, flush=True)


def inventory(root):
    return {str(f.relative_to(root)): hashlib.sha256(f.read_bytes()).hexdigest()
            for f in root.rglob("*") if f.is_file()}


def create(editor, project, out, api, size):
    # Never save over the review owner's original Atlas. One small derived
    # scene is writable for this run and a fresh editor process reopens it.
    out.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        example = Path(tmp) / "Atlas"
        shutil.copytree(project.parent,example)
        scene = example / "Scenes/Atlas.judas"
        data = launch(editor, example/project.name, out, api, size, "atlas-create")
        ids = re.findall(r"^\[New site\] ([01]) (\d+) ([a-f0-9]{64})$", data, re.M)
        assert len(ids)==6 and len(set(t[1] for t in ids))==6
        assert all(sum(n==i for n,_,_ in ids)==3 for i in "01")
        assert data.count("both painted hills retained: PASS")==2
        assert data.count("Apply created independent pond and bed: PASS")==2
        saved = inventory(example)
        assert saved["Scenes/Atlas.judas"] != hashlib.sha256((project.parent/"Scenes/Atlas.judas").read_bytes()).hexdigest()
        assert scene.is_file()
        again = launch(editor, example/project.name, out/"cold", api,size,"atlas-reopen")
        assert "both new sites reopen" in again and inventory(example)==saved
        (out/"result.json").write_text(json.dumps(dict(features=ids,inventory=saved), indent=2))
        print(api, size, "two authored and reopened sites", ids, flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("project", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--cell", type=int, choices=range(4))
    parser.add_argument("--create",action="store_true",help="Sculpt and build on two sides of Atlas")
    args = parser.parse_args()
    project = args.project.resolve()
    assert project.is_file() and project.name == "Atlas.judasproj"
    before = inventory(project.parent)
    for i, (api,size) in enumerate(CELLS):
        if args.cell is not None and i != args.cell:
            continue
        out = args.out.resolve() / (api+size)
        if args.create:
            create(args.build.resolve()/"judas_editor",project,out,api,size)
        else:
            data = launch(args.build.resolve()/"judas_editor",project,out,api,size,"atlas-wheel")
            samples(data,out)
        assert inventory(project.parent) == before


if __name__ == "__main__":
    main()
