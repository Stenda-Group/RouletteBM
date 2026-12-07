"""Writes src/RouletteMissions.inc from what RouletteBM recorded while the missions were played.

Each mission played with the mod leaves Requiem\\mods\\RouletteBM\\missions\\<mission>.txt in the
game's folder: its people (who each one is) and the suits they would give 47. This script gathers
them into the code, so that a contract can be drawn for a mission never played on this machine.

    python tools/roulette_missions.py [game folder]
"""
import pathlib
import sys

GAME = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else
                    r"C:\Program Files (x86)\Steam\steamapps\common\Hitman Blood Money")
OUT = pathlib.Path(__file__).resolve().parent.parent / "src" / "RouletteMissions.inc"

# In the campaign's order. The scene folders do not follow it: each title was matched to its
# folder by the targets recorded there (M02 holds the Christmas party, M03 the opera).
MISSIONS = [
    ("M01", "A Vintage Year"), ("M03", "Curtains Down"),
    ("M04", "Flatline"), ("M05", "A New Life"), ("M06", "The Murder of Crows"),
    ("M02", "You Better Watch Out..."), ("M08", "Death on the Mississippi"),
    ("M09", "Till Death Do Us Part"), ("M10", "A House of Cards"),
    ("M11", "A Dance with the Devil"), ("M12", "Amendment XXV"),
]
# No mission of the roulette: M00, Death of a Showman, is the tutorial, and M13, Requiem, the
# ending (47 lies in his coffin).


def c_string(text):
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"').replace("\t", "\\t").replace("\n", "\\n") + '"'


def main():
    folder = GAME / "Requiem" / "mods" / "RouletteBM" / "missions"
    lines = ["// What each mission holds, as RouletteBM records it (tools/roulette_missions.py writes this file).",
             "const Builtin BUILTIN[] = {"]
    for mission, title in MISSIONS:
        recorded = folder / f"{mission}.txt"
        data = []
        if recorded.exists():
            for line in recorded.read_text(encoding="utf-8").splitlines():
                fields = line.split("\t")
                if fields[0] == "disguise" and len(fields) > 2:
                    if any(c in fields[1] for c in "/\\."):
                        continue  # a file of the level, not clothes
                    # The game's own name of the clothes is in the language it was recorded in:
                    # each player's own recording gives his.
                    data.append("\t".join(fields[:3] + [""]))
                elif fields[0] == "person":
                    data.append(line)
        people = sum(1 for line in data if line.startswith("person\t"))
        disguises = len(data) - people
        print(f"{mission} {title}: {people} people, {disguises} disguise(s)"
              + ("" if recorded.exists() else " (never recorded)"))
        lines.append(f"    {{{c_string(mission)}, {c_string(title)},")
        if data:
            for i, line in enumerate(data):
                end = "}," if i == len(data) - 1 else ""
                lines.append(f"     {c_string(line + chr(10))}{end}")
        else:
            lines[-1] += ' ""},'
    lines.append("};")
    OUT.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    print(f"written {OUT}")


if __name__ == "__main__":
    main()
