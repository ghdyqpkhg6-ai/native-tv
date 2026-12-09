#!/usr/bin/env python3
"""
Fork tool: turn a folder of wallpapers into the files Native Tv Home's gallery reads.

The originals are only read. For each picture it writes, into the output folder:

  gNN.jpg        Fill: 1920x1080, cropped around the faces it finds (OpenCV), or else around the
                 most detailed part of the picture, so the subject stays on screen.
  gNN-fit.jpg    Fit: the whole picture within 1920x1080, its own aspect ratio kept. A portrait or
                 square picture (the ones Automatic shows over their blurred sides; landscapes it
                 shows as Fill) becomes a 1920x1080 canvas instead: the picture, continued to the
                 screen's edges by a blurred mirror of itself that darkens away from it, its inner
                 edges fading into that. gallery.json then gives 1920x1080 as its size: the centred
                 picture is the whole canvas. Like a Fill picture, the TV decodes it at 1600x900
                 (application.cpp, resolvePictures).
  gNN-blur.jpg   480x270, what Blur draws under the Fit picture: the picture blurred and darkened,
                 or for a canvas the canvas itself, small, so what shows through the canvas at the
                 wallpaper's opacity is the same picture in the same place. The TV scales it up on
                 the GPU, which costs nothing and stays smooth since it is blurred.
  gNN-thumb.jpg  352x198, the picture as Automatic shows it (Fill for landscape, the canvas for the
                 rest), for the gallery's tiles.
  gallery.json   id, name, size, orientation, tone, accent and focus point of each, and a revision.

Every file is a baseline JPEG of at most 1920x1080 and well under 5 MB, which is what the TV's
wallpaper route accepts. Ids are kept by file name across runs (from the previous gallery.json),
so the wallpaper chosen on the TV stays chosen when pictures are added.

    prepare-wallpapers.py <walls folder> <output folder>
    prepare-wallpapers.py --accents <output folder>

--accents measures the accent of each picture already in the output folder (from its Fill file)
and writes it into gallery.json, leaving the pictures and the revision as they are.
"""

import hashlib
import json
import sys
import zlib
from pathlib import Path

import colorsys

import numpy as np
from PIL import Image, ImageFilter, ImageOps

try:  # only the full build needs OpenCV (face detection); --accents does not
    import cv2
except ImportError:
    cv2 = None

SCREEN = (1920, 1080)
BLUR = (480, 270)
THUMB = (352, 198)
EXTENSIONS = {'.jpg', '.jpeg', '.png', '.webp', '.bmp'}
CASCADES = [cv2.data.haarcascades + name for name in
            ('haarcascade_frontalface_default.xml', 'haarcascade_profileface.xml')] if cv2 else []
# The TV app's own accent (design/tokens.json), for a picture with no colour to speak of.
DEFAULT_ACCENT = '#78AAFF'


def load(path):
    image = Image.open(path)
    image = ImageOps.exif_transpose(image)  # phone photos carry their rotation in EXIF
    if image.mode in ('RGBA', 'LA', 'P'):
        image = image.convert('RGBA')
        flat = Image.new('RGB', image.size, (0, 0, 0))
        flat.paste(image, mask=image.split()[3])
        return flat
    return image.convert('RGB')


def orientation(width, height):
    ratio = width / height
    if ratio >= 1.2:
        return 'landscape'
    if ratio <= 0.85:
        return 'portrait'
    return 'square'


def faces(image):
    """Face boxes as fractions of the picture."""
    scale = min(1.0, 1200 / max(image.size))
    small = image.resize((max(1, int(image.width * scale)), max(1, int(image.height * scale))))
    grey = cv2.equalizeHist(cv2.cvtColor(np.asarray(small), cv2.COLOR_RGB2GRAY))
    side = int(min(grey.shape) * 0.05)
    found = []
    for path in CASCADES:
        detector = cv2.CascadeClassifier(path)
        if detector.empty():
            continue
        for (x, y, w, h) in detector.detectMultiScale(grey, 1.1, 6, minSize=(side, side)):
            found.append((x / grey.shape[1], y / grey.shape[0], w / grey.shape[1], h / grey.shape[0]))
    return found


def salient_point(image):
    """Centre of the most distinctive part of the picture (spectral residual saliency)."""
    grey = np.asarray(image.convert('L').resize((64, 64)), dtype=np.float32)
    spectrum = np.fft.fft2(grey)
    log = np.log(np.abs(spectrum) + 1e-6)
    residual = log - cv2.blur(log, (3, 3))
    saliency = np.abs(np.fft.ifft2(np.exp(residual + 1j * np.angle(spectrum)))) ** 2
    saliency = cv2.GaussianBlur(saliency, (9, 9), 2.5)
    top = saliency >= np.quantile(saliency, 0.8)
    ys, xs = np.nonzero(top)
    weights = saliency[top]
    x = float((xs * weights).sum() / weights.sum() + 0.5) / 64
    y = float((ys * weights).sum() / weights.sum() + 0.5) / 64
    # Pulled towards the middle: saliency is a hint, not a certainty.
    return 0.5 + (x - 0.5) * 0.7, 0.5 + (y - 0.5) * 0.7


def focus_point(image):
    boxes = faces(image)
    if boxes:
        area = sum(w * h for _, _, w, h in boxes)
        x = sum((bx + w / 2) * w * h for bx, _, w, h in boxes) / area
        # A little above the faces' centre, so heads are not cut at the top.
        y = sum((by + h / 2) * w * h for _, by, w, h in boxes) / area - 0.02
        return x, y, len(boxes)
    x, y = salient_point(image)
    return x, y, 0


def crop_box(width, height, aspect, fx, fy):
    """The largest box of `aspect` inside the picture, centred on the focus as far as it can be."""
    if width / height > aspect:
        w, h = height * aspect, height
    else:
        w, h = width, width / aspect
    left = min(max(fx * width - w / 2, 0), width - w)
    top = min(max(fy * height - h / 2, 0), height - h)
    return (round(left), round(top), round(left + w), round(top + h))


def tone(image):
    """When the picture suits the screen: 'night' for dark ones (space, night skies), 'evening' for
    dim or warm ones (sunsets), 'day' for the rest. Measured on the picture Fill shows."""
    small = np.asarray(image.resize((64, 36)), dtype=np.float32)
    r, g, b = small[..., 0].mean(), small[..., 1].mean(), small[..., 2].mean()
    light = 0.2126 * r + 0.7152 * g + 0.0722 * b
    warmth = r - b
    if light < 60:
        return 'night', light, warmth
    if light < 105 or (warmth > 20 and light < 150):
        return 'evening', light, warmth
    return 'day', light, warmth


def accent(image):
    """The TV app's accent for the picture (focus halos, selections, progress): the hue that holds
    the most vivid colour, weighted by how saturated and bright each part is, then set light and
    fairly saturated so it reads on the app's deep glass. Grey pictures keep the app's own."""
    small = np.asarray(image.convert('RGB').resize((96, 54)), dtype=np.float32) / 255
    hsv = np.array([colorsys.rgb_to_hsv(*pixel) for pixel in small.reshape(-1, 3)])
    weight = hsv[:, 1] ** 2 * hsv[:, 2]
    if weight.sum() < 2:
        return DEFAULT_ACCENT
    bins = np.zeros(36)
    np.add.at(bins, (hsv[:, 0] * 36).astype(int) % 36, weight)
    smooth = bins + 0.5 * (np.roll(bins, 1) + np.roll(bins, -1))
    peak = int(smooth.argmax())
    near = np.abs(((hsv[:, 0] * 36 - peak + 18) % 36) - 18) <= 1.5
    angles = hsv[near, 0] * 2 * np.pi
    hue = (np.arctan2((np.sin(angles) * weight[near]).sum(), (np.cos(angles) * weight[near]).sum())
           / (2 * np.pi)) % 1
    red, green, blue = colorsys.hls_to_rgb(hue, 0.72, 0.78)
    return '#%02X%02X%02X' % (round(red * 255), round(green * 255), round(blue * 255))


def add_accents(out):
    index = out / 'gallery.json'
    gallery = json.loads(index.read_text(encoding='utf-8'))
    for item in gallery.get('items', []):
        item['accent'] = accent(Image.open(out / (item['id'] + '.jpg')))
        print('%s  %s  %s' % (item['id'], item['accent'], item.get('name', '')))
    index.write_text(json.dumps(gallery, indent=1), encoding='utf-8')
    print('%d accents written' % len(gallery.get('items', [])))


def fitted(width, height, box):
    scale = min(box[0] / width, box[1] / height)
    return max(1, round(width * scale)), max(1, round(height * scale))


def smootherstep(edge0, edge1, x):
    t = np.clip((x - edge0) / (edge1 - edge0), 0.0, 1.0)
    return t * t * t * (t * (t * 6 - 15) + 10)


def faded(image, fit_size, seed):
    """The whole picture centred on the screen, continued to the screen's edges by a blurred
    mirror of itself, its inner edges fading into that. Mirroring outwards from the picture's own
    edges (rather than blowing up its middle) is what makes the join disappear: the colours on
    both sides of it are the same, so the picture just turns softer and then darker."""
    width, height = SCREEN
    fit_w, fit_h = fit_size
    left, top = (width - fit_w) // 2, (height - fit_h) // 2

    # Backdrop, at quarter size (smooth, and fast): the picture mirrored out to the screen's
    # edges, blurred until the mirroring can't be seen.
    quarter = 4
    small_w, small_h = max(1, round(fit_w / quarter)), max(1, round(fit_h / quarter))
    small = np.asarray(image.resize((small_w, small_h), Image.LANCZOS), dtype=np.float32)
    pad_left, pad_top = round(left / quarter), round(top / quarter)
    pad_right = max(0, width // quarter - small_w - pad_left)
    pad_bottom = max(0, height // quarter - small_h - pad_top)
    # Only a thin strip is mirrored (64 px at full size); past it the edge colours carry on. A deep
    # mirror would bring the picture's subject into the sides (a planet on black gets ghost planets).
    strip = 16
    sides = [(pad_top, pad_bottom), (pad_left, pad_right)]
    mirror = [(min(a, strip), min(b, strip)) for a, b in sides]
    mirrored = np.pad(small, (*mirror, (0, 0)), mode='symmetric')
    rest = [(a - ma, b - mb) for (a, b), (ma, mb) in zip(sides, mirror)]
    mirrored = np.pad(mirrored, (*rest, (0, 0)), mode='edge')
    # Blurred more the further from the picture: beside it a soft continuation of it, towards the
    # screen's edges smooth light, without the streaks that carrying edge colours outwards leaves.
    extended = Image.fromarray(np.clip(mirrored, 0, 255).astype(np.uint8))
    near = np.asarray(extended.filter(ImageFilter.GaussianBlur(8)), dtype=np.float32)
    far = np.asarray(extended.filter(ImageFilter.GaussianBlur(26)), dtype=np.float32)
    qy, qx = np.mgrid[0:near.shape[0], 0:near.shape[1]].astype(np.float32)
    qdx = np.maximum(np.maximum(pad_left - qx, qx - (pad_left + small_w - 1)), 0)
    qdy = np.maximum(np.maximum(pad_top - qy, qy - (pad_top + small_h - 1)), 0)
    spread = smootherstep(0, 0.2 * near.shape[1], np.sqrt(qdx * qdx + qdy * qdy))[..., None]
    blended = near + (far - near) * spread
    backdrop = Image.fromarray(np.clip(blended + 0.5, 0, 255).astype(np.uint8))
    backdrop = backdrop.resize(SCREEN, Image.BICUBIC).filter(ImageFilter.GaussianBlur(3))
    back = np.asarray(backdrop, dtype=np.float32)

    # Away from the picture the backdrop darkens and loses some colour, so the eye stays on the
    # picture; at the join it is as bright as the picture itself. The corners darken a little more.
    ys, xs = np.mgrid[0:height, 0:width].astype(np.float32)
    dx = np.maximum(np.maximum(left - xs, xs - (left + fit_w - 1)), 0)
    dy = np.maximum(np.maximum(top - ys, ys - (top + fit_h - 1)), 0)
    away = smootherstep(0, 0.36 * width, np.sqrt(dx * dx + dy * dy))
    grey = back.mean(axis=2, keepdims=True)
    back = grey + (back - grey) * (1 - 0.35 * away)[..., None]
    corner = ((xs - width / 2) / (width / 2)) ** 2 * 0.55 + ((ys - height / 2) / (height / 2)) ** 2 * 0.45
    light = (1 - 0.5 * away) * (1 - 0.18 * np.clip(corner, 0, 1))
    back *= light[..., None]
    # A trace of grain, so the long dark gradients don't band once saved as JPEG.
    back += np.random.default_rng(seed).normal(0, 0.9, back.shape)

    # The picture, fading over its edges that lie inside the screen (about a sixth of its size,
    # 56 to 180 px, and never more than half of it) on a curve that starts and ends gently.
    picture = np.asarray(image.resize(fit_size, Image.LANCZOS), dtype=np.float32)
    alpha = np.ones((fit_h, fit_w), dtype=np.float32)
    if left > 0:
        band = min(float(np.clip(0.16 * fit_w, 56, 180)), fit_w / 2)
        ramp = smootherstep(0, band, np.arange(fit_w, dtype=np.float32) + 0.5)
        alpha *= np.minimum(ramp, ramp[::-1])[None, :]
    if top > 0:
        band = min(float(np.clip(0.16 * fit_h, 56, 180)), fit_h / 2)
        ramp = smootherstep(0, band, np.arange(fit_h, dtype=np.float32) + 0.5)
        alpha *= np.minimum(ramp, ramp[::-1])[:, None]
    region = back[top:top + fit_h, left:left + fit_w]
    back[top:top + fit_h, left:left + fit_w] = region + (picture - region) * alpha[..., None]
    return Image.fromarray(np.clip(back + 0.5, 0, 255).astype(np.uint8))


def save(image, path, quality):
    image.save(path, 'JPEG', quality=quality, optimize=True, progressive=False, subsampling=0
               if quality >= 92 else 2)


def build(source, out):
    out.mkdir(parents=True, exist_ok=True)
    previous = {}
    old = out / 'gallery.json'
    if old.is_file():
        for item in json.loads(old.read_text(encoding='utf-8')).get('items', []):
            previous[item.get('file')] = item.get('id')
    files = sorted(p for p in source.iterdir() if p.is_file() and p.suffix.lower() in EXTENSIONS)
    used = {v for v in previous.values() if v}
    next_number = 1
    items = []
    for path in files:
        identifier = previous.get(path.name)
        if not identifier:
            while 'g%02d' % next_number in used:
                next_number += 1
            identifier = 'g%02d' % next_number
            used.add(identifier)
        image = load(path)
        width, height = image.size
        kind = orientation(width, height)
        fx, fy, face_count = focus_point(image)

        fill = image.crop(crop_box(width, height, SCREEN[0] / SCREEN[1], fx, fy))
        fill = fill.resize(SCREEN, Image.LANCZOS)
        # 92 keeps full colour resolution (4:4:4, see save): at 90 the chroma is halved, which
        # softens star points and fine coloured detail. A detailed 1080p picture stays under 1 MB.
        save(fill, out / (identifier + '.jpg'), 92)

        fit_size = fitted(width, height, SCREEN)
        # Only narrow pictures get the softened canvas: a portrait or square leaves most of the
        # screen to its sides. A landscape (3:2, 16:10, 2:1...) only leaves thin bands, and stays
        # as it is.
        canvas = kind != 'landscape'
        if canvas:
            fit = faded(image, fit_size, zlib.crc32(path.name.encode('utf-8')))
            fit_size = SCREEN
        else:
            fit = image.resize(fit_size, Image.LANCZOS)
        save(fit, out / (identifier + '-fit.jpg'), 92)

        if canvas:
            # Blur draws this under the canvas at the wallpaper's opacity, so a little of it shows
            # through: the canvas itself, small, so that is the same picture in the same place.
            backdrop = fit.resize(BLUR, Image.LANCZOS).filter(ImageFilter.GaussianBlur(2))
        else:
            backdrop = image.crop(crop_box(width, height, BLUR[0] / BLUR[1], 0.5, fy)).resize(BLUR, Image.LANCZOS)
            backdrop = backdrop.filter(ImageFilter.GaussianBlur(14))
            backdrop = Image.eval(backdrop, lambda v: int(v * 0.55))
        save(backdrop, out / (identifier + '-blur.jpg'), 86)

        # As Automatic shows it: Fill for a landscape, the canvas for the rest.
        thumb = (fill if kind == 'landscape' else fit).resize(THUMB, Image.LANCZOS)
        save(thumb, out / (identifier + '-thumb.jpg'), 86)

        when, light, warmth = tone(fill)
        items.append({'id': identifier, 'file': path.name, 'name': path.stem[:60],
                      'width': width, 'height': height, 'orientation': kind,
                      'fitW': fit_size[0], 'fitH': fit_size[1], 'tone': when, 'accent': accent(fill),
                      'focus': [round(fx, 3), round(fy, 3)], 'faces': face_count})
        print('%s  %-9s %-7s light=%3d warm=%+4d  %5dx%-5d faces=%d  %s' % (
            identifier, kind, when, light, warmth, width, height, face_count, path.name))

    keep = {item['id'] for item in items}
    for stale in out.glob('g*.jpg'):
        if stale.name.split('-')[0].split('.')[0] not in keep:
            stale.unlink()
    digest = hashlib.sha256()
    for item in sorted(items, key=lambda i: i['id']):
        for suffix in ('', '-fit', '-blur', '-thumb'):
            digest.update((out / (item['id'] + suffix + '.jpg')).read_bytes())
    items.sort(key=lambda i: i['name'].lower())
    gallery = {'revision': digest.hexdigest()[:12], 'items': items}
    old.write_text(json.dumps(gallery, indent=1), encoding='utf-8')
    print('%d wallpapers, revision %s' % (len(items), gallery['revision']))


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    if sys.argv[1] == '--accents':
        add_accents(Path(sys.argv[2]))
    elif cv2 is None:
        sys.exit('OpenCV (opencv-python) is needed to build the gallery')
    else:
        build(Path(sys.argv[1]), Path(sys.argv[2]))
