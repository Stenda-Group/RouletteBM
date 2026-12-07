"""One page with every photo of every mission, to see which ones to take again.

    python tools/review_photos.py [--game "<game folder>"] [--out photos_review.html]

Each mission shows its people (face), the suits and, at the end, the weapons, as the sheet
shows them: cut out, on the sheet's dark tiles. A photo tools/collect_photos.py kept out (the
person missing from it) is shown as the game took it, framed in red, and so is a person with no
photo at all. The page carries its pictures (small copies), so it opens anywhere.
"""
import argparse
import base64
import html
import io
import re
from pathlib import Path

from PIL import Image

import collect_photos
import roulette_missions

ROOT = Path(__file__).resolve().parent.parent
THUMB = 150  # the small copies' width


def photo_part(text):
    """As the mod names its files (PhotoPart in RouletteBM.cpp)."""
    return re.sub(r"[^A-Za-z0-9_.-]", "_", text.replace("!", "."))


def recorded(mission):
    """The people and suits of the mission, as src/RouletteMissions.inc holds them."""
    text = (ROOT / "src" / "RouletteMissions.inc").read_text(encoding="utf-8")
    block = re.search(r'\{"%s", "[^"]*",\n(.*?)\},\n' % mission, text, re.S)
    people, suits = [], []
    if block:
        for line in re.findall(r'"(.*?)\\n"', block.group(1)):
            fields = line.split("\\t")
            if fields[0] == "person" and len(fields) > 2:
                people.append((photo_part(fields[1]), fields[2]))
            elif fields[0] == "disguise" and len(fields) > 2:
                suits.append((photo_part(fields[1]), fields[2]))
    return people, suits


def thumb(path):
    image = Image.open(path)
    image = image.convert("RGBA") if image.mode in ("RGBA", "LA", "P") else image.convert("RGB")
    image.thumbnail((THUMB, THUMB * 2))
    data = io.BytesIO()
    image.save(data, "WEBP", quality=70)
    return "data:image/webp;base64," + base64.b64encode(data.getvalue()).decode()


def tile(name, detail, cut, taken):
    """A tile: the cut-out if published, else what the game took (red), else nothing (red)."""
    if cut.exists():
        return f'<figure><img src="{thumb(cut)}"><figcaption><b>{html.escape(name)}</b>{html.escape(detail)}</figcaption></figure>', False
    picture = f'<img src="{thumb(taken)}">' if taken.exists() else '<div class="none">No photo</div>'
    return (f'<figure class="redo">{picture}<figcaption><b>{html.escape(name)}</b>'
            f'{html.escape(detail)}<i>Take again</i></figcaption></figure>'), True


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--game", default=collect_photos.DEFAULT_GAME)
    parser.add_argument("--out", default=str(ROOT / "photos_review.html"))
    args = parser.parse_args()

    published = ROOT / "ui" / "photos"
    taken = Path(args.game) / "Requiem" / "mods" / "RouletteBM" / "ui" / "photos"

    sections, total, redo_total = [], 0, 0
    for mission, title in roulette_missions.MISSIONS:
        people, suits = recorded(mission)
        rows = []
        redo = 0
        for label, items, folder in (("People", people, "people"), ("Suits", suits, "suits")):
            tiles = []
            for part, name in items:
                cell, bad = tile(name, part, published / mission / folder / (part + ".webp"),
                                 taken / mission / folder / (part + ".jpg"))
                tiles.append((not bad, cell))
                redo += bad
            tiles.sort(key=lambda t: t[0])  # those to take again first
            rows.append(f'<h3>{label} <span>{len(items)}</span></h3><div class="grid">{"".join(c for _, c in tiles)}</div>')
        total += len(people) + len(suits)
        redo_total += redo
        sections.append(f'<section><h2>{mission} · {html.escape(title)} <span class="{"bad" if redo else "ok"}">'
                        f'{redo} to take again</span></h2>{"".join(rows)}</section>')

    weapons = []
    for key in ("pistol", "smg", "shotgun", "assault_rifle", "sniper", "melee", "poison", "explosive"):
        file = published / "weapons" / f"{key}.jpg"
        weapons.append(tile(key, "", file, taken / "weapons" / f"{key}.jpg")[0])
    sections.append(f'<section><h2>Weapons</h2><div class="grid wide">{"".join(weapons)}</div></section>')

    page = f"""<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><title>RouletteBM photos</title>
<style>
body {{ margin: 0; padding: 24px 32px; background: #0c0c0e; color: #e8e8e8; font: 13px/1.35 Segoe UI, sans-serif; }}
h1 {{ font-size: 22px; letter-spacing: .08em; margin: 0 0 4px; }} h1 em {{ color: #d7141e; font-style: normal; }}
header p {{ color: #9a9a9a; margin: 0 0 18px; }}
h2 {{ font-size: 16px; margin: 28px 0 8px; padding-top: 12px; border-top: 2px solid #d7141e; }}
h2 span, h3 span {{ font-size: 12px; color: #9a9a9a; margin-left: 8px; }} h2 span.bad {{ color: #ff5a5a; }}
h3 {{ font-size: 12px; letter-spacing: .12em; text-transform: uppercase; color: #bdbdbd; margin: 12px 0 6px; }}
.grid {{ display: grid; grid-template-columns: repeat(auto-fill, 120px); gap: 8px; }}
.grid.wide {{ grid-template-columns: repeat(auto-fill, 180px); }}
figure {{ margin: 0; background: linear-gradient(#26262b, #141417); border: 1px solid #2c2c31; }}
figure img, .none {{ display: block; width: 100%; aspect-ratio: 4 / 5; object-fit: cover; object-position: top; }}
.wide figure img {{ aspect-ratio: 4 / 3; }}
.none {{ display: grid; place-items: center; color: #ff5a5a; }}
figure.redo {{ border: 2px solid #d7141e; }}
figcaption {{ padding: 4px 6px 6px; font-size: 11px; color: #8d8d8d; word-break: break-all; }}
figcaption b {{ display: block; color: #f0f0f0; font-size: 12px; word-break: normal; }}
figcaption i {{ display: block; color: #ff5a5a; font-style: normal; font-weight: 600; }}
</style></head><body>
<header><h1>ROULETTE <em>BM</em> · photos</h1>
<p>{total} people and suits over {len(roulette_missions.MISSIONS)} missions; {redo_total} to take again (framed in red, first in each list).</p></header>
{"".join(sections)}
</body></html>
"""
    Path(args.out).write_text(page, encoding="utf-8", newline="\n")
    print(f"{args.out}: {total} photos, {redo_total} to take again")


if __name__ == "__main__":
    main()
