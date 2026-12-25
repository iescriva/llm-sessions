#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Lists and deletes made-up sessions in a temporary HOME. Run by make check.
cd "$(dirname "$0")/.." || exit 2
top=$PWD bin=$PWD/llm-sessions
T=$(mktemp -d "$top/tests/tmp.XXXXXX") || exit 2  # not in /tmp, which may be noexec
trap 'rm -rf "$T"' EXIT
T=$(cd "$T" && pwd -P)
unset CLAUDE_CONFIG_DIR GEMINI_CLI_HOME CODEX_HOME COPILOT_HOME XDG_DATA_HOME XDG_CONFIG_HOME LLM_SESSIONS_TERMINAL
export LC_ALL=C HOME="$T/home"
n=0 bad=0
ok() { n=$((n + 1)); m=$1; shift; "$@" || { bad=$((bad + 1)); echo "FAIL: $m"; }; }
no() { ! "$@"; }
here() { for f; do [ -e "$f" ] || { echo "missing: $f"; return 1; }; done; }
gone() { for f; do [ ! -e "$f" ] || { echo "still there: $f"; return 1; }; done; }
run() { "$bin" "$@" </dev/null; }
listed() { run -l | cut -f2 | grep -qxF -e "$1"; }
has() { "$bin" -h | tr '\n' ' ' | grep -qF "$1"; }

mkdir -p "$T/unit" "$T/bin" "$HOME"
"$top/tests/unit" "$T/unit" || bad=$((bad + 1))
for c in claude gemini; do printf '#!/bin/sh\n' > "$T/bin/$c"; chmod +x "$T/bin/$c"; done
PATH=$T/bin:$PATH

if has "Claude Code"; then
	C=$HOME/.claude P=$HOME/.claude/projects/-w
	mkdir -p "$P" "$C/todos" "$C/file-history" "$C/session-env"
	for i in abcd abcde other; do
		printf '{"type":"user","cwd":"/w","origin":{"kind":"human"},"message":{"content":"hi %s"}}\n' $i > "$P/$i.jsonl"
		mkdir -p "$P/$i" "$C/file-history/$i" "$C/session-env/$i"
		: > "$C/todos/$i.json"; : > "$C/todos/$i-agent-$i.json"
	done
	: > "$P/empty.jsonl"
	printf '{"type":"user"\n\0\377 {{{\n' > "$P/broken.jsonl"
	cp "$P/other.jsonl" "$P/-rf.jsonl"
	ok "claude: listed" listed abcd
	ok "claude: an id starting with - is not listed" no listed -rf
	ok "claude: -l json" sh -c '"$1" -l json | grep -q "\"first\": \"hi abcd\""' - "$bin"
	ok "no terminal and no --yes: refused" no run -d abcd 2>/dev/null
	ok "--yes with the start of an id: refused" no run -d oth --yes 2>/dev/null
	ok "--yes with a directory: refused" no run -d /w --yes 2>/dev/null
	ok "refused: nothing deleted" here "$P/abcd.jsonl" "$P/abcde.jsonl" "$P/other.jsonl"
	ok "claude: deletes" run -d abcd --yes >/dev/null
	ok "claude: all of it" gone "$P/abcd.jsonl" "$P/abcd" "$C/file-history/abcd" "$C/session-env/abcd" "$C/todos/abcd.json" "$C/todos/abcd-agent-abcd.json"
	for i in abcde other; do
		ok "claude: $i untouched" here "$P/$i.jsonl" "$P/$i" "$C/file-history/$i" "$C/session-env/$i" "$C/todos/$i.json" "$C/todos/$i-agent-$i.json"
	done
fi

if has "Gemini CLI"; then
	G=$HOME/.gemini/tmp/w A=11111111-1111-4111-8111-111111111111 B=22222222-2222-4222-8222-222222222222 S=33333333-3333-4333-8333-333333333333
	mkdir -p "$G/chats/$A" "$G/logs" "$G/tool-outputs" "$HOME/victim"
	echo /w > "$G/.project_root"
	chat() { printf '{"sessionId":"%s","kind":"main"}\n{"type":"user","content":"hi"}\n' "$1" > "$G/chats/session-$2.jsonl"; }
	chat $A a; chat $B b; chat . dot; chat .. dots; chat ../../../victim up; chat chats chats
	: > "$G/chats/$A/$S.jsonl"
	for i in $A $B $S; do mkdir -p "$G/$i" "$G/tool-outputs/session-$i"; : > "$G/logs/session-$i.jsonl"; done
	ok "gemini: listed" listed $A
	for i in . .. ../../../victim; do
		ok "gemini: id $i not listed" no listed $i
		ok "gemini: id $i not deleted" no run -d $i --yes 2>/dev/null
	done
	ok "gemini: deletes" run -d $A --yes >/dev/null
	ok "gemini: all of it, and its subagent" gone "$G/chats/session-a.jsonl" "$G/chats/$A" "$G/$A" "$G/$S" "$G/logs/session-$A.jsonl" "$G/logs/session-$S.jsonl" "$G/tool-outputs/session-$A" "$G/tool-outputs/session-$S"
	ok "gemini: a session called as a folder of the project" run -d chats --yes >/dev/null
	ok "gemini: the rest untouched" here "$HOME/victim" "$G/chats/session-b.jsonl" "$G/$B" "$G/logs/session-$B.jsonl" "$G/tool-outputs/session-$B" "$G/.project_root"
fi

echo "sessions: $n checks, $bad failed"
[ $bad -eq 0 ]
