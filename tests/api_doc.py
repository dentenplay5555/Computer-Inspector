"""Makes the list of operations in docs/api.md from what the server says."""
import os
P = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "docs", "api.md"); A, Z = "<!-- operations: made by tests/api_test.py --write -->\n", "<!-- end -->"
def table(ops):
    o = []
    for kind, title in (("read", "Looking"), ("change", "Changing"), ("destroy", "Can destroy work")):
        o.append(f"### {title}\n\n| Operation | What it does | Values | Role |\n|---|---|---|---|\n" + "".join(f"| `{x['method']} {x['name']}` | {x['about']} | " + ("<br>".join(f"`{a['name']}`{'' if a['need'] else ' (optional)'}: {a['type']}, {a['about']}" + (" (" + ", ".join(a["one"]) + ")" if "one" in a else "") for a in x["args"]) or "none") + f" | {x['role']} |\n" for x in ops if x["kind"] == kind))
    return "\n".join(o)
def write(text): s = open(P, encoding="utf8").read(); i, k = s.index(A) + len(A), s.index(Z); open(P, "w", encoding="utf8").write(s[:i] + "\n" + text + "\n" + s[k:])
