#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.9"
# dependencies = ["pillow", "resvg-py"]
# ///
"""Generate native-tv/assets/app-icons/app-icons.pack from design/app-icons.json.

Fork: every icon sits on a tile in its brand's own colour (a two-stop
gradient, "bg"), the same size and padding, so each app is told apart at a
glance. A brand's logo is Dashboard Icons' or, where that logo would vanish on
its own colour, a mark drawn here ("svg", inline); "color" or "mask" flatten a
logo to one colour. LG's own apps and the Homebrew ones get a Material Design
glyph (assets/icons/material), white on a colour of their own: a "glyphs"
entry is a glyph name (the default tile) or {"glyph", "bg", "color"}. The squares have square corners: the screens that show them round
them. The daemon looks an app up by its id, then by its title, and serves the
app's own icon when the pack has neither (src/service/app_icons.cpp).

Two quiet styles go with the Calm theme ("styles"), each a pack of its own
beside the colourful one: on one dark grey tile, "white" draws every logo and
glyph in white, "tinted" in its brand's colour, lightened until it reads on the
grey. "ownColours" keeps a logo that is drawn in several colours as it is
(in light greys for "white"), and "quiet" holds what else a brand needs. A "glyphs"
entry with "quietOnly" is in these two packs alone: beside colourful tiles the app's
own icon does.

A fourth pack, "ios", is made of finished tiles: every PNG in design/app-icons-ios is one, named
after its key (tools/gen_app_icons.py --ready packs these alone and downloads nothing). What it
lacks the first pack gives.

Pack format: "NTVICONS 1\\n", one "key offset length\\n" line per icon with the
offset counted from the first data byte, an empty line, then the PNGs.
"""
import colorsys
import io
import json
import re
import sys
import tempfile
import urllib.request
from pathlib import Path

from PIL import Image, ImageChops, ImageStat

ROOT = Path(__file__).resolve().parents[1]
CONFIG = ROOT / "design" / "app-icons.json"
GLYPHS = ROOT / "assets" / "icons" / "material"
# Fork: whole tiles drawn here (design/app-icon-art/<name>.svg: background, light and glyph), used
# as they are by a "glyphs" entry {"art": name}.
ART = ROOT / "design" / "app-icon-art"
OUTPUT = ROOT / "assets" / "app-icons" / "app-icons.pack"
STYLE_OUTPUT = "app-icons-{style}.pack"
# Fork: finished tiles, one PNG for each key, packed as they are.
READY = ROOT / "design" / "app-icons-ios"
SOURCE_URL = "https://raw.githubusercontent.com/{repo}/{commit}/{path}"
# Rendered large and shrunk, so edges stay clean at the tile's size.
RENDER_PX = 512


def fetch_logo(source, name, cache):
    path = cache / (name + ".svg")
    if not path.exists():
        url = SOURCE_URL.format(repo=source["repo"], commit=source["commit"], path=source["path"].format(name=name))
        with urllib.request.urlopen(url, timeout=30) as response:
            path.write_bytes(response.read())
    return path.read_text(encoding="utf-8")


def render(svg):
    import resvg_py  # here, so that --ready does without it

    return Image.open(io.BytesIO(bytes(resvg_py.svg_to_bytes(svg_string=svg, width=RENDER_PX)))).convert("RGBA")


def shape(art, mask):
    """Where the glyph is: the logo's alpha, or, for a logo drawn on its own tile, the
    light marks on it ("light"), everything but its white marks ("dark") or its saturated
    ones ("vivid")."""
    alpha = art.getchannel("A")
    if mask == "vivid":
        _, saturation, value = art.convert("RGB").convert("HSV").split()
        vivid = ImageChops.multiply(saturation.point(lambda v: 255 if v > 90 else 0),
                                    value.point(lambda v: 255 if v > 120 else 0))
        return ImageChops.multiply(alpha, vivid)
    if mask == "light":
        # Stretched so the logo's own dark tile drops out entirely.
        return ImageChops.multiply(alpha, art.convert("L").point(lambda v: max(0, (v - 80) * 255 // 175)))
    if mask == "dark":
        red, green, blue = art.convert("RGB").split()
        return ImageChops.multiply(alpha, ImageChops.invert(ImageChops.darker(ImageChops.darker(red, green), blue)))
    return alpha


def background(spec, bg=None):
    """The tile: a square in `bg` ([top, bottom], or one colour), else the default dark one,
    a little lighter at the top."""
    size = spec["size"]
    if isinstance(bg, str):
        bg = [bg, bg]
    top, bottom = bg if bg else (spec["top"], spec["bottom"])
    fade = Image.linear_gradient("L").resize((size, size))  # black at the top, white at the bottom
    return Image.composite(Image.new("RGB", (size, size), bottom),
                           Image.new("RGB", (size, size), top), fade).convert("RGBA")


def tile(art, spec, fill, color=None, mask=None, bg=None):
    """The art, fitted to `fill` of the tile and centred. Its colours are kept unless `color`
    (or `mask`, which keeps only a logo's marks, in white) asks for one flat colour."""
    if mask:
        art.putalpha(shape(art, mask))
        color = color or "#FFFFFF"
    art = art.crop(art.getchannel("A").getbbox())
    if color:
        flat = Image.new("RGBA", art.size, color)
        flat.putalpha(art.getchannel("A"))
        art = flat
    box = round(spec["size"] * fill)
    art.thumbnail((box, box), Image.LANCZOS)
    canvas = background(spec, bg)
    canvas.alpha_composite(art, ((spec["size"] - art.width) // 2, (spec["size"] - art.height) // 2))
    out = io.BytesIO()
    canvas.convert("RGB").save(out, "PNG", optimize=True)
    return out.getvalue()


def channels(color):
    return tuple(int(color[index:index + 2], 16) for index in (1, 3, 5))


def lightened(color, lightest):
    """A brand's colour with at least `lightest` of HLS lightness, so it reads on a dark tile."""
    hue, lightness, saturation = colorsys.rgb_to_hls(*(value / 255 for value in channels(color)))
    return "#%02X%02X%02X" % tuple(
        round(value * 255) for value in colorsys.hls_to_rgb(hue, max(lightness, lightest), saturation))


def light_greys(art):
    """A logo of several colours in white and light greys: its darkest shade 168, its lightest 255."""
    grey, alpha = art.convert("L"), art.getchannel("A")
    solid = alpha.point(lambda v: 255 if v > 200 else 0)
    low, high = ImageStat.Stat(grey, solid).extrema[0]
    flat = high - low <= 24
    shades = grey.point(lambda v: 255 if flat else round(168 + 87 * min(1, max(0, (v - low) / (high - low)))))
    return Image.merge("RGBA", (shades, shades, shades, alpha))


def quiet_logo(brand, art, spec, style):
    """A brand's tile in a quiet style: the logo in white ("ink" the marks cut out of it) or in the
    brand's colour."""
    quiet = brand.get("quiet", {})
    white = "lightest" not in style
    fill = quiet.get("fill", brand.get("fill", spec["fill"]))
    ground = [style["top"], style["bottom"]]
    if "mark" in quiet:  # drawn in two flat colours: both change
        svg = brand["svg"].replace(quiet["mark"], "MARK").replace(quiet["ink"], style["ink"])
        return tile(render(svg.replace("MARK", "#FFFFFF" if white else quiet["tint"])), spec, fill, None, None, ground)
    if brand.get("ownColours"):
        return tile(light_greys(art) if white else art, spec, fill, None, None, ground)
    color = "#FFFFFF" if white else quiet.get("tint") or lightened(brand["bg"][0], style["lightest"])
    return tile(art, spec, fill, color, quiet.get("mask", brand.get("mask")), ground)


def quiet_art(svg, style):
    """A whole tile drawn here, in a quiet style: the ground dark grey without its light, the glyph
    white (its colours as light greys) or in what was the tile's colour."""
    ground = re.search(r'id="bg".*?stop-color="(#\w{6})".*?stop-color="(#\w{6})"', svg).groups()
    for old, new in zip(ground, (style["top"], style["bottom"])):
        svg = svg.replace('stop-color="%s"' % old, 'stop-color="%s"' % new, 1)
    head, glyph = svg.replace('stop-opacity="0.10"', 'stop-opacity="0"').split("<g filter", 1)
    if "lightest" not in style:
        def grey(match):
            red, green, blue = channels(match[2])
            level = round(150 + 105 * (.3 * red + .59 * green + .11 * blue) / 255)
            return '%s="#%02X%02X%02X"' % (match[1], level, level, level)
        glyph = re.sub(r'(fill|stroke)="(#\w{6})"', grey, glyph)
        at = head.index('id="gl"')
        head = head[:at] + re.sub(r'(stop-color)="(#\w{6})"', grey, head[at:])
    elif max(channels(ground[0])) - min(channels(ground[0])) >= 30:  # a grey tile's glyph stays white
        at = head.index('id="gl"')
        head = head[:at] + head[at:].replace("#FFFFFF", lightened(ground[0], style["lightest"]))
    return head + "<g filter" + glyph


def pack_ready(folder, output):
    """The pack of a folder of finished tiles (<key>.png)."""
    data, lines = bytearray(), []
    for path in sorted(folder.glob("*.png")):
        blob = path.read_bytes()
        with Image.open(io.BytesIO(blob)) as picture:
            if picture.size != (RENDER_PX, RENDER_PX) or picture.mode != "RGB":
                sys.exit("%s: not a square of %d without see-through parts" % (path.name, RENDER_PX))
        lines.append("%s %d %d\n" % (path.stem, len(data), len(blob)))
        data += blob
    output.write_bytes(b"NTVICONS 1\n" + "".join(lines).encode() + b"\n" + bytes(data))
    print("%s: %d icons, %d bytes" % (output.name, len(lines), output.stat().st_size))


def main():
    pack_ready(READY, OUTPUT.with_name(STYLE_OUTPUT.format(style="ios")))
    if "--ready" in sys.argv[1:]:
        return
    config = json.loads(CONFIG.read_text(encoding="utf-8"))
    write_pack(config, None, OUTPUT)
    for name, style in config["styles"].items():
        write_pack(config, style, OUTPUT.with_name(STYLE_OUTPUT.format(style=name)))


def write_pack(config, style, output):
    spec = config["tile"]
    cache = Path(tempfile.gettempdir()) / "nativetv-app-icon-sources"

    blobs = {}  # ("logo"|"glyph", source name) -> png bytes, so aliases share one
    for name in set(config["logos"].values()):
        brand = config["brands"][name]
        if "svg" in brand:
            svg = brand["svg"]
        else:
            source = config["sources"][brand["source"]]
            folder = cache / brand["source"]
            folder.mkdir(parents=True, exist_ok=True)
            svg = fetch_logo(source, brand["name"], folder)
        if style:
            blobs[("logo", name)] = quiet_logo(brand, render(svg), spec, style)
            continue
        blobs[("logo", name)] = tile(render(svg), spec, brand.get("fill", spec["fill"]), brand.get("color"),
                                     brand.get("mask"), brand.get("bg"))
    glyphs = {}
    for key, entry in config["glyphs"].items():
        if not style and isinstance(entry, dict) and entry.get("quietOnly"):
            continue
        name = json.dumps(entry, sort_keys=True)
        glyphs[key] = name
        if ("glyph", name) in blobs:
            continue
        entry = entry if isinstance(entry, dict) else {"glyph": entry}
        if "art" in entry:
            svg = (ART / (entry["art"] + ".svg")).read_text(encoding="utf-8")
            whole = render(quiet_art(svg, style) if style else svg).resize((spec["size"], spec["size"]), Image.LANCZOS)
            out = io.BytesIO()
            whole.convert("RGB").save(out, "PNG", optimize=True)
            blobs[("glyph", name)] = out.getvalue()
            continue
        art = render((GLYPHS / (entry["glyph"] + ".svg")).read_text(encoding="utf-8"))
        if style:
            color = "#FFFFFF" if "lightest" not in style or "bg" not in entry else lightened(entry["bg"][0], style["lightest"])
            blobs[("glyph", name)] = tile(art, spec, entry.get("fill", spec["glyphFill"]), color, None,
                                          [style["top"], style["bottom"]])
            continue
        blobs[("glyph", name)] = tile(art, spec, entry.get("fill", spec["glyphFill"]),
                                      entry.get("color", "#FFFFFF" if "bg" in entry else spec["glyphColor"]),
                                      None, entry.get("bg"))

    keys = {}
    for kind, table in (("logo", config["logos"]), ("glyph", glyphs)):
        for key, name in table.items():
            if key in keys:
                sys.exit("duplicate key " + key)
            keys[key] = (kind, name)

    data = bytearray()
    placed = {}
    lines = []
    for key in sorted(keys):
        source = keys[key]
        if source not in placed:
            placed[source] = (len(data), len(blobs[source]))
            data += blobs[source]
        lines.append("%s %d %d\n" % ((key,) + placed[source]))
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(b"NTVICONS 1\n" + "".join(lines).encode() + b"\n" + bytes(data))
    print("%s: %d keys, %d icons, %d bytes" % (output.name, len(keys), len(placed), output.stat().st_size))


if __name__ == "__main__":
    main()
