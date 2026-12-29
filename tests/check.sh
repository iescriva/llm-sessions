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
ok() { n=$((n + 1)); ok_=$1; shift; "$@" || { bad=$((bad + 1)); echo "FAIL: $ok_"; }; }
no() { ! "$@"; }
here() { for f; do [ -e "$f" ] || { echo "missing: $f"; return 1; }; done; }
gone() { for f; do [ ! -e "$f" ] || { echo "still there: $f"; return 1; }; done; }
run() { "$bin" "$@" </dev/null; }
listed() { run -l | cut -f2 | grep -qxF -e "$1"; }
# in CI nothing may be missing
skipped() { echo "skipped: $1"; [ -z "$CI" ] || ok "nothing skipped in CI" false; }
has() { "$bin" -h | tr '\n' ' ' | grep -qF "$1"; }

mkdir -p "$T/unit" "$T/bin" "$HOME"
"$top/tests/unit" "$T/unit" & unit=$!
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

	# tool results and notices were counted as messages
	{ cat "$P/other.jsonl"; for i in 1 2; do echo '{"type":"user","message":{"content":[{"tool_use_id":"x","type":"tool_result","content":"r"}]},"toolUseResult":{}}'; done
		echo '{"type":"user","origin":{"kind":"task-notification"},"message":{"content":"<task-notification>"}}'
		echo '{"type":"user","message":{"content":"about \"type\":\"tool_result\""}}'; } > "$P/stuck.jsonl"
	ok "claude: tool results and notices are not messages" [ "$(run -l | awk -F'\t' '$2 == "stuck" { print $4 }')" = 2 ]

	# the .jsonl went first: after a failure the rest could not be deleted from the list
	mkdir -p "$C/file-history/stuck"; : > "$C/file-history/stuck/f"; : > "$C/todos/stuck"; chmod 555 "$C/file-history/stuck"
	if [ "$(id -u)" -ne 0 ]; then
		ok "claude: a failed delete says so" no run -d stuck --yes >/dev/null 2>&1
		ok "claude: and can be retried" listed stuck
	fi
	chmod 755 "$C/file-history/stuck"
	ok "claude: retried" run -d stuck --yes >/dev/null
	ok "claude: all gone" gone "$P/stuck.jsonl" "$C/file-history/stuck" "$C/todos/stuck"

	# prompts reached the terminal with their escape sequences
	printf '{"type":"user","cwd":"/e\\u001b[2Jx\\ty","origin":{"kind":"human"},"message":{"content":"a\\u001b[31mred"}}\n' > "$P/esc.jsonl"
	ok "-l: no escape sequences" sh -c '"$1" -l | grep -q "red$" && ! "$1" -l | grep -q "$(printf "\\033")"' - "$bin"
	ok "-l: seven columns" [ "$(run -l | awk -F'\t' 'NF != 7' | wc -l)" -eq 0 ]
	rm "$P/esc.jsonl"
	# a path that is not UTF-8 left the session out of the JSON
	mkdir "$C/projects/-$(printf '\377')" 2>/dev/null && {  # macOS refuses it
		echo '{"type":"user","message":{"content":"x"}}' > "$C/projects/-$(printf '\377')/latin.jsonl"
		ok "-l json: a path that is not UTF-8" sh -c '"$1" -l json | grep -q "\"id\": \"latin\""' - "$bin"
		rm -r "$C/projects/-$(printf '\377')"
	}
	# without a terminal, or when it went away, the list ran for ever at full speed
	for i in 'cat /dev/null | "$1"' '"$1" </dev/null' '"$1" <&-'; do
		ok "no terminal: $i" [ "$(TERM=xterm timeout 5 sh -c "$i >/dev/null 2>&1; echo \$?" - "$bin")" = 2 ]
	done
	printf '#!/bin/sh\ntrap "" HUP\nexec "%s"\n' "$bin" > "$T/nohup"; chmod +x "$T/nohup"
	TERM=xterm "$top/tests/unit" --type "$T/nohup" j HANGUP >/dev/null; ok "the terminal goes away: it ends" [ $? -eq 1 ]

	# old versions: no origin, the title in "summary", subagents next to the sessions
	{ echo '{"type":"summary","summary":"Old title","leafUuid":"u1"}'; echo '{"type":"summary","summary":"Of another","leafUuid":"u9"}'; echo '{"type":"user","isMeta":true,"cwd":"/w","message":{"content":"Caveat: x"}}'
		echo '{"type":"user","message":{"content":"<command-name>/x</command-name>"}}'; echo '{"type":"user","message":{"content":[{"type":"text","text":"typed"}]},"uuid":"u1"}'
		echo '{"type":"user","isSidechain":true,"message":{"content":"sub"}}'; } > "$P/old.jsonl"
	sed 1d "$P/old.jsonl" > "$P/old2.jsonl"
	for i in old other; do echo "{\"type\":\"user\",\"isSidechain\":true,\"sessionId\":\"$i\",\"message\":{\"content\":\"sub\"}}" > "$P/agent-$i.jsonl"; done
	name() { run -l | awk -F'\t' -v i="$1" '$2 == i { print $7 }'; }
	ok "claude, old: title" [ "$(name old)" = "Old title" ]
	ok "claude, old: only what was typed counts" [ "$(run -l | awk -F'\t' '$2 == "old" { print $4 }')" = 1 ]
	ok "claude, old: first message, not the title of another" [ "$(name old2)" = typed ]
	ok "claude, old: subagents are not sessions" no listed agent-old
	ok "claude, old: deletes" run -d old --yes >/dev/null
	ok "claude, old: with its subagent" gone "$P/old.jsonl" "$P/agent-old.jsonl"
	ok "claude, old: only its own" here "$P/old2.jsonl" "$P/agent-other.jsonl"
	rm "$P/old2.jsonl" "$P/agent-other.jsonl"

	# HOME without a slash wrote a byte too many (seen with ASan)
	ok "-d ~ with HOME=home" sh -c 'cd "$1" && HOME=home "$2" -d "~" --yes 2>&1 | grep -qx "No sessions in /home"' - "$T" "$bin"

	# long arguments typed in the list were cut at 1023 bytes
	mkdir -p "$HOME/w"
	printf '{"type":"user","cwd":"%s","origin":{"kind":"human"},"message":{"content":"hi"}}\n' "$HOME/w" > "$P/typed.jsonl"
	touch -t 202001010000 "$P/typed.jsonl"
	long=$(printf '%03000d' 0) cr=$(printf '\r')
	(cd "$HOME/w" && TERM=xterm LLM_SESSIONS_TERMINAL='' OUT=$T/out "$top/tests/unit" --type "$bin" a "$long" "$cr" j "$cr" >/dev/null)
	ok "3000 bytes of arguments arrive whole" [ "$(cat "$T/out" 2>/dev/null)" = "$(printf -- '--resume\ntyped\n%s' "$long")" ]

	# opened in this terminal, PWD was still the old directory
	if [ -r /proc/self/environ ]; then
		mkdir -p "$HOME/w x"
		printf '{"type":"user","cwd":"%s","origin":{"kind":"human"},"message":{"content":"where am I"}}\n' "$HOME/w x" > "$P/pwd.jsonl"
		touch -t 202001010000 "$P/pwd.jsonl"
		printf '#!/bin/sh\ntr "\\0" "\\n" < /proc/$$/environ | grep ^PWD= > "%s/pwd"\n' "$T" > "$T/bin/claude.new"; chmod +x "$T/bin/claude.new"
		mv "$T/bin/claude" "$T/bin/claude.old"; mv "$T/bin/claude.new" "$T/bin/claude"
		(cd "$T" && TERM=xterm LLM_SESSIONS_TERMINAL='' "$top/tests/unit" --type "$bin" / "where am" "$cr" j "$cr" >"$T/shown")
		ok "PWD is the session's directory" [ "$(cat "$T/pwd" 2>/dev/null)" = "PWD=$HOME/w x" ]
		ok "the command shown can be pasted" grep -qF "cd '$HOME/w x' && claude" "$T/shown"
		mv "$T/bin/claude.old" "$T/bin/claude"; rm "$P/pwd.jsonl"
	else skipped "PWD (no /proc)"; fi

	# a filter of more than 1023 bytes was refused, as over 8191
	ok "a filter of 1500 bytes" sh -c '! "$1" --type "$2" / "$3" "$4" q | grep -q "too long"' - "$top/tests/unit" "$bin" "$(printf '%01500d' 0)" "$cr"

	# in the list and in what -d says, control characters of a path
	printf '{"type":"user","cwd":"/odd\\u001b[2Jdir","origin":{"kind":"human"},"message":{"content":"odd"}}\n' > "$P/odd.jsonl"
	ok "list: control characters of a path" sh -c 'TERM=xterm "$1" --type "$2" q | grep -q "/odd�\[2Jdir"' - "$top/tests/unit" "$bin"
	printf '#!/bin/sh\nexec "%s" -d odd\n' "$bin" > "$T/bin/odd"; chmod +x "$T/bin/odd"
	"$top/tests/unit" --type "$T/bin/odd" "n$cr" > "$T/shown"
	ok "-d: control characters of a path" grep -q "/odd�\[2Jdir" "$T/shown"
	rm "$P/odd.jsonl"
	# a line break there cut the line
	printf '{"type":"user","cwd":"/br\\nEAK","message":{"content":"x"}}\n' > "$P/br.jsonl"
	printf '#!/bin/sh\nexec "%s" -- "x\nMORE"\n' "$bin" > "$T/bin/br"; chmod +x "$T/bin/br"
	TERM=xterm "$top/tests/unit" --type "$T/bin/br" q > "$T/shown"
	ok "list: a line break in a path" grep -q "/br�EAK.*1 session" "$T/shown"
	ok "list: a line break in the arguments" grep -q "x�MORE" "$T/shown"
	rm "$P/br.jsonl"

	# what did not fit in an answer was the answer to the next question
	for i in 1 2; do printf '{"type":"user","cwd":"/long","message":{"content":"x"}}\n' > "$P/long$i.jsonl"; done
	printf '#!/bin/sh\nexec "%s" -d /long\n' "$bin" > "$T/bin/long"; chmod +x "$T/bin/long"
	"$top/tests/unit" --type "$T/bin/long" "$(printf '%063d' 0)y$cr" "$cr" >/dev/null
	ok "-d: a long answer is only one" here "$P/long1.jsonl" "$P/long2.jsonl"
	rm "$P/long1.jsonl" "$P/long2.jsonl"

	# d: Delete or Hide, starting on Hide; t: the hidden ones, with Delete or Show, starting on Show
	keys() { (cd "$HOME/w" && TERM=xterm "$top/tests/unit" --type "$bin" "$@"); }
	H=$HOME/.local/share/llm-sessions/hidden.json left=$(printf '\033OD') esc=$(printf '\033')
	printf '{"type":"user","cwd":"%s","origin":{"kind":"human"},"message":{"content":"find me"}}\n' "$HOME/w" > "$P/typed.jsonl"
	touch -t 202001010000 "$P/typed.jsonl"
	keys j d "$esc" q >/dev/null; keys j d n q >/dev/null
	ok "d, Esc or n: nothing" gone "$H"
	ok "listed before hiding" sh -c 'echo "$1" | grep -q "find me"' - "$(keys q)"
	keys j d "$cr" q > "$T/hiding"
	ok "hidden: says how to see them" grep -q "press T to see" "$T/hiding"
	ok "hidden, not deleted" here "$H" "$P/typed.jsonl" "$P/other.jsonl"
	ok "hidden: only that one" [ "$(run -l json,hide | tr -d ' \n' | grep -o '"hidden":true' | wc -l)" -eq 1 ]
	ok "hidden: not in the list" sh -c '! echo "$1" | grep -q "find me"' - "$(keys q)"
	ok "hidden: with T" sh -c 'echo "$1" | grep -q "find me"' - "$(keys T q)"
	keys T j d "$esc" q >/dev/null
	ok "hidden: d, Esc: still there" grep -q typed "$H"
	keys T j d "$cr" q >/dev/null
	ok "shown again" sh -c 'echo "$1" | grep -q "find me"' - "$(keys q)"
	cp "$P/typed.jsonl" "$P/typed2.jsonl"; touch -t 201901010000 "$P/typed2.jsonl"
	keys j j d "$left" "$cr" q >/dev/null
	ok "d, left, Enter: deleted, and only that one" here "$P/typed.jsonl"
	ok "d, left, Enter: gone" gone "$P/typed2.jsonl"
	# space: what is chosen is where d starts from then on, only for that tool
	R=$HOME/.local/share/llm-sessions/prefs.json
	cp "$P/typed.jsonl" "$P/typed3.jsonl"; touch -t 201901010000 "$P/typed3.jsonl"
	keys j j d ' ' "$esc" q >/dev/null; ok "marked, Esc: not kept" gone "$R"
	keys j j d ' ' ' ' "$left" "$esc" q >/dev/null; ok "marked and unmarked: not kept" gone "$R"
	keys j j d ' ' "$left" "$cr" q >/dev/null
	ok "marked, deleted: kept for claude" [ "$(tr -d ' \n' < "$R")" = '{"claude":{"delete_first":true}}' ]
	ok "marked, deleted: gone" gone "$P/typed3.jsonl"
	cp "$P/typed.jsonl" "$P/typed3.jsonl"; touch -t 201901010000 "$P/typed3.jsonl"
	keys j j d "$cr" q >/dev/null; ok "then d, Enter deletes" gone "$P/typed3.jsonl"
	keys j d ' ' "$left" "$cr" q >/dev/null
	ok "marked, hidden: back to Hide" [ "$(tr -d ' \n' < "$R")" = '{"claude":{"delete_first":false}}' ]
	ok "marked, hidden: not deleted" here "$P/typed.jsonl"
	ok "-d deletes a hidden one" run -d typed --yes >/dev/null
	ok "deleted: no longer noted as hidden" no grep -q typed "$H"

	# --hide, --show and the question of -d
	F=$HOME/.claude/projects/-w; mkdir -p "$HOME/y"
	for i in hh1 hh2 k1; do printf '{"type":"user","cwd":"%s","origin":{"kind":"human"},"message":{"content":"hi"}}\n' "$HOME/y" > "$F/$i.jsonl"; done
	hid() { run -l hide | cut -f2 | sort | tr '\n' ' '; }
	ok "--hide: an id" [ "$(run --hide hh1)" = hh1 ]
	ok "--hide: again, nothing changes" [ -z "$(run --hide hh1)" ]
	ok "--hide: the start of several, refused" no run --hide hh 2>/dev/null
	ok "--hide: an id after its start, refused" [ "$(run --hide hh hh2 2>/dev/null)" = hh2 ]
	ok "--show: the same id twice" [ "$(run --show hh2 hh2)" = hh2 ]
	ok "--hide: the start of one" [ "$(run --hide k)" = k1 ]
	ok "--hide: unknown" no run --hide zzz 2>/dev/null
	ok "--hide: --yes refused" no run --hide hh2 --yes 2>/dev/null
	ok "--hide: only those" [ "$(hid)" = "hh1 k1 " ]
	ok "-l: without the hidden ones" [ "$(run -l | cut -f2 | grep -cx 'hh1\|hh2\|k1')" = 1 ]
	ok "-l json: without them" no sh -c '"$1" -l json | grep -q "\"hidden\": true"' - "$bin"
	ok "-l hide,json" [ "$(run -l hide,json | grep -c '"id"')" = 2 ]
	ok "--list=json,hide" [ "$(run --list=json,hide | grep -c '"id"')" = 2 ]
	ok "-l claude,hide: both" [ "$(run -l claude,hide | cut -f1,2 | sort | tr '\t\n' '  ')" = "claude hh1 claude k1 " ]
	ok "-l codex: none of claude" [ -z "$(run -l codex)" ]
	ok "-l codex,claude: as -l" [ "$(run -l codex,claude)" = "$(run -l)" ]
	for i in clau Claude claude,nope hidden json, hide,xml ,; do ok "-l $i: refused" no run -l $i 2>/dev/null; done
	ok "--hide: a directory" [ "$(run --hide "$HOME/y")" = hh2 ]
	ok "--show: an id" [ "$(run --show k1)" = k1 ]
	ok "--show: a directory" [ "$(run --show "$HOME/y" | sort | tr '\n' ' ')" = "hh1 hh2 " ]
	ok "--show: all" [ -z "$(hid)" ]
	ask() { "$top/tests/unit" --type "$T/bin/ask" "$1$cr" >"$T/asked"; }
	printf '#!/bin/sh\nexec "%s" -d k1\n' "$bin" > "$T/bin/ask"; chmod +x "$T/bin/ask"
	ask ''; ok "-d, Enter: nothing" [ -z "$(hid)" ]
	ask h; ok "-d, h: hidden" [ "$(hid)" = "k1 " ]
	ok "-d, h: offered" grep -q 'h = Hide' "$T/asked"
	ask h; ok "-d on a hidden one: not offered" no grep -q 'h = Hide' "$T/asked"
	ok "-d, h: not deleted" here "$F/k1.jsonl"
	ask y; ok "-d, y: deleted" gone "$F/k1.jsonl"

	# an open session is closed before deleting it, or its client writes it back
	if [ -r /proc/self/stat ]; then
		mkdir -p "$C/sessions"
		open() { # id, what it does on SIGTERM, kind
			cp "$P/other.jsonl" "$P/$1.jsonl"
			sh -c "trap '$2' TERM; : > '$T/ready'; while :; do sleep 0.1; done" & pid=$!
			while [ ! -e "$T/ready" ]; do sleep 0.1; done; rm "$T/ready"
			printf '{"sessionId":"%s","pid":%d,"procStart":"%s","status":"idle","kind":"%s"}' "$1" $pid "$(sed 's/.*) //' /proc/$pid/stat | cut -d' ' -f20)" "${3:-interactive}" > "$C/sessions/$pid.json"
		}
		open writes "echo back > \"$P/writes.jsonl\"; exit"
		ok "open session: deleted" run -d writes --yes >/dev/null
		kill $pid 2>/dev/null; wait $pid 2>/dev/null  # if it was left open, it writes now
		ok "open session: closed first, not written back" gone "$P/writes.jsonl"
		open stays ":"
		ok "open session that does not close: refused" no run -d stays --yes 2>/dev/null
		ok "open session that does not close: kept" here "$P/stays.jsonl"
		kill -9 $pid; wait $pid 2>/dev/null
		# one in the background was taken for not open: deleted, and its client could write it back
		open back exit background
		ok "open in the background: refused" sh -c '! "$1" -d back --yes 2>&1 </dev/null | grep -qx back && "$1" -d back --yes 2>&1 </dev/null | grep -q "in the background"' - "$bin"
		ok "open in the background: kept" here "$P/back.jsonl"
		ok "open in the background: not closed" kill -0 $pid
		kill -9 $pid; wait $pid 2>/dev/null
		ok "ended there: deleted" run -d back --yes >/dev/null
	else skipped "open sessions (no /proc)"; fi
fi

# windows and reloading: a fake terminal and a fake client that saves its session a while after starting; apart, as it waits
windows() {
	n=0 bad=0
	W=$T/win D=$T/win/.claude/projects/-d; mkdir -p "$D" "$W/bin" "$W/d d"
	said() { printf '{"type":"user","cwd":"%s","origin":{"kind":"human"},"message":{"content":"%s"}}\n' "$W/d d" "$2" > "$D/$1.jsonl"; }
	said old before; touch -t 202601010000 "$D/old.jsonl"  # a recent one could be open: it would ask
	printf '#!/bin/sh\n"$@" &\n' > "$W/bin/term"
	cat > "$W/bin/claude" <<-EOF
		#!/bin/sh
		{ echo "\$PWD"; printf '<%s>' "\$@"; } > "$W/\${1:-new}"; echo "\$TMUX_PANE\$WINDOW" > "$W/window"
		[ -n "\$1" ] || { sleep 1; sed 's/before/ZQXJ/' "$D/old.jsonl" > "$D/new.jsonl"; }
	EOF
	chmod +x "$W/bin/term" "$W/bin/claude"
	cr=$(printf '\r') focus=$(printf '\033[I')
	keys() { (cd "$W/d d" && HOME=$W PATH=$W/bin:$PATH LLM_SESSIONS_TERMINAL=$W/bin/term TERM=xterm "$top/tests/unit" --type "$bin" "$@"); }
	keys n "$cr" SEE:ZQXJ q > "$T/win.out"
	ok "new window: the new session shows up by itself" [ $? = 0 ]
	ok "new window: started in its directory" [ "$(head -1 "$W/new")" = "$W/d d" ]
	keys j j "$cr" "SH:for i in 1 2 3 4 5 6 7 8 9; do [ -s '$W/--resume' ] && exit; sleep .2; done; exit 1" q > "$T/win.out"
	ok "new window: resumes" [ $? = 0 ]
	ok "new window: that session, in its directory" [ "$(cat "$W/--resume")" = "$W/d d
<--resume><old>" ]
	late="SH:sed 's/before/VKWY/' '$D/old.jsonl' > '$D/late.jsonl'"
	keys "$late" j k q > "$T/win.out"
	ok "without the focus nor a new window, it does not reload" no grep -q VKWY "$T/win.out"
	rm "$D/late.jsonl"
	keys "$late" "$focus" SEE:VKWY q > "$T/win.out"
	ok "reloads when it gets the focus" [ $? = 0 ]

	# real ones: tmux and screen, whichever there are, in the terminal of the test
	real=
	SCREENDIR=$(mktemp -d /tmp/ls.XXXXXX); export SCREENDIR  # the path of a socket must be short
	printf 'deflogin off\nstartup_message off\n' > "$W/screenrc"
	echo 'set -g focus-events on' > "$W/tmux.conf"
	for m in tmux screen; do
		command -v $m >/dev/null || continue
		real=1; rm -f "$W/new" "$W/window" "$D/late.jsonl" "$D/new.jsonl"
		if [ $m = tmux ]; then set -- tmux -u -f "$W/tmux.conf" -S "$SCREENDIR/tmux" new-session; second=%1
		else set -- screen -U -c "$W/screenrc" -S "llm$$"; second=1; fi
		{ printf '#!/bin/sh\nunset LLM_SESSIONS_TERMINAL STY TMUX TMUX_PANE WINDOW\nexec'; printf ' "%s"' "$@" "$bin"; echo; } > "$W/bin/inside"; chmod +x "$W/bin/inside"
		(bin=$W/bin/inside; keys SEE:before "$late" "$(printf '\033[O')" "$focus" SEE:VKWY n "$cr" SEE:ZQXJ q > "$T/win.out")
		ok "$m: reloaded with the focus, and back in the list after the window" [ $? = 0 ]
		ok "$m: it is another window" [ "$(cat "$W/window")" = $second ]
		ok "$m: in its directory" [ "$(head -1 "$W/new")" = "$W/d d" ]
		if [ $m = tmux ]; then tmux -S "$SCREENDIR/tmux" kill-server; else screen -S "llm$$" -X quit; fi >/dev/null 2>&1
	done
	rm -rf "$SCREENDIR"
	[ -n "$real" ] || skipped "a real window (no tmux nor screen)"
	echo "$n $bad" > "$T/windows"
}
win=; if has "Claude Code"; then windows & win=$!; fi

tab=$(printf '\t')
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
	# .json, before 0.39: alone, resumed (goes on in a .jsonl next to it), and next to the .jsonl of another
	old() { printf '{\n  "sessionId": "%s",\n  "messages": [\n    { "type": "user", "content": "<session_context>" },\n    { "type": "user", "content": [ { "text": "old one" } ] },\n    { "type": "gemini", "content": "yes" }, { "type": "user", "content": "bye" }\n  ]%s\n}\n' "$1" "$3" > "$G/chats/session-$2.json"; }
	O1=44444444-4444-4444-8444-444444444444 O2=55555555-5555-4555-8555-555555555555 O3=66666666-6666-4666-8666-666666666666
	old $O1 o1 ', "kind": "main", "summary": "Old title"'; old $O2 o2; chat $O2 o2; old $O3 b; old $S sub ', "kind": "subagent"'
	: > "$G/logs/session-$O1.jsonl"; echo '{' > "$G/chats/session-broken.json"
	ok "gemini, old: messages and title" [ "$(run -l gemini | grep $O1 | cut -f4,7)" = "2${tab}Old title" ]
	ok "gemini, old: title from the first message" [ "$(run -l gemini | grep $O3 | cut -f7)" = "old one" ]
	ok "gemini, old: resumed, listed once" [ "$(run -l gemini | grep -c $O2)" = 1 ]
	ok "gemini, old: no subagents" no listed $S
	ok "gemini, old: deletes" run -d $O1 $O2 $O3 --yes >/dev/null
	ok "gemini, old: all of it" gone "$G/chats/session-o1.json" "$G/logs/session-$O1.jsonl" "$G/chats/session-o2.json" "$G/chats/session-o2.jsonl" "$G/chats/session-b.json"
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
		# with a decimal comma the time zone was lost
		comma=; for l in $(locale -a 2>/dev/null | grep -E '^(es|de|fr|it|pt)_' | head -8); do [ "$(LC_ALL=$l locale decimal_point)" = , ] && comma=$l && break; done
		if [ -n "$comma" ]; then
			sqlite3 "$A/conversation_summaries.db" "update conversation_summaries set last_modified_time = '2026-12-25 10:00:00.83+02:00' where conversation_id = 'one';"
			for l in C "$comma"; do
				ok "agy: time zone in $l" [ "$(LC_ALL=$l "$bin" -l agy </dev/null | awk -F'\t' '$2 == "one" { print $6 }')" = 1798185601 ]
			done
		else skipped "decimal comma (no such locale)"; fi
		# "#", "?" and "%" in the path cut the name of the database
		ln -s "$HOME" "$T/h#a?b%41"
		ok "agy: # ? % in HOME" [ "$(HOME="$T/h#a?b%41" run -l agy | cut -f2,4 | sort | tr '\t\n' '  ')" = "one 1 two 2 " ]
		ok "agy: HOME starting with //" [ "$(HOME="/$HOME" run -l agy | cut -f2,4 | sort | tr '\t\n' '  ')" = "one 1 two 2 " ]
		ok "-l agy: only agy" [ "$(run -l agy | cut -f1 | sort -u)" = agy ]
	mkdir -p "$HOME/z"
	printf '{"type":"user","cwd":"%s","origin":{"kind":"human"},"message":{"content":"aligned"}}\n' "$HOME/z" > "$HOME/.claude/projects/-w/zz.jsonl"
	sqlite3 "$A/conversation_summaries.db" "insert into conversation_summaries values ('zz2', 'aligned', '', '[\"file://$HOME/z\"]', '2026-12-25 10:00:00+00:00', 0);"
	(cd "$HOME/z" && TERM=linux "$top/tests/unit" --type "$bin" q > "$T/aligned")
	ok "1 msg, not 1 msgs" sh -c 'grep -q "1 msg  " "$1" && ! grep -q " 1 msgs" "$1"' - "$T/aligned"
	ok "titles aligned: claude" grep -qF '[claude] aligned' "$T/aligned"
	ok "titles aligned: agy" grep -qF '[agy]    aligned' "$T/aligned"
	ok "-l agy,claude: both" [ "$(run -l agy,claude | cut -f1 | sort -u | tr '\n' ' ')" = "agy claude " ]
	# a client that deletes as agy does, or fails
	cat > "$T/bin/agy" <<-EOF
		#!/bin/sh
		[ "\$1" != --version ] || { echo 1.5.19; exit; }
		[ "\$1 \$2 \$3 \$#" = "conversations clean --yes 4" ] || exit 9
		[ "\$4" != two ] || { echo working; echo "it is busy" >&2; exit 1; }
		sqlite3 "$A/conversation_summaries.db" "delete from conversation_summaries where conversation_id = '\$4'"; rm "$A/conversations/\$4.db"
	EOF
	ok "agy: deletes" [ "$(run -d one --yes)" = one ]
	ok "agy: gone, and only that" [ "$(run -l agy | cut -f2 | sort | tr '\n' ' ')" = "two zz2 " ]
	ok "agy: says why it failed" [ "$(run -d two --yes 2>&1)" = "two: it is busy" ]
	ok "agy: still there" listed two
	else skipped "agy (no sqlite3 command)"; fi
fi

if has opencode && command -v sqlite3 >/dev/null; then
	O=$T/o#a?b%41
	mkdir -p "$O/.local/share/opencode" "$T/obin"; printf '#!/bin/sh\n' > "$T/obin/opencode"; chmod +x "$T/obin/opencode"
	sqlite3 "$O/.local/share/opencode/opencode.db" "create table session_v2 (id, directory, title, time_updated, parent_id, time_archived);
		create table session_message (session_id, data, type, seq); insert into session_v2 values ('ses_1', '/w', 'Open', 1000, null, null);
		insert into session_message values ('ses_1', '{\"text\":\"hi\"}', 'user', 1);"
	ok "opencode: # ? % in HOME" [ "$(HOME=$O PATH=$T/obin:$PATH run -l opencode | cut -f2,4,7 | tr '\t' ' ')" = "ses_1 1 Open" ]
	ok "opencode: HOME starting with //" [ "$(HOME=/$O PATH=$T/obin:$PATH run -l opencode | cut -f2)" = ses_1 ]
	db=$O/.local/share/opencode/opencode.db
	sqlite3 "$db" "insert into session_v2 values ('ses_2', '/w', 'Other', 1000, null, null);"
	cat > "$T/obin/opencode" <<-EOF
		#!/bin/sh
		[ "\$1" != --version ] || { echo 2.6.6; exit; }
		[ "\$1 \$2 \$#" = "session delete 3" ] && [ "\$TMPDIR" = "$O/.cache/opencode/tmp" ] && [ -d "\$TMPDIR" ] || exit 9
		[ "\$3" != ses_2 ] || { echo "it is busy"; exit 1; }
		sqlite3 "$db" "delete from session_v2 where id = '\$3'; delete from session_message where session_id = '\$3'"
	EOF
	oc() { HOME=$O PATH=$T/obin:$PATH run "$@"; }
	ok "opencode: deletes" [ "$(oc -d ses_1 --yes)" = ses_1 ]
	ok "opencode: gone, and only that" [ "$(oc -l opencode | cut -f2)" = ses_2 ]
	ok "opencode: says why it failed" [ "$(oc -d ses_2 --yes 2>&1)" = "ses_2: it is busy" ]
	ok "opencode: still there" [ "$(oc -l opencode | cut -f2)" = ses_2 ]
fi

if has "Copilot CLI"; then
	O=$T/cop; mkdir -p "$O/.copilot/session-state" "$T/obin"; printf '#!/bin/sh\n' > "$T/obin/copilot"; chmod +x "$T/obin/copilot"
	yaml() { d=$O/.copilot/session-state/$1; mkdir "$d"; echo '{"type":"user.message","data":{"content":"hi"}}' > "$d/events.jsonl"; printf "id: $1\ncwd: /a  b\nname: $2\nuser_named: false\n" > "$d/workspace.yaml"; }
	yaml a 'Plain'; yaml b '>-\n  Folded\n  in two'; yaml c '|\n  Block'; yaml d 'Long plain\n  goes on'; yaml e "'It''s: one'"; yaml f '"Say \\"x\\"\n  \\u00f1"'; yaml g '"a \\x41 b\\_c"'; yaml h '"odd \\q"'
	ok "copilot: names of every kind" [ "$(HOME=$O PATH=$T/obin:$PATH run -l copilot | sort -k2 | cut -f7 | tr '\n' '|')" = "Plain|Folded in two|Block|Long plain goes on|It's: one|Say \"x\" ñ|a A b c|odd \\q|" ]
	ok "copilot: directory as it is" [ "$(HOME=$O PATH=$T/obin:$PATH run -l copilot | cut -f3 | sort -u)" = "/a  b" ]
fi

if has Codex; then
	X=$HOME/.codex/sessions/2026/12/26
	mkdir -p "$X"
	printf '{"type":"session_meta","payload":{"id":"cx1","cwd":"/w"}}\n' > "$X/rollout-1.jsonl"
	{ cat "$X"/*.jsonl | head -1 | sed 's/cx1/cx2/g'
		for i in '# AGENTS.md instructions for /w\n\n<INSTRUCTIONS>\nx\n</INSTRUCTIONS>' '<environment_context>' '# AGENTS.md instructions are ignored, why?'; do
			printf '%s\n' "{\"type\":\"response_item\",\"payload\":{\"type\":\"message\",\"role\":\"user\",\"content\":[{\"type\":\"input_text\",\"text\":\"$i\"}]}}"; done; } > "$X/rollout-cx2.jsonl"
	cli() { printf '#!/bin/sh\n[ "$1" = --version ] && echo "codex-cli %s" || echo "$@" > "%s"\n' $1 "$T/codex.out" > "$T/bin/codex"; chmod +x "$T/bin/codex"; }
	cli 0.139.0
	ok "codex: AGENTS.md is not a message" [ "$(run -l codex | awk -F'\t' '$2 == "cx2" { print $4, $7 }')" = "1 # AGENTS.md instructions are ignored, why?" ]
	rm "$X/rollout-cx2.jsonl"
	ok "codex 0.139.0: says what it needs" sh -c '"$1" -d cx1 --yes 2>&1 | grep -q "needs Codex 0.140.0"' - "$bin"
	ok "codex 0.139.0: not asked to delete" gone "$T/codex.out"
	cli 0.140.0
	ok "codex 0.140.0: deletes" run -d cx1 --yes >/dev/null
	ok "codex 0.140.0: its own command" [ "$(cat "$T/codex.out")" = "delete --force cx1" ]
	# with a closed descriptor, the file for its output took the place; SQLite fills them, so a HOME without databases
	mkdir "$T/cx"; cp -r "$HOME/.codex" "$T/cx"
	printf '#!/bin/sh\n[ "$1" = --version ] && echo 0.140.0 && exit\nread -r x && exit 6; echo out && echo err >&2 || exit 5\n' > "$T/bin/codex"
	ok "closed input" env HOME="$T/cx" sh -c '"$1" -d cx1 --yes >/dev/null <&-' - "$bin"
	ok "closed output" env HOME="$T/cx" sh -c '"$1" -d cx1 --yes >&- </dev/null' - "$bin"
	ok "closed errors" env HOME="$T/cx" sh -c '"$1" -d cx1 --yes >/dev/null 2>&- </dev/null' - "$bin"
	ok "all closed" env HOME="$T/cx" sh -c '"$1" -d cx1 --yes <&- >&- 2>&-' - "$bin"
	cli 0.140.0
	# d starts on Delete, as codex does it itself
	rm "$T/codex.out"
	mkdir -p "$HOME/x"
	printf '{"type":"session_meta","payload":{"id":"cx2","cwd":"%s"}}\n' "$HOME/x" > "$X/rollout-2.jsonl"
	(cd "$HOME/x" && TERM=xterm "$top/tests/unit" --type "$bin" j d "$(printf '\r')" q >/dev/null)
	ok "codex: d, Enter deletes" [ "$(cat "$T/codex.out")" = "delete --force cx2" ]
fi

# t and T: which session Enter opens tells where the cycle is
if has "Claude Code" && has Codex && has "Gemini CLI"; then
	Y=$T/cycle; mkdir -p "$Y/w" "$Y/bin" "$Y/.claude/projects/-w" "$Y/.codex/sessions" "$Y/.gemini/tmp" "$Y/.local/share/llm-sessions"
	for c in claude codex gemini; do printf '#!/bin/sh\necho "RAN %s $*."\n' $c > "$Y/bin/$c"; chmod +x "$Y/bin/$c"; done
	for i in seen hid; do printf '{"type":"user","cwd":"%s","message":{"content":"x"}}\n' "$Y/w" > "$Y/.claude/projects/-w/$i.jsonl"; done
	printf '{"type":"session_meta","payload":{"id":"cx","cwd":"%s"}}\n{"type":"response_item","payload":{"type":"message","role":"user","content":[{"type":"input_text","text":"x"}]}}\n' "$Y/w" > "$Y/.codex/sessions/rollout-cx.jsonl"
	touch -t 202601010000 "$Y/.claude/projects/-w/"*; touch -t 202601020000 "$Y/.codex/sessions/"*
	echo '{"claude":{"hid":true}}' > "$Y/.local/share/llm-sessions/hidden.json"
	cp -rp "$Y" "$T/cycle1"; rm "$T/cycle1/.codex/sessions/"*; cp -rp "$Y" "$T/cycle2"
	opens() { h=$1; shift; (cd "$Y/w" && HOME=$h PATH=$Y/bin:$PATH LLM_SESSIONS_TERMINAL= TERM=xterm "$top/tests/unit" --type "$bin" "$@" j "$cr" | grep -ao 'RAN [^.]*'); }
	cr=$(printf '\r'); pids=
	for k in t 't t' 't t t' 't t t t' T 'T T' 'T T T' 'T T T T' 'T t'; do opens "$Y" $k > "$T/cycle.$k" & pids="$pids $!"; done 2>/dev/null
	opens "$T/cycle1" t > "$T/cycle.one" & pids="$pids $!"
	opens "$T/cycle2" T T j d "$(printf '\033OC')" "$cr" k k > "$T/cycle.last" & pids="$pids $!"
	wait $pids
	at() { ok "cycle: $1" [ "$(cat "$T/cycle.$1")" = "RAN $2" ]; }
	at t "claude --resume seen"; at 't t' "codex resume cx"; at 't t t' "claude --resume hid"; at 't t t t' "codex resume cx"
	at T "claude --resume hid"; at 'T T' "codex resume cx"; at 'T T T' "claude --resume seen"; at 'T T T T' "codex resume cx"; at 'T t' "codex resume cx"
	at one "claude --resume hid"
	at last "claude --resume seen"
	# the order stays where it was when the tool is shown: written only once
	for i in 2 3; do cp -p "$Y/.claude/projects/-w/seen.jsonl" "$Y/.claude/projects/-w/seen$i.jsonl"; done
	(cd "$Y/w" && HOME=$Y PATH=$Y/bin:$PATH TERM=linux "$top/tests/unit" --type "$bin" t q > "$T/header")
	ok "header: the tool is shown" grep -q "tool: claude" "$T/header"
	ok "header: nothing before it moves" [ "$(grep -ao "order: " "$T/header" | wc -l)" -eq 1 ]
	ok "cycle: the last of a tool, hidden" grep -q '"cx"' "$T/cycle2/.local/share/llm-sessions/hidden.json"
fi

# every language: {placeholders} and " · " kept, and the boxes open; tests/lang.py says which text is wrong
if command -v python3 >/dev/null; then ok "translations keep placeholders" python3 -I tests/lang.py po/*.po; else skipped "placeholders (no python3)"; fi
mkdir -p "$T/pfx/bin" "$HOME/w"
cp "$bin" "$T/pfx/bin"
printf '{"type":"user","cwd":"%s","origin":{"kind":"human"},"message":{"content":"hi"}}\n' "$HOME/w" > "${P:-$T}/lang.jsonl"
utf8=$(locale -a 2>/dev/null | grep -iE '^[a-z]+_.*utf-?8$' | head -1)  # C.UTF-8 ignores LANGUAGE
if has "Claude Code" && [ -n "$utf8" ]; then
	langs=
	for po in po/*.po; do
		l=$(basename "$po" .po) d=$T/pfx/share/locale
		mkdir -p "$d/$l/LC_MESSAGES"
		msgfmt -o "$d/$l/LC_MESSAGES/llm-sessions.mo" "$po"
		(
			export LC_ALL="$utf8" LANGUAGE="$l" TERM=xterm
			cd "$HOME/w" && "$top/tests/unit" --type "$T/pfx/bin/llm-sessions" '?' x i x j i x d "$(printf '\033')" n "$(printf '\033')" e "$(printf '\033')" q > "$T/lang.$l"
			echo $? > "$T/lang.$l.rc"
			TEXTDOMAINDIR=$d gettext -d llm-sessions Hide > "$T/lang.$l.hide"
			"$T/pfx/bin/llm-sessions" -h > "$T/lang.$l.help"
		) &
		langs="$langs $!"
	done
	wait $langs
	for po in po/*.po; do
		l=$(basename "$po" .po)
		ok "$l: every box opens, and quits well" [ "$(cat "$T/lang.$l.rc")" = 0 ]
		ok "$l: translated" no grep -qx Hide "$T/lang.$l.hide"
		ok "$l: the button to hide is there" grep -qF "$(cat "$T/lang.$l.hide")" "$T/lang.$l"
		ok "$l: help" no grep -q '^Usage' "$T/lang.$l.help"
	done
else skipped "languages (no UTF-8 locale other than C)"; fi

wait $unit || bad=$((bad + 1))
if [ -n "$win" ]; then
	wait $win; ok "windows: to the end" [ -s "$T/windows" ]
	read -r wn wbad < "$T/windows" && n=$((n + wn)) bad=$((bad + wbad))
fi
echo "sessions: $n checks, $bad failed"
[ $bad -eq 0 ]
