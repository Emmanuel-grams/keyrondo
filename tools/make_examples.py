"""Writes assets/examples.keyrondo: what a new installation starts with. All triggers in it are off at first."""
import json
from pathlib import Path


def a(type_, note="", **p):
    o = {"type": type_, "p": {k.rstrip("_"): v for k, v in p.items()}}
    if note:
        o["note"] = note
    return o


def key(keys, hold=30):
    return a("key.tap", keys=keys, hold=hold, times=1, gap=50)


def delay(ms, max_=0):
    return a("delay", ms=ms, max=max_)


def expr(e):
    return {"kind": "expr", "p": {"e": e}}


END = {"type": "flow.end"}


def hotkey(keys, **p):
    return {"kind": "hotkey", "p": {"keys": keys, "gesture": "press", "ms": 350, "block": True, "any": False, **p}}


def macro(id_, name, actions, play=None, triggers=(), note="", favourite=False):
    return {"id": id_, "name": name, "actions": actions, "play": play or {"mode": "once"}, "note": note, "favourite": favourite,
            "triggers": [{"id": f"{id_}{i}", **t} for i, t in enumerate(triggers)]}


MACROS = [
    macro("rapid", "Rapid fire", [
        a("mouse.click", button="LButton", at="here", times=1, gap=60, hold=15),
        delay(60, 95),
    ], {"mode": "toggle"}, [hotkey("F8")], "Press F8 to start clicking, F8 again to stop. The pause is a little different each time."),
    macro("combo", "Key combo", [
        a("key.down", key="LShift"),
        delay(40),
        key("W", 120),
        delay(60),
        a("key.down", key="W"),
        delay(90),
        key("Space", 45),
        delay(70),
        a("mouse.down", button="LButton"),
        delay(110),
        a("mouse.up", button="LButton"),
        delay(50),
        a("key.up", key="W"),
        delay(30),
        a("key.up", key="LShift"),
    ], None, [hotkey("XButton1")], "Overlapping keys. Drag the bars in the timeline to change the rhythm.", True),
    macro("parts", "Press, hold, release", [
        a("flow.section", role="press"),
        key("E"),
        a("flow.section", role="hold"),
        a("mouse.click", button="LButton", at="here", times=1, gap=60, hold=20),
        delay(120),
        a("flow.section", role="release"),
        key("Q"),
    ], {"mode": "sequence"}, [hotkey("F7")], "Three parts: when the key goes down, while it's held, when it's let go."),
    macro("plain", "Paste as plain text", [
        a("text.type", text="{clipboard()}", how="type", gap=0),
    ], None, [hotkey("Ctrl+Shift+V")], "Types what's on the clipboard, without its formatting."),
    macro("search", "Search the web for the selection", [
        a("clip.copy", var="selection", keep=True, timeout=1),
        a("flow.if", cond=expr("trim(selection) == ''")),
        a("sys.osd", text="Select some text first", ms=1500),
        a("flow.stop", what="this"),
        END,
        a("run.open", path="https://duckduckgo.com/?q={urlencode(trim(selection))}", args="", dir="", show="normal", admin=False, wait=False),
    ], None, [hotkey("Ctrl+Alt+S")], favourite=True),
    macro("ocr", "Copy text from the screen", [
        a("screen.read", "Choose the area with the button beside the field", area="0,0,800,400", var="text"),
        a("clip.set", text="{text}"),
        a("sys.osd", text="{len(lines(text))} lines copied", ms=1500),
    ], None, [hotkey("Ctrl+Alt+T")], "Reads a part of the screen with Windows' text recognition, even from pictures and videos."),
    macro("fill", "Fill in a form from a list", [
        a("flow.comment", text="Put the cursor in the first field, then run this"),
        a("flow.foreach", var="line", list="['Ada, Lovelace, 1815', 'Alan, Turing, 1912']"),
        a("flow.foreach", var="field", list="split(line, ', ')"),
        a("text.type", text="{field}", how="type", gap=0),
        key("Tab"),
        delay(60),
        END,
        key("Enter"),
        a("wait.until", cond={"kind": "active", "p": {"win": ""}}, timeout=10, every=100, fail="error", var=""),
        END,
    ], {"mode": "once"}, (), "The list could also come from a file: lines(read('C:\\people.csv'))"),
    macro("frames", "Frame by frame", [
        a("flow.comment", text="Down on frame 1, Right on frame 6, J on frame 16, all of them held for 3 frames"),
        key("Down", 3), delay(2), key("Right", 3), a("wait.frame", n=16), key("J", 3),
    ], {"mode": "once", "unit": "frames", "fps": 60}, [hotkey("F9")], "Timed in frames instead of milliseconds. Scan your game's frame rate under Macro › Speed of games, or set it under Playback."),
    macro("left", "Window to the left half", [a("win.move", win="", to="left", x=0, y=0, w=800, h=600)], None, [hotkey("Ctrl+Win+H")]),
    macro("top", "Keep the window on top", [a("win.state", win="", to="toggletop"), a("sys.osd", text="On top: on / off", ms=900)], None, [hotkey("Ctrl+Win+T")]),
    macro("break", "Take a break", [
        a("sys.sound", what="ok", hz=800, ms=150, path=""),
        a("sys.osd", text="50 minutes. Time to stand up.", ms=8000),
    ], None, [{"kind": "every", "p": {"n": 50, "unit": "m"}}]),
    macro("retry", "Try again until it works", [
        a("flow.repeat", mode="n", n=5, var="attempt"),
        a("flow.try"),
        a("web.request", method="GET", url="https://example.com/", headers="", body="", timeout=10, var="answer", fail=True),
        a("flow.break", cond={}),
        a("flow.catch"),
        a("eg.log", text="Attempt {attempt}: {error}"),
        delay(2000),
        END,
        END,
        a("eg.log", text="Got {len(answer)} characters"),
    ], None, (), "How to handle errors."),
]

out = Path(__file__).resolve().parent.parent / "assets" / "examples.keyrondo"
out.write_text(json.dumps({"app": "Keyrondo", "format": 1, "macros": MACROS}, indent=1, ensure_ascii=False) + "\n", encoding="utf-8", newline="\n")
print("wrote", out, len(MACROS), "macros")
