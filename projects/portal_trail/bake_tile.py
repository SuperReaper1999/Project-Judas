"""Offline WMP tile_0_0 map baker. Requires NumPy and pycairo on the authoring host.

The generated game never opens a GLB, contacts a map service, or needs these modules.
Read the geometry in WMP's own metre coordinates, with north going up on the map.
"""
import hashlib
import json
import math
from pathlib import Path
import struct

import cairo
import numpy as np


def check(condition, message):
    if not condition:
        raise ValueError(message)


def projection(root):
    config = json.loads((root / "inputs/aoi_config.json").read_text())
    tiles = json.loads((root / "inputs/tiles_registered.json").read_text())["tiles"]
    check(any(t["col"] == 0 and t["row"] == 0 for t in tiles), "tile_0_0 is not registered")
    tile = root / "final_outputs/tiles/tile_0_0"
    info = json.loads((tile / "terrain/tile_0_0_manifest.json").read_text())
    bounds = info["real_world_bbox_local_metres"]
    lon, lat = config["LON0"], config["LAT0"]
    east_scale = 111320 * math.cos(math.radians(lat))
    actual = [bounds[k] for k in ("minx", "miny", "maxx", "maxy")]
    expected = [(config["WEST"] - lon) * east_scale, (config["SOUTH"] - lat) * 111320,
                (config["EAST"] - lon) * east_scale, (config["NORTH"] - lat) * 111320]
    check(info["tile_id"] == "tile_0_0" and all(abs(a - b) < .01 for a, b in zip(actual, expected)),
          "the WMP origin, orientation and registered tile must agree to 1 cm")
    west, south, east, north = actual
    check(400 < east - west < 1200 and 400 < north - south < 1200, "unexpected survey extent")
    return tile, info, dict(lon=lon, lat=lat, eastScale=east_scale, northScale=111320,
                            min=dict(x=west, z=-north), max=dict(x=east, z=-south))


def meshes(filename, bounds, requested):
    """Decode only the ordinary non-interleaved triangle lists emitted by WMP."""
    raw = filename.read_bytes()
    magic, version, size, n, tag = struct.unpack_from("<4sIII4s", raw)
    check((magic, version, size, tag) == (b"glTF", 2, len(raw), b"JSON"), filename)
    doc = json.loads(raw[20:20+n])
    length, tag = struct.unpack_from("<I4s", raw, 20+n)
    check(tag == b"BIN\0" and 28+n+length == size, filename)
    data = memoryview(raw)[28+n:]

    def array(index, kind):
        spec = doc["accessors"][index]
        view = doc["bufferViews"][spec["bufferView"]]
        dtype = {5123: "<u2", 5125: "<u4", 5126: "<f4"}[spec["componentType"]]
        check(view.get("buffer", 0) == 0 and not view.get("byteStride") and spec["type"] == kind
              and not spec.get("sparse") and (kind == "VEC3") == (dtype == "<f4"), filename)
        count = spec["count"] * (3 if kind == "VEC3" else 1)
        offset = spec.get("byteOffset", 0)
        check(0 <= offset <= view["byteLength"] - count * np.dtype(dtype).itemsize, filename)
        return np.frombuffer(data, dtype=dtype, count=count, offset=view.get("byteOffset", 0) + offset)

    # In these GLBs the node transforms change Z-up to Y-up for display.
    # Positions in the buffers are already absolute local east/north/elevation.
    for node in doc["nodes"]:
        if "mesh" not in node:
            check(not any(k in node for k in ["matrix", "rotation", "translation", "scale"]), filename)
            continue
        mesh = doc["meshes"][node["mesh"]]
        name = mesh["name"]
        if not requested(name):
            continue
        check(np.allclose(node["matrix"], [1, 0, 0, 0, 0, 0, -1, 0, 0, 1, 0, 0, 0, 0, 0, 1]), filename)
        for primitive in mesh["primitives"]:
            check(primitive.get("mode", 4) == 4, filename)
            vertices = array(primitive["attributes"]["POSITION"], "VEC3").reshape(-1, 3)
            indices = array(primitive["indices"], "SCALAR").reshape(-1, 3)
            for start in range(0, len(indices), 65536):
                xy = vertices[indices[start:start+65536], :2]
                west, south, east, north = bounds
                x, y = xy[:, :, 0], xy[:, :, 1]
                keep = ((x.max(1) >= west) & (y.max(1) >= south) &
                        (x.min(1) <= east) & (y.min(1) <= north))
                if keep.any():
                    yield name, xy[keep].copy()


def rgb(code):
    return [int(code[i:i+2], 16) / 255 for i in (0, 2, 4)]


def terrain(tile, info, width, height):
    data = info["heightmap"]
    n = data["resolution"]
    check(n == 513, "unexpected elevation grid")
    samples = np.fromfile(tile / "terrain/tile_0_0_heightmap.raw", dtype="<u2").reshape(n, n)[::-1]
    low, high = data["real_global_min_elevation_m"], data["real_global_max_elevation_m"]
    elevation = low + samples.astype(np.float32) * ((high - low) / 65535)
    # Derive relief and two-metre contours directly from the elevation grid.
    x, y = np.linspace(0, n-1, width), np.linspace(0, n-1, height)
    rows = np.array([np.interp(x, np.arange(n), row) for row in elevation])
    field = np.array([np.interp(y, np.arange(n), col) for col in rows.T]).T
    dy, dx = np.gradient(field)
    light = np.clip((dy + dx) * 55, -6, 9) + (np.abs(field % 2 - 1) < .036) * 6
    pixels = np.empty((height, width, 4), dtype=np.uint8)
    pixels[:, :, :3] = np.array([48, 33, 20]) + light[:, :, None]
    pixels[:, :, 3] = 255
    return cairo.ImageSurface.create_for_data(pixels, cairo.FORMAT_ARGB32, width, height)


def bake(root, destination):
    tile, info, geo = projection(root)
    bounds = tuple(info["real_world_bbox_local_metres"][k] for k in ("minx", "miny", "maxx", "maxy"))
    west, south, east, north = bounds
    width, height = round((east-west)*2), round((north-south)*2)
    surface = terrain(tile, info, width, height)
    pen = cairo.Context(surface)
    pen.scale(width/(east-west), -height/(north-south))
    pen.translate(-west, -north)
    pen.set_antialias(cairo.ANTIALIAS_NONE)
    pen.set_line_join(cairo.LINE_JOIN_ROUND)
    counts, hashes, paths = {}, {}, []

    def layer(source, requested, color, edge=None):
        hashes[source.name] = hashlib.sha256(source.read_bytes()).hexdigest()
        for name, xy in meshes(source, bounds, requested):
            if name.startswith("pedestrian_surface"):
                paths.append(xy.mean(1))
            # Consistent winding avoids holes when roofs or canopies overlap.
            a, b = xy[:, 1]-xy[:, 0], xy[:, 2]-xy[:, 0]
            normal = a[:, 0]*b[:, 1] - a[:, 1]*b[:, 0]
            xy[normal < 0] = xy[normal < 0, ::-1, :]
            xy = xy[np.abs(normal) > .00001]
            if not len(xy):
                continue
            counts[source.stem] = counts.get(source.stem, 0) + len(xy)
            for p, q, r in xy.tolist():
                pen.move_to(*p)
                pen.line_to(*q)
                pen.line_to(*r)
                pen.close_path()
            if edge:
                pen.set_source_rgb(*rgb(edge[0]))
                pen.set_line_width(edge[1])
                pen.stroke_preserve()
            shade = color(name) if callable(color) else color
            pen.set_source_rgba(*rgb(shade[:6]), int(shade[6:] or 'ff', 16)/255)
            pen.fill()

    outputs = root / "final_outputs"
    layer(outputs / "greatfield_landuse.glb", lambda _: True,
          lambda n: "19544ba6" if "grass" in n else "24354ba3")
    layer(outputs / "greatfield_water.glb", lambda _: True, "146181")
    layer(tile / "greatfield_pitches.glb", lambda n: "markings" in n, "609885", ("427764", .85))
    layer(tile / "greatfield_trees_vom.glb", lambda n: "canopies" in n, "1b6155", ("153f40", 1.6))
    layer(outputs / "merged_roads.glb", lambda n: n == "merged_roads", "4a6582", ("162c44", 2.2))
    layer(outputs / "greatfield_pedestrian_paths.glb", lambda n: n.startswith("pedestrian_"),
          "74afa9", ("385e6b", .7))
    layer(tile / "merged_buildings_final.glb", lambda n: "roofs" in n or "gap_buildings" in n,
          "32495f", ("122337", 1.35))
    layer(tile / "greatfield_park_features.glb", lambda _: True, "b1d3bd")
    # Small georeferenced registration crosses every 100 m.
    pen.set_antialias(cairo.ANTIALIAS_DEFAULT)
    pen.set_line_width(.8)
    pen.set_source_rgba(.61, .87, .99, .46)
    for x in range(math.ceil(west/100)*100, int(east), 100):
        for y in range(math.ceil(south/100)*100, int(north), 100):
            pen.move_to(x-3, y)
            pen.line_to(x+3, y)
            pen.move_to(x, y-3)
            pen.line_to(x, y+3)
    pen.stroke()
    check(all(name in counts for name in ("merged_roads", "greatfield_pedestrian_paths",
                                           "merged_buildings_final", "greatfield_trees_vom")),
          "missing tile geometry")
    surface.write_to_png(str(destination))
    return geo, np.vstack(paths), dict(tile="tile_0_0", extent=geo, surfaces=counts, inputs=hashes,
                                      pixels=[width, height], mapSha256=hashlib.sha256(destination.read_bytes()).hexdigest())
