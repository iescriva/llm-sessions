# SPDX-License-Identifier: GPL-3.0-or-later
"""Each translation has the same {placeholders} as the original, and as many " · " (the keys are split there)."""
import ast, re, sys

def entries(path):
    for block in open(path, encoding="utf-8").read().split("\n\n"):
        if "#, fuzzy" in block: print(f"{path}: fuzzy: {block[:200]}"); yield "", ["{fuzzy}"]
        field, texts = None, {}
        for line in block.split("\n"):
            m = re.match(r'(msg\w+(?:\[\d\])?) (".*")$', line)
            if m: field = m[1]; texts[field] = ast.literal_eval(m[2])
            elif line.startswith('"') and field: texts[field] += ast.literal_eval(line)
        if texts.get("msgid"): yield texts["msgid"], [v for k, v in texts.items() if k.startswith("msgstr")]

bad = 0
for path in sys.argv[1:]:
    for original, translations in entries(path):
        for t in translations:
            shape = lambda s: (sorted(re.findall(r"{\w+}", s)), s.count(" · "))
            if not t or shape(t) != shape(original): bad += 1; print(f"{path}: {original!r} -> {t!r}")
sys.exit(bad > 0)
