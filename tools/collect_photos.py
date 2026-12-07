"""Copies the photos taken in the game into the repository, to publish them with the mod.

The mod's "Photograph the mission" button (F9, Roulette tab) writes them into the game's copy of
the sheet: <game>\\Requiem\\mods\\RouletteBM\\ui\\photos. Once in ui/photos of the repository, they
are installed with the mod and every player sees them without taking any.

Faces and suits are cut out on the way (tools/cutout.py): the repository gets <name>.webp, its
background transparent, and so does the game's folder, where the sheet shows it at once. Weapons
are copied as they are. When the photo was also taken from other sides (ui/photos/_takes, the
mod's "takes" test), the one that shows the person best is kept. A photo where the person is
missing (a wall, a crowd, a back turned) is not published: it is listed, to be taken again.

    python tools/collect_photos.py [--game "<game folder>"] [--dry-run]

Only new or changed photos are handled; nothing is deleted from the repository but the .jpg a
cut-out replaces.
"""
import argparse
import re
import shutil
from pathlib import Path

import cutout

DEFAULT_GAME = r"C:\Program Files (x86)\Steam\steamapps\common\Hitman Blood Money"
# No missions of the roulette: the tutorial and Requiem, the campaign's ending.
NOT_MISSIONS = {"M00", "M13"}


def is_cut_out(relative):
    """Faces, suits and 47's own suit are; weapons are not."""
    return relative.parts[0] != "weapons"


def newer(source, target):
    return not target.exists() or source.stat().st_mtime > target.stat().st_mtime


# A photo from the side replaces the one from the front only if it shows that much more of him.
SIDE_BETTER = 1.5


def best_of(photo, takes, body):
    """The best cut-out of a person's photo and its takes: (image, share, empty)."""
    front = cutout.cut(photo, body) if photo.exists() else (None, 0.0, True)
    best = front
    for take in takes:
        candidate = cutout.cut(take, body)
        if candidate[2]:
            continue
        if best[2] or candidate[1] > best[1] * (SIDE_BETTER if best is front else 1.0):
            best = candidate
    return best


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--game", default=DEFAULT_GAME)
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args()

    source = Path(args.game) / "Requiem" / "mods" / "RouletteBM" / "ui" / "photos"
    target = Path(__file__).resolve().parent.parent / "ui" / "photos"
    if not source.is_dir():
        raise SystemExit(f"No photos in the game: {source}")

    done = same = 0
    empty = []
    # Every photo, and those of which only takes from the side are left (the front one, empty,
    # was deleted by the game).
    photos = {p for p in source.rglob("*.jpg") if p.relative_to(source).parts[0] != "_takes"}
    for take in (source / "_takes").rglob("*.jpg"):
        relative = take.relative_to(source / "_takes")
        photos.add(source / relative.parent / (re.sub(r"~\d+$", "", relative.stem) + ".jpg"))
    for photo in sorted(photos):
        relative = photo.relative_to(source)
        if relative.parts[0] in NOT_MISSIONS:
            continue
        if not is_cut_out(relative):
            out = target / relative
            if not newer(photo, out):
                same += 1
                continue
            print(("would copy " if args.dry_run else "copied ") + str(relative))
            if not args.dry_run:
                out.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(photo, out)
            done += 1
            continue

        out = (target / relative).with_suffix(".webp")
        takes = sorted((source / "_takes" / relative.parent).glob(photo.stem + "~*.jpg"))
        if not any(newer(p, out) for p in [photo, *takes] if p.exists()):
            same += 1
            continue
        body = relative.parts[-2:-1] == ("suits",) or len(relative.parts) == 1
        image, share, is_empty = best_of(photo, takes, body)
        if is_empty:
            empty.append((relative, share))
            continue
        print(("would cut " if args.dry_run else "cut ") + str(relative))
        if not args.dry_run:
            out.parent.mkdir(parents=True, exist_ok=True)
            cutout.save(image, out)
            cutout.save(image, photo.with_suffix(".webp"))  # the game's sheet shows it at once
            (target / relative).unlink(missing_ok=True)      # the uncut copy of an older collect
        done += 1

    for relative, share in empty:
        print(f"to take again ({share:.0%} of the photo): {relative}")
    size = sum(p.stat().st_size for p in target.rglob("*") if p.is_file()) if target.is_dir() else 0
    print(f"{done} new, {same} unchanged, {len(empty)} to take again; ui/photos holds {size / 1024 / 1024:.1f} MB")


if __name__ == "__main__":
    main()
