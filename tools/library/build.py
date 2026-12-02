"""Writes assets/library.json: the ready-made macros and flows of both sides. Run it after changing anything here."""
import collections
import json
import sys
from pathlib import Path

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here))
import lib  # noqa: E402

for name in sorted(p.stem for p in here.glob("gaming*.py")) + sorted(p.stem for p in here.glob("auto*.py")):
    __import__(name)

out = here.parent.parent / "assets" / "library.json"
out.write_text(json.dumps({"format": 1, "items": lib.ITEMS}, ensure_ascii=False, separators=(",", ":")) + "\n", encoding="utf-8", newline="\n")
n = collections.Counter((x["side"], x["cat"]) for x in lib.ITEMS)
for (s, c), k in n.items():
    print(f"{s:5} {c:28} {k}")
print("gaming", sum(k for (s, _), k in n.items() if s == "game"), "automation", sum(k for (s, _), k in n.items() if s == "auto"), f"{out.stat().st_size // 1024} KB")
for x in lib.ITEMS:  # what is put into an expression as a text can't be one itself
    t = json.dumps(x["macro"], ensure_ascii=False)
    for q in x.get("params", []):
        assert f"@@{q['id']}@@" in t or f"@@{q['id']}x@@" in t, (x["name"], "isn't used", q["id"])
        assert not ("{" in str(q["def"]) and f"'@@{q['id']}@@'" in t), (x["name"], q["id"])
# ---- what there is, to be read
doc = ["# Ready-made macros and flows", "", "Everything on the pages *Ready-made* (Gaming) and *Recipes* (Automation), beside the flows described in [AUTOMATION.md](AUTOMATION.md#recipes). Written by", "`tools/library/build.py`. Each one can be set to your keys, files and times before it's added. Back to the [overview](../README.md).", "",
       "**alone**: for playing alone, online games forbid it. **online**: look at the rules of an online game first.", ""]
for s, title in (("game", "Gaming"), ("auto", "Automation")):
    doc += [f"## {title}: {sum(k for (x, _), k in n.items() if x == s)}", ""]
    for (x, c), k in n.items():
        if x != s:
            continue
        doc += ["<details>", f"<summary><b>{c}</b> ({k})</summary>", "", "| | |", "|---|---|"]
        for i in lib.ITEMS:
            if i["side"] == s and i["cat"] == c:
                doc.append(f"| **{i['name']}** | {i['text']}{' **' + i['rules'] + '**' if i.get('rules') else ''} |".replace("{", "&#123;").replace("<", "&lt;"))
        doc += ["", "</details>", ""]
(here.parent.parent / "docs" / "LIBRARY.md").write_text("\n".join(doc), encoding="utf-8", newline="\n")
dup = [x for x, k in collections.Counter((i["side"], i["name"]) for i in lib.ITEMS).items() if k > 1]
assert not dup, dup
