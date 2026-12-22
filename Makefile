# SPDX-License-Identifier: GPL-3.0-or-later
# make · make install (PREFIX=~/.local by default) · make po (refresh translations after changing messages) · make static (portable tarball, needs Docker)
# CC, CFLAGS, CPPFLAGS, LDFLAGS and PKG_CONFIG from the environment are respected (Portage sets them).
PREFIX     ?= $(HOME)/.local
LOCALEDIR  ?= $(PREFIX)/share/locale
PKG_CONFIG ?= pkg-config
CFLAGS     ?= -O2 -g
VERSION    ?= $(shell git describe --tags --always --dirty 2>/dev/null | sed 's/^v//' || echo unknown)
PKGS       := ncursesw sqlite3 jansson
MY_CFLAGS  := -std=gnu11 -Wall -Wextra $(shell $(PKG_CONFIG) --cflags $(PKGS)) -DLOCALEDIR='"$(LOCALEDIR)"' -DVERSION='"$(VERSION)"'
MY_LIBS    := $(shell $(PKG_CONFIG) --libs $(PKGS))

SRC   := $(wildcard src/*.c src/tools/*.c)
OBJ   := $(SRC:.c=.o)
LANGS := $(basename $(notdir $(wildcard po/*.po)))
ifdef LINGUAS
LANGS := $(filter $(LINGUAS),$(LANGS))
endif
MO    := $(LANGS:%=po/%.mo)

all: llm-sessions $(MO)

llm-sessions: $(OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(MY_LIBS) $(LDLIBS)

%.o: %.c src/llm-sessions.h Makefile
	$(CC) $(MY_CFLAGS) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

po/%.mo: po/%.po
	msgfmt -c -o $@ $<

po/llm-sessions.pot: $(SRC)
	xgettext -L C --from-code=UTF-8 -k_ -kngettext:1,2 -kncount:1,2 --add-comments=TRANSLATORS --package-name=llm-sessions \
		--copyright-holder='Iván Vicente Escrivá Aparisi' --msgid-bugs-address=https://github.com/iescriva/llm-sessions/issues -o $@ $^
	sed -i '1s/.*/# Messages of llm-sessions./; 2s/YEAR/2026/; 4s/.*/# Iván Vicente Escrivá Aparisi, 2026./' $@

po: po/llm-sessions.pot
	for l in $(LANGS); do msgmerge -q -U --backup=none po/$$l.po $<; done

install: all
	install -Dm755 llm-sessions $(DESTDIR)$(PREFIX)/bin/llm-sessions
	for l in $(LANGS); do install -Dm644 po/$$l.mo $(DESTDIR)$(LOCALEDIR)/$$l/LC_MESSAGES/llm-sessions.mo; done

static:
	scripts/build-static.sh

clean:
	rm -f llm-sessions $(OBJ) po/*.mo

.PHONY: all po install static clean
