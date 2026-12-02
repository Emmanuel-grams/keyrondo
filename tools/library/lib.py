"""Short ways to write the ready-made macros of assets/library.json. See build.py."""
import re

ITEMS = []
_cat = {"side": "game", "cat": "", "icon": "bolt", "needs": []}
MOUSE = {"LMB": "LButton", "RMB": "RButton", "MMB": "MButton", "M4": "XButton1", "M5": "XButton2"}


def side(s):
    _cat["side"] = s


def cat(name, icon, needs=""):
    _cat.update(cat=name, icon=icon, needs=needs.split() if needs else [])


# ---------------------------------------------------------------------------------------------- actions
def a(type_, **p):
    on = p.pop("on_", True)
    o = {"type": type_, "p": {k.rstrip("_"): v for k, v in p.items()}}
    if not on:
        o["on"] = False
    return o


def P(name):
    return f"@@{name}@@"


def num(x):
    if x.startswith("@"):
        return P(x[1:])
    v = float(x)
    return int(v) if v == int(v) else v


def S(text):
    """`W` press W, `Ctrl+C` a combination, `W:200` held for 200 ms, `E*5/80` five times, 80 ms between, `+W` and `-W` down and up,
    `LMB` a click, `wheelup*3`, `250` wait, `60~95` wait that long or longer, `@run` the key chosen as "run", `:@gap` wait for "gap"."""
    out = []
    for t in text.split():
        if t.startswith(":@") or re.fullmatch(r"[\d.]+(~[\d.]+)?", t):
            lo, _, hi = t.lstrip(":").partition("~")
            d = {"ms": num(lo)}
            if hi:
                d["max"] = num(hi)
            out.append(a("delay", **d))
            continue
        if t[0] in "+-" and len(t) > 1:
            k = t[1:]
            if k in MOUSE:
                out.append(a("mouse.down" if t[0] == "+" else "mouse.up", button=MOUSE[k]))
            else:
                out.append(a("key.down" if t[0] == "+" else "key.up", key=P(k[1:]) if k[0] == "@" else k))
            continue
        m = re.fullmatch(r"(@?[^:*/]+|[^\w]+?)(?::(@?[\w.]+))?(?:\*(@?[\w.]+))?(?:/(@?[\w.]+))?", t)
        assert m, t
        k, hold, times, gap = m.groups()
        if k in ("wheelup", "wheeldown", "wheelleft", "wheelright"):
            out.append(a("mouse.scroll", dir=k[5:], n=num(times) if times else 1))
            continue
        p = {}
        if k in MOUSE:
            p["button"] = MOUSE[k]
        else:
            p["keys"] = P(k[1:]) if k[0] == "@" else k
        if hold:
            p["hold"] = num(hold)
        if times:
            p["times"] = num(times)
        if gap:
            p["gap"] = num(gap)
        out.append(a("mouse.click" if k in MOUSE else "key.tap", **p))
    return out


def flat(*xs):
    out = []
    for x in xs:
        if isinstance(x, str):
            out += S(x)
        elif isinstance(x, dict):
            out.append(x)
        else:
            out += flat(*x)
    return out


END = {"type": "flow.end", "p": {}}


def rep(n, *body, var=""):
    return [a("flow.repeat", mode="n", n=n if not isinstance(n, str) else P(n), var=var), *flat(*body), END]


def forever(*body, var=""):
    return [a("flow.repeat", mode="forever", var=var), *flat(*body), END]


def each(var, list_, *body, skip=False):
    return [a("flow.foreach", var=var, list=list_, fail="skip" if skip else "error", failed="failed" if skip else ""), *flat(*body), END]


def expr(e, neg=False):
    return cond("expr", neg, e=e)


def cond(kind, neg=False, **p):
    c = {"kind": kind, "p": p}
    if neg:
        c["not"] = True
    return c


def held(key, neg=False):
    return cond("key", neg, key=P(key[1:]) if key[0] == "@" else key)


def iff(c, *body, other=None, elifs=()):
    c = expr(c) if isinstance(c, str) else c
    out = [a("flow.if", cond=c), *flat(*body)]
    for ec, eb in elifs:
        out += [a("flow.elseif", cond=expr(ec) if isinstance(ec, str) else ec), *flat(eb)]
    if other is not None:
        out += [a("flow.else"), *flat(other)]
    return out + [END]


def loop(c, *body):
    return [a("flow.while", cond=expr(c) if isinstance(c, str) else c), *flat(*body), END]


def pick(*choices):
    out = [a("flow.random")]
    for i, c in enumerate(choices):
        b = flat(c)
        out += b if len(b) == 1 else [a("flow.group", name=f"Choice {i + 1}"), *b, END]
    return out + [END]


def tryit(*body, catch=()):
    return [a("flow.try"), *flat(*body), a("flow.catch"), *flat(*catch), END]


def part(role, *body):
    return [a("flow.section", role=role), *flat(*body)]


def steps(*parts):
    out = []
    for x in parts:
        out += part("step", x)
    return out


def step(name):
    return a("flow.step", name=name)


def T(text, gap=0, how="type"):
    return a("text.type", text=text, how=how, gap=gap)


def osd(text, ms=1500):
    return a("sys.osd", text=text, ms=ms)


def notify(text, title="{macro}"):
    return a("sys.notify", title=title, text=text)


def say(text, wait=False):
    return a("sys.speak", text=text, rate=0, wait=wait)


def beep(hz=800, ms=120):
    return a("sys.sound", what="beep", hz=hz, ms=ms)


def let(var, value, glob=False):
    return a("var.set", var=var, value=value, scope="global" if glob else "run")


def text(var, value):
    return a("var.text", var=var, value=value)


def add(var, by=1, glob=False):
    return a("var.add", var=var, by=by, scope="global" if glob else "run")


def note(t):
    return a("flow.comment", text=t)


def stop():
    return a("flow.stop", what="this")


def copy(var="selection", keep=True):
    return a("clip.copy", var=var, keep=keep, timeout=1)


def paste(t):
    return a("text.type", text=t, how="paste", gap=0)


def clip(t):
    return a("clip.set", text=t)


def open_(path, **p):
    return a("run.open", path=path, **p)


def settings(*xs):
    return [a("flow.group", name="Settings: change these first"), *flat(*xs), END]


# ---------------------------------------------------------------------------------------------- parameters
def par(id_, t, label, def_, **more):
    o = {"id": id_, "t": t, "label": label, "def": def_}
    o.update({k.rstrip("_"): v for k, v in more.items() if v not in (None, "")})
    return o


def K(id_, label, def_, tip=""):
    return par(id_, "key", label, def_, tip=tip)


def C(id_, label, def_, tip=""):
    return par(id_, "combo", label, def_, tip=tip)


def N(id_, label, def_, sfx="ms", lo=0, hi=1e7, tip=""):
    return par(id_, "num", label, def_, sfx=sfx, min=lo, max=hi, tip=tip)


def X(id_, label, def_, tip=""):
    return par(id_, "text", label, def_, tip=tip)


def L(id_, label, def_, tip=""):
    return par(id_, "lines", label, def_, tip=tip)


def D(id_, label, def_, tip=""):
    return par(id_, "folder", label, def_, tip=tip)


def F(id_, label, def_, tip=""):
    return par(id_, "file", label, def_, tip=tip)


def SF(id_, label, def_, tip=""):
    return par(id_, "save", label, def_, tip=tip)


def PT(id_, label, x=960, y=540, tip=""):
    return par(id_, "point", label, [x, y], tip=tip)


def CH(id_, label, def_, **options):
    return par(id_, "choice", label, def_, options=[[k.rstrip("_"), v] for k, v in options.items()])


def COL(id_, label, def_, tip=""):
    return par(id_, "color", label, def_, tip=tip)


def W(id_, label, def_="", tip=""):
    return par(id_, "window", label, def_, tip=tip)


def EXE(id_, label, def_="", tip=""):
    return par(id_, "exe", label, def_, tip=tip)


# ------------------------------------------------------------------------------------------------ an entry
def trig(kind, **p):
    return {"kind": kind, "p": {k.rstrip("_"): v for k, v in p.items()}}


def slug(s):
    return re.sub(r"[^a-z0-9]+", "-", s.lower()).strip("-")


def M(name, text_, *actions, ps=(), key=None, mode="once", play=None, on=(), games="", rules="", tip="", needs=None, samples=False, icon=None, keylabel="Start with", id_=None, constraints=()):
    """One entry. key: the suggested hotkey, which becomes a parameter. on: other triggers."""
    params = list(ps)
    triggers = list(on) if isinstance(on, (list, tuple)) else [on]
    if key is not None:
        key = "+".join(MOUSE.get(x, x) for x in key.split("+")) if len(key) > 1 else key
        params.insert(0, par("hotkey", "combo", keylabel, key, tip="Empty: no key, only from the list"))
        g = {"keys": P("hotkey"), "gesture": "press"}
        triggers.insert(0, {"kind": "hotkey", "p": g})
    pl = {"mode": mode}
    pl.update(play or {})
    m = {"actions": flat(*actions), "play": pl}
    if triggers:
        m["triggers"] = triggers
    if constraints:
        m["constraints"] = list(constraints)
    o = {"id": id_ or f"{_cat['side'][0]}-{slug(_cat['cat'])[:8]}-{slug(name)}", "side": _cat["side"], "name": name, "cat": _cat["cat"], "icon": icon or _cat["icon"], "text": text_, "macro": m}
    params = [q for q in params if P(q["id"]) in str(m) or P(q["id"] + "x") in str(m)]
    if params:
        o["params"] = params
    if games:
        o["games"] = [x.strip() for x in games.split(",")]
    if rules:
        o["rules"] = rules
    if tip:
        o["tip"] = tip
    nd = _cat["needs"] if needs is None else (needs.split() if isinstance(needs, str) else needs)
    if nd:
        o["needs"] = list(nd)
    if samples:
        o["samples"] = True
    assert not any(x["id"] == o["id"] for x in ITEMS), "twice: " + o["id"]
    ITEMS.append(o)
    return o


FRAMES = {"unit": "frames", "fpsFrom": "own", "fps": 60}
