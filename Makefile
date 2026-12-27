# SPDX-License-Identifier: GPL-3.0-or-later
# make · make install (PREFIX=~/.local by default) · make po (refresh translations after changing messages) · make check (tests, in a temporary HOME) · make static (portable tarball, needs Docker)
# TOOLS="claude codex" builds only those (all by default); give it to make install too.
# CC, CFLAGS, CPPFLAGS, LDFLAGS and PKG_CONFIG from the environment are respected (Portage sets them).
PREFIX     ?= $(HOME)/.local
LOCALEDIR  ?= $(PREFIX)/share/locale
PKG_CONFIG ?= pkg-config
CFLAGS     ?= -O2 -g
VERSION    ?= $(shell git describe --tags --always --dirty 2>/dev/null | sed 's/^v//')
# without git, make install keeps the version given to make
ifeq ($(strip $(VERSION)),)
VERSION    := $(or $(shell sed 's, / .*,,' .version 2>/dev/null),unknown)
endif
ALL_TOOLS  := $(sort $(basename $(notdir $(wildcard src/tools/*.c))))
TOOLS      := $(ALL_TOOLS)
override TOOLS := $(sort $(TOOLS))
ifneq ($(filter-out $(ALL_TOOLS),$(TOOLS)),)
$(error Unknown tool: $(filter-out $(ALL_TOOLS),$(TOOLS)). There are: $(ALL_TOOLS))
endif
ifeq ($(TOOLS),)
$(error No tools to build. There are: $(ALL_TOOLS))
endif
TOOL_SRC   := $(TOOLS:%=src/tools/%.c)
# src/tools/<id>.mk, optional: the libraries that tool needs (PKGS += …)
TOOL_MK    := $(wildcard $(TOOLS:%=src/tools/%.mk))
PKGS       := ncursesw jansson
include $(TOOL_MK)
PKGS       := $(sort $(PKGS))
MY_CFLAGS  := -std=gnu11 -Wall -Wextra $(shell $(PKG_CONFIG) --cflags $(PKGS)) -DLOCALEDIR='"$(LOCALEDIR)"' -DVERSION='"$(VERSION)"'
# macOS: Homebrew's ncurses and gettext are keg-only, so point pkg-config and the compiler at them
ifeq ($(shell uname -s),Darwin)
BREW       := $(shell brew --prefix 2>/dev/null)
export PKG_CONFIG_PATH := $(BREW)/opt/ncurses/lib/pkgconfig:$(BREW)/opt/sqlite/lib/pkgconfig:$(PKG_CONFIG_PATH)
INTL_CFLAGS := -I$(BREW)/opt/gettext/include
INTL_LIBS   := -L$(BREW)/opt/gettext/lib -lintl
endif
MY_CFLAGS  += $(INTL_CFLAGS)
MY_LIBS    := $(shell $(PKG_CONFIG) --libs $(PKGS)) $(INTL_LIBS)

SRC   := $(wildcard src/*.c) $(TOOL_SRC)
OBJ   := $(SRC:.c=.o)
LANGS := $(basename $(notdir $(wildcard po/*.po)))
ifdef LINGUAS
LANGS := $(filter $(LINGUAS),$(LANGS))
endif
MO    := $(LANGS:%=po/%.mo)

# changes when the tools or their libraries do, to link again
ifneq ($(TOOLS) / $(PKGS),$(shell cat .tools 2>/dev/null))
$(shell echo '$(TOOLS) / $(PKGS)' > .tools)
endif

# the same for what is compiled into main.o
ifneq ($(VERSION) / $(LOCALEDIR),$(shell cat .version 2>/dev/null))
$(shell echo '$(VERSION) / $(LOCALEDIR)' > .version)
endif

all: llm-sessions $(MO)

llm-sessions: $(OBJ) .tools
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJ) $(MY_LIBS) $(LDLIBS)

%.o: %.c src/llm-sessions.h Makefile $(TOOL_MK)
	$(CC) $(MY_CFLAGS) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<
src/main.o: .version

po/%.mo: po/%.po
	msgfmt -c -o $@ $<

po/llm-sessions.pot: $(wildcard src/*.c src/tools/*.c)
	xgettext -L C --from-code=UTF-8 -k_ -kngettext:1,2 -kncount:1,2 --add-comments=TRANSLATORS --package-name=llm-sessions \
		--copyright-holder='Iván Vicente Escrivá Aparisi' --msgid-bugs-address=https://github.com/iescriva/llm-sessions/issues -o $@ $^
	sed -i '1s/.*/# Messages of llm-sessions./; 2s/YEAR/2026/; 4s/.*/# Iván Vicente Escrivá Aparisi, 2026./' $@

po: po/llm-sessions.pot
	for l in $(LANGS); do msgmerge -q -U --backup=none po/$$l.po $<; done

install: all
	mkdir -p $(DESTDIR)$(PREFIX)/bin
	install -m755 llm-sessions $(DESTDIR)$(PREFIX)/bin/llm-sessions
	for l in $(LANGS); do mkdir -p $(DESTDIR)$(LOCALEDIR)/$$l/LC_MESSAGES && install -m644 po/$$l.mo $(DESTDIR)$(LOCALEDIR)/$$l/LC_MESSAGES/llm-sessions.mo; done

tests/unit: tests/unit.c $(filter-out src/main.o,$(OBJ)) .tools
	$(CC) $(MY_CFLAGS) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $< $(filter-out src/main.o,$(OBJ)) $(MY_LIBS) $(LDLIBS)

check: llm-sessions tests/unit
	tests/check.sh

static:
	scripts/build-static.sh

clean:
	rm -f llm-sessions tests/unit .tools .version src/*.o src/tools/*.o po/*.mo

.PHONY: all po install check static clean
