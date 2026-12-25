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
for c in claude gemini agy; do printf '#!/bin/sh\n[ -z "$OUT" ] || printf "%%s\\n" "$@" > "$OUT"\n' > "$T/bin/$c"; chmod +x "$T/bin/$c"; done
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

	# HOME without a slash wrote a byte too many (seen with ASan)
	ok "-d ~ with HOME=home" sh -c 'cd "$1" && HOME=home "$2" -d "~" --yes 2>&1 | grep -qx "No sessions in /home"' - "$T" "$bin"

	# long arguments typed in the list were cut at 1023 bytes
	mkdir -p "$HOME/w"
	printf '{"type":"user","cwd":"%s","origin":{"kind":"human"},"message":{"content":"hi"}}\n' "$HOME/w" > "$P/typed.jsonl"
	touch -t 202001010000 "$P/typed.jsonl"
	long=$(printf '%03000d' 0) cr=$(printf '\r')
	(cd "$HOME/w" && TERM=xterm LLM_SESSIONS_TERMINAL='' OUT=$T/out "$top/tests/unit" --type "$bin" a "$long" "$cr" j "$cr")
	ok "3000 bytes of arguments arrive whole" [ "$(cat "$T/out" 2>/dev/null)" = "$(printf -- '--resume\ntyped\n%s' "$long")" ]

	# an open session is closed before deleting it, or its client writes it back
	if [ -r /proc/self/stat ]; then
		mkdir -p "$C/sessions"
		open() { # id, what it does on SIGTERM
			cp "$P/other.jsonl" "$P/$1.jsonl"
			sh -c "trap '$2' TERM; : > '$T/ready'; while :; do sleep 0.1; done" & pid=$!
			while [ ! -e "$T/ready" ]; do sleep 0.1; done; rm "$T/ready"
			printf '{"sessionId":"%s","pid":%d,"procStart":"%s","status":"idle","kind":"interactive"}' "$1" $pid "$(sed 's/.*) //' /proc/$pid/stat | cut -d' ' -f20)" > "$C/sessions/$pid.json"
		}
		open writes "echo back > \"$P/writes.jsonl\"; exit"
		ok "open session: deleted" run -d writes --yes >/dev/null
		kill $pid 2>/dev/null; wait $pid 2>/dev/null  # if it was left open, it writes now
		ok "open session: closed first, not written back" gone "$P/writes.jsonl"
		open stays ":"
		ok "open session that does not close: refused" no run -d stays --yes 2>/dev/null
		ok "open session that does not close: kept" here "$P/stays.jsonl"
		kill -9 $pid; wait $pid 2>/dev/null
	else echo "skipped: open sessions (no /proc)"; fi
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

if has Antigravity; then
	if command -v sqlite3 >/dev/null; then
		A=$HOME/.gemini/antigravity-cli
		mkdir -p "$A/conversations"
		sqlite3 "$A/conversation_summaries.db" "create table conversation_summaries (conversation_id, title, preview, workspace_uris, last_modified_time, nesting_depth);
			insert into conversation_summaries values ('one', 'One', '', '[\"file:///w\"]', '2026-12-25 10:00:00+00:00', 0), ('two', 'Two', '', '[\"file:///w\"]', '2026-12-25 10:00:00+00:00', 0), ('sub', 'Sub', '', '[]', '', 1);"
		for i in one two; do sqlite3 "$A/conversations/$i.db" "create table steps (step_type); insert into steps values (14), (15);"; done
		sqlite3 "$A/conversations/two.db" "insert into steps values (14);"
		# the message it was started with is only in the conversation
		echo '{"conversationId":"two","display":"second"}' > "$A/history.jsonl"
		ok "agy: first message counted" [ "$(run -l | grep '^agy' | cut -f2,4 | sort | tr '\t\n' '  ')" = "one 1 two 2 " ]
	else echo "skipped: agy (no sqlite3 command)"; fi
fi

echo "sessions: $n checks, $bad failed"
[ $bad -eq 0 ]
