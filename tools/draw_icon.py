"""Draws the app icon and writes everything made from it:

    assets/keyrondo.ico / .svg / .png               the icon (dark)
    assets/keyrondo-light.ico / .svg / .png         the same on orange, for Windows' light mode
    assets/title-{tile,left,right,key}.png          its parts one by one, 512 px, for the start-up animation

The loop: a white key that comes round again, between an orange and a grey arrow, on the tile of EG Player and
Freepad. The drawing itself is in draw_concepts.py. Run it only when the design changes.

Needs PySide6:
    python tools\\draw_icon.py
"""
from pathlib import Path

from PySide6.QtGui import QGuiApplication

import icon_parts as base
from draw_concepts import SIZES, Draw, draw, loop

ASSETS = Path(__file__).resolve().parent.parent / "assets"
# each part on its own, where it is in the whole icon: laid on top of one another, they are the icon
PARTS = {"tile": ("tile",), "left": ("a",), "right": ("g",), "key": ("w",)}


def part(only, uid):
    d = Draw(512, "icon", uid)
    loop(d)
    return d.svg(only)


def main():
    QGuiApplication.instance() or QGuiApplication(["draw_icon", "-platform", "offscreen"])
    jobs = {(v, n): (draw(loop, n, v, f"{v[-1]}{n}_"), n) for v in ("icon", "icon-light") for n in SIZES + (512,)}
    jobs.update({("title", name): (part(only, f"t{name[0]}_"), 512) for name, only in PARTS.items()})
    images = base.render(jobs)
    for name in PARTS:
        images["title", name].save(str(ASSETS / f"title-{name}.png"))
        print("wrote", ASSETS / f"title-{name}.png")
    for v in ("icon", "icon-light"):
        name = v.replace("icon", "keyrondo")
        base.write_ico(ASSETS / f"{name}.ico", [images[v, n] for n in SIZES])
        images[v, 512].save(str(ASSETS / f"{name}.png"))
        (ASSETS / f"{name}.svg").write_text(draw(loop, 512, v, "e"), encoding="utf-8")
        print("wrote", ASSETS / f"{name}.ico")


if __name__ == "__main__":
    main()
