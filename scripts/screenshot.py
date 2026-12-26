#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Draws docs/screenshot.svg and docs/screenshot.es.svg from the program itself, with made-up sessions.
Needs pyte (pip install pyte) and an installed copy: make install PREFIX=/some/where && scripts/screenshot.py /some/where"""
import fcntl, json, os, pty, select, struct, sys, tempfile, termios, time
from html import escape
import pyte

COLS, ROWS, CW, CH = 100, 14, 8.4, 19
NOW = time.time()
SESSIONS = {  # directory, minutes ago, messages, size, tool, title
    "en": [("web/shop", 1, 48, 2.1e6, "claude", "Speed up the product search"), ("web/shop", 190, 12, 4.1e5, "codex", "Tests for the cart totals"),
           ("web/shop", 1500, 131, 6.3e6, "claude", "Move the checkout to the new API"), ("web/shop", 4400, 7, 9.2e4, "gemini", "Translate the emails"),
           ("infra/backups", 320, 26, 8.8e5, "claude", "Nightly backup with retention"), ("infra/backups", 9000, 5, 6.1e4, "codex", "Why does rsync skip files?"),
           ("notes", 2900, 9, 1.2e5, "gemini", "Summary of the meeting"), ("games/chess", 13000, 64, 3.4e6, "claude", "Alpha-beta search")],
    "es": [("web/tienda", 1, 48, 2.1e6, "claude", "Acelerar la búsqueda de productos"), ("web/tienda", 190, 12, 4.1e5, "codex", "Pruebas del total del carrito"),
           ("web/tienda", 1500, 131, 6.3e6, "claude", "Pasar el pago a la API nueva"), ("web/tienda", 4400, 7, 9.2e4, "gemini", "Traducir los correos"),
           ("infra/copias", 320, 26, 8.8e5, "claude", "Copia nocturna con retención"), ("infra/copias", 9000, 5, 6.1e4, "codex", "¿Por qué rsync se salta ficheros?"),
           ("notas", 2900, 9, 1.2e5, "gemini", "Resumen de la reunión"), ("juegos/ajedrez", 13000, 64, 3.4e6, "claude", "Búsqueda alfa-beta")],
}

LAST = {"en": "It is fast now. Commit it and open the pull request", "es": "Ahora va rápido. Haz el commit y abre el PR"}

def make_home(home, lang):
    os.makedirs(f"{home}/bin")
    for i, (where, ago, msgs, size, tool, title) in enumerate(SESSIONS[lang]):
        cwd, sid = f"{home}/{where}", f"{i + 1}f3a9c27-5b1e-4d08-9a64-c2e7{i}b81d350"
        os.makedirs(cwd, exist_ok=True)
        if tool == "claude":
            path = f"{home}/.claude/projects/{where.replace('/', '-')}/{sid}.jsonl"
            lines = [{"type": "user", "cwd": cwd, "origin": {"kind": "human"}, "message": {"content": title}}] * msgs + [{"type": "custom-title", "customTitle": title}, {"type": "last-prompt", "lastPrompt": LAST[lang]}]
        elif tool == "codex":
            path = f"{home}/.codex/sessions/2026/12/26/rollout-{sid}.jsonl"
            lines = [{"type": "session_meta", "payload": {"id": sid, "cwd": cwd}}] + [{"payload": {"type": "message", "role": "user", "content": [{"type": "input_text", "text": title}]}}] * msgs
        else:
            path = f"{home}/.gemini/tmp/{i}/chats/session-{sid}.jsonl"
            os.makedirs(os.path.dirname(path))
            open(f"{home}/.gemini/tmp/{i}/.project_root", "w").write(cwd)
            lines = [{"sessionId": sid, "kind": "main"}] + [{"type": "user", "content": title}] * msgs
        os.makedirs(os.path.dirname(path), exist_ok=True)
        text = "".join(json.dumps(l, separators=(",", ":"), ensure_ascii=False) + "\n" for l in lines)
        open(path, "w").write(text + " " * max(0, int(size) - len(text.encode())) + "\n")
        os.utime(path, (NOW - ago * 60,) * 2)
        with open(f"{home}/bin/{tool}", "w") as f: f.write("#!/bin/sh\n")
        os.chmod(f"{home}/bin/{tool}", 0o755)

def screen(prefix, home, lang, start, keys):
    env = {"HOME": home, "PATH": f"{home}/bin:/usr/bin:/bin", "PWD": start, "LANG": "en_US.UTF-8" if lang == "en" else "es_ES.UTF-8", "LANGUAGE": lang, "TERM": "linux"}  # pyte lacks some of what xterm does
    pid, fd = pty.fork()
    if not pid:
        time.sleep(0.3)  # until the size is set
        os.chdir(start)
        os.execve(f"{prefix}/bin/llm-sessions", ["llm-sessions"], env)
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", ROWS, COLS, 0, 0))
    sc = pyte.Screen(COLS, ROWS)
    stream = pyte.ByteStream(sc)
    for key in ["", *keys]:
        if key: os.write(fd, key.encode())
        end = time.time() + 1
        while time.time() < end:
            if select.select([fd], [], [], 0.1)[0]: stream.feed(os.read(fd, 65536))
    os.write(fd, b"q")
    os.waitpid(pid, 0)
    return sc

FG, BG = "#d4d4d4", "#1e1e1e"
COLOR = {"default": FG, "cyan": "#4ec9e0", "brown": "#e5c07b", "yellow": "#e5c07b", "green": "#7ec77e", "red": "#f07178"}

def svg(sc):  # plain enough for Qt too: no percentages nor lists of fonts
    w, h = COLS * CW + 24, ROWS * CH + 24
    out = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{w:.0f}" height="{h:.0f}" viewBox="0 0 {w:.0f} {h:.0f}">', f'<rect width="{w:.0f}" height="{h:.0f}" rx="8" fill="{BG}"/>',
           '<g font-family="monospace" font-size="14">']
    for y in range(ROWS):
        x = 0
        while x < COLS:
            style = lambda i: (sc.buffer[y][i].fg, sc.buffer[y][i].bold, sc.buffer[y][i].reverse)
            fg, bold, rev = s = style(x)
            end = x
            while end < COLS and style(end) == s: end += 1
            text = "".join(sc.buffer[y][i].data for i in range(x, end))
            left, top = 12 + x * CW, 12 + y * CH
            if rev: out.append(f'<rect x="{left:.1f}" y="{top}" width="{(end - x) * CW:.1f}" height="{CH}" fill="{COLOR.get(fg, FG)}"/>')
            for word_at, word in words(text):  # each at its column, whatever the font
                out.append(f'<text x="{left + word_at * CW:.1f}" y="{top + 14}" textLength="{len(word) * CW:.1f}" lengthAdjust="spacingAndGlyphs" fill="{BG if rev else COLOR.get(fg, FG)}"'
                           + (' font-weight="bold"' if bold else "") + f">{escape(word)}</text>")
            x = end
    return "\n".join(out + ["</g>", "</svg>", ""])

def words(text):
    at = 0
    for word in text.split(" "):
        if word: yield at, word
        at += len(word) + 1

docs = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "docs")
for lang, name in (("en", "screenshot.svg"), ("es", "screenshot.es.svg")):
    with tempfile.TemporaryDirectory(dir=sys.argv[1]) as home:  # not /tmp, which may be noexec
        make_home(home, lang)
        sc = screen(os.path.abspath(sys.argv[1]), home, lang, f"{home}/{SESSIONS[lang][0][0]}", ["j", "j", "j", "j", "j", " ", "k", "k", "k", "k"])
    open(os.path.join(docs, name), "w").write(svg(sc))
    print("\n".join(sc.display))
