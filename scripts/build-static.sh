#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Static build for this machine (x86_64, aarch64) in an Alpine (musl) container, from the tag v<version> if it exists, else HEAD:
# dist/llm-sessions-<version>-<machine>-linux.tar.gz with bin/, share/locale/, README.md and LICENSE.
set -eu
cd "$(dirname "$0")/.."
VERSION="${1:-$(git describe --tags --always --dirty | sed 's/^v//')}"
REF=HEAD
git rev-parse -q --verify "refs/tags/v${VERSION}" >/dev/null && REF="v${VERSION}"  # a released version builds exactly its tag
NAME="llm-sessions-${VERSION}-$(uname -m)-linux"
mkdir -p dist
rm -rf "dist/${NAME}" "dist/${NAME}.tar.gz"
git archive "${REF}" | docker run --rm -i -v "${PWD}/dist:/out" -e NAME="${NAME}" -e VERSION="${VERSION}" -e OWNER="$(id -u):$(id -g)" alpine:3 sh -euc '
	apk add -q build-base pkgconf gettext gettext-dev gettext-static ncurses-dev ncurses-static sqlite-dev sqlite-static jansson-dev jansson-static
	mkdir /src && cd /src && tar -x
	make LDFLAGS=-static PKG_CONFIG="pkg-config --static" CPPFLAGS=-DSTATIC_BUILD LDLIBS=-lintl LOCALEDIR=/usr/share/locale VERSION="${VERSION}"
	strip llm-sessions
	D="/out/${NAME}"
	install -Dm755 llm-sessions "${D}/bin/llm-sessions"
	for mo in po/*.mo; do l=$(basename "${mo}" .mo); install -Dm644 "${mo}" "${D}/share/locale/${l}/LC_MESSAGES/llm-sessions.mo"; done
	install -m644 README.md LICENSE "${D}/"
	tar -C /out -czf "/out/${NAME}.tar.gz" "${NAME}"
	chown -R "${OWNER}" /out
'
echo "dist/${NAME}.tar.gz"
