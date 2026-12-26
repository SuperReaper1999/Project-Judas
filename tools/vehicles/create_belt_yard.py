#!/usr/bin/env python3
"""Create a standalone sampled-belt yard from the ordinary six-wheel crawler."""
import argparse
import re
import shutil
import tempfile
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[2] / "projects" / "construction_crawler"


def yard_scene(text):
    # Keep the original carrier, graph, roller geometry and lever bindings. Add two
    # inboard lower-run sampling stations to each bank, one per end suspension.
    def wheel(match):
        block = match.group()
        mount = re.search(r"^  wheel\.mount \S+ \S+ (\S+)$", block, re.M)
        if not mount:
            return block
        offset = float(mount[1]) / 2
        if offset:
            block = block.replace("  wheel.radius", f"  wheel.beltSampleOffset {offset:g}\n  wheel.radius")
        return block

    text = re.sub(r"^object \d+ .*?^end$", wheel, text, flags=re.M | re.S)
    original = re.search(r'^object 1 "Yard surface"\n.*?^end$', text, re.M | re.S).group()
    if original.count("26 .35 32") != 2 or "position 0 -.35 -6" not in original:
        raise ValueError("unexpected crawler yard floor dimensions or position")
    next_id = int(re.search(r"^  next-id (\d+)$", text, re.M)[1])

    def beam(section_id, name, z):
        block = original.replace('1 "Yard surface"', f'{section_id} "{name}"')
        block = block.replace("26 .35 32", "4 .015 .025")
        block = block.replace("position 0 -.35 -6", f"position 0 -.015 {z:g}")
        return block.replace("render.color .46 .40 .31", "render.color .76 .54 .17")

    # The four opt-in stations can engage the tops of two 5 cm crossbars.
    # Once it drives off, the yard floor is 3 cm below the beam tops.
    sections = [original.replace("position 0 -.35 -6", "position 0 -.38 -6"),
                beam(next_id, "Front span beam", -.37), beam(next_id + 1, "Rear span beam", .37)]
    return text.replace(original, "\n\n".join(sections)).replace(f"next-id {next_id}\n", f"next-id {next_id + 2}\n").replace(
        'name "Construction Crawler Yard"', 'name "Sampled Belt Yard"')


def yard_driver(script, scene):
    # Count actual loaded contacts on the generated bars. On level ground the
    # ordinary six-wheel load count alone looks identical to the original yard.
    beams = re.findall(r'^object (\d+) "(?:Front|Rear) span beam"$', scene, re.M)
    predicate = "return state && state.contact && state.normalForce > 0;"
    if len(beams) != 2 or script.count(predicate) != 1 or "Loaded rollers" not in script:
        raise ValueError("expected two span beams and the original contact display")
    return (script.replace(predicate, "return state && state.contact && state.normalForce > 0 &&\n"
                           f"                    (state.contactEntityId === '{beams[0]}' || state.contactEntityId === '{beams[1]}');")
            .replace("Loaded rollers", "On bars")
            .replace("CRAWLER YARD   /   Electric site dumper", "SAMPLED BELT YARD   /   Yellow bars"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path)
    target = parser.parse_args().destination.absolute()
    if target.exists() or target.is_symlink():
        parser.error("use a new destination directory")
    if target.resolve().is_relative_to(SOURCE.resolve()):
        parser.error("choose a location outside the original crawler project")
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=target.parent) as staging:
        project = Path(staging) / "project"
        shutil.copytree(SOURCE / "Assets", project / "Assets")
        (project / "Scenes").mkdir()
        scene = yard_scene((SOURCE / "Scenes/yard.judas").read_text())
        (project / "Scenes/yard.judas").write_text(scene)
        driver = project / "Assets/Scripts/levers.js"
        driver.write_text(yard_driver(driver.read_text(), scene))
        settings = (SOURCE / "Crawler_Yard.judasproj").read_text()
        (project / "Belt_Yard.judasproj").write_text(settings.replace("Construction Crawler Yard", "Sampled Belt Yard"))
        project.rename(target)
    print(target / "Belt_Yard.judasproj")


if __name__ == "__main__":
    main()
