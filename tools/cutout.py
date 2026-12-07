"""Cuts the person out of a photo taken in the game: the background becomes transparent.

Faces and suits are cut out; weapons keep their scene. The model, u2net_human_seg.onnx (from the
rembg project), lives in tools/models, outside the repository, and runs with onnxruntime:

    pip install onnxruntime
    curl -L -o tools/models/u2net_human_seg.onnx \\
        https://github.com/danielgatis/rembg/releases/download/v0.0.0/u2net_human_seg.onnx

Only the person in the middle is kept: someone standing behind them is background too. A photo
where that person is too small to be a face or a body is reported as empty: the game took it
from behind a wall or a crowd, and it is better taken again.
"""
from collections import deque
from pathlib import Path

import numpy as np
from PIL import Image, ImageFilter

MODEL = Path(__file__).resolve().parent / "models" / "u2net_human_seg.onnx"
SIDE = 320  # the model's input
MEAN = np.array([0.485, 0.456, 0.406], dtype=np.float32)
STD = np.array([0.229, 0.224, 0.225], dtype=np.float32)

# Below this share of the picture, the person is not really in the photo.
EMPTY_FACE = 0.12
EMPTY_BODY = 0.06

_session = None


def _model():
    global _session
    if _session is None:
        import onnxruntime

        if not MODEL.exists():
            raise SystemExit(f"Missing model: {MODEL} (see tools/cutout.py)")
        _session = onnxruntime.InferenceSession(str(MODEL), providers=["CPUExecutionProvider"])
    return _session


def _mask(image):
    """The model's answer, 0..1, at SIDE x SIDE."""
    x = np.asarray(image.convert("RGB").resize((SIDE, SIDE), Image.LANCZOS), dtype=np.float32)
    x = (x / max(x.max(), 1.0) - MEAN) / STD
    x = x.transpose(2, 0, 1)[None].astype(np.float32)
    session = _model()
    out = session.run(None, {session.get_inputs()[0].name: x})[0][0, 0]
    lo, hi = float(out.min()), float(out.max())
    return (out - lo) / (hi - lo) if hi > lo else np.zeros_like(out)


def _middle_person(mask, body):
    """Keeps the part of the mask that holds the middle of the photo (the one photographed).

    Its parts are told apart on a quarter of the mask (80 x 80): the same people, sixteen times
    fewer points to walk. Someone far behind often touches the subject's shoulder in the mask: an
    opening (thin parts erased) separates them first, then the kept part grows back a few steps
    into the mask, which gives back the subject's own thin edges (a hat's brim, a hand)."""
    small = Image.fromarray((mask * 255).astype(np.uint8)).resize((SIDE // 4, SIDE // 4), Image.BILINEAR)
    solid = np.asarray(small) > 127
    size, regrow = (3, 8) if body else (7, 3)
    opened = small.filter(ImageFilter.MinFilter(size)).filter(ImageFilter.MaxFilter(size))
    keep = _largest_middle_part(np.asarray(opened) > 127) & solid
    for _ in range(regrow):
        grown = np.asarray(Image.fromarray((keep * 255).astype(np.uint8)).filter(ImageFilter.MaxFilter(3))) > 127
        keep = grown & solid
    big = Image.fromarray((keep * 255).astype(np.uint8)).resize((SIDE, SIDE), Image.NEAREST)
    return (np.asarray(big) > 127) & (mask > 0.3)


def _largest_middle_part(solid):
    h, w = solid.shape
    seen = np.zeros_like(solid)
    best, best_score = None, -1.0
    for y0 in range(h):
        for x0 in np.flatnonzero(solid[y0] & ~seen[y0]):
            part = []
            queue = deque([(y0, x0)])
            seen[y0, x0] = True
            while queue:
                y, x = queue.popleft()
                part.append((y, x))
                for ny, nx in ((y - 1, x), (y + 1, x), (y, x - 1), (y, x + 1)):
                    if 0 <= ny < h and 0 <= nx < w and solid[ny, nx] and not seen[ny, nx]:
                        seen[ny, nx] = True
                        queue.append((ny, nx))
            ys, xs = np.array(part).T
            # Its size, weighed by how close it comes to the middle column.
            score = len(part) / (1.0 + np.abs(xs - w / 2).min() / (w / 8))
            if score > best_score:
                best, best_score = (ys, xs), score
    keep = np.zeros_like(solid)
    if best is not None:
        keep[best] = True
    return keep


# The size the sheet shows them at, and where the person sits in it.
FACE_SIZE = (320, 400)
BODY_SIZE = (256, 384)
FACE_TOP = 0.09               # the top of the head (a straw hat escapes the model: room for it)
BODY_TOP, BODY_BOTTOM = 0.04, 0.03


def _frame(image, keep, body):
    """The person placed the same way in every photo: for a face, the top of the head near the
    top and the shoulders down to the bottom; for a suit, from head to foot, filling the height.
    What the frame takes beyond the photo stays transparent."""
    w, h = image.size
    rows = np.flatnonzero(keep.mean(1) > 0.02)
    if not len(rows):
        return image.resize(BODY_SIZE if body else FACE_SIZE, Image.LANCZOS)
    top, bottom = rows[0] / SIDE * h, (rows[-1] + 1) / SIDE * h
    # Its middle, read on the head (the upper part), where the eye goes.
    upper = keep[rows[0]:rows[0] + max(4, (rows[-1] - rows[0]) // 4)]
    cols = np.flatnonzero(upper.any(0))
    middle = (cols.mean() + 0.5) / SIDE * w if len(cols) else w / 2
    if body:
        size = BODY_SIZE
        height = (bottom - top) / (1 - BODY_TOP - BODY_BOTTOM)
        y0 = top - BODY_TOP * height
    else:
        size = FACE_SIZE
        height = min(h, (h - top) / (1 - FACE_TOP))  # down to the bottom of the photo
        y0 = top - FACE_TOP * height
    width = height * size[0] / size[1]
    x0 = middle - width / 2
    box = tuple(round(v) for v in (x0, y0, x0 + width, y0 + height))
    return image.crop(box).resize(size, Image.LANCZOS)


def cut(path, body):
    """The photo with its background transparent, framed for the sheet, and the share of the
    photo the person fills."""
    image = Image.open(path).convert("RGB")
    soft = _mask(image)
    keep = _middle_person(soft, body)
    share = float(keep.mean())
    # The kept person, a little wider so that the soft edge is not cut, then the model's own edge.
    zone = Image.fromarray((keep * 255).astype(np.uint8)).filter(ImageFilter.MaxFilter(9))
    alpha = np.clip((soft - 0.08) / 0.6, 0, 1) * (np.asarray(zone, dtype=np.float32) / 255)
    alpha = Image.fromarray((alpha * 255).astype(np.uint8)).resize(image.size, Image.LANCZOS)
    alpha = alpha.filter(ImageFilter.GaussianBlur(0.6))
    out = image.convert("RGBA")
    out.putalpha(alpha)
    empty = share < (EMPTY_BODY if body else EMPTY_FACE)
    return _frame(out, keep, body), share, empty


def save(image, path):
    image.save(path, "WEBP", quality=86, method=4)
