#!/bin/bash
# Build a .deb of AndyPop (fork of mtPaint).
# Run from the top directory (where "configure" is), after the usual
# "make clean ; ./configure ... ; make" has NOT been run with another
# prefix - this script does its own configure + make with --prefix=/usr.
#
# Needs: build-essential, gettext, dpkg-dev (dpkg-deb, dpkg-shlibdeps), fakeroot
#   sudo apt install build-essential gettext dpkg-dev fakeroot

set -e

VERSION="4.0-1"                # change at each release of the fork
ARCH=$(dpkg --print-architecture)
TOP=$(pwd)
PKG="$TOP/_deb"
OUT="$TOP/andypop_${VERSION}_${ARCH}.deb"

[ -f ./configure ] || { echo "Run me from the directory containing ./configure"; exit 1; }

# 1. Clean build, installed under /usr (not /usr/local) inside the package
make clean 2>/dev/null || true
sh ./configure gtk3filesel intl --prefix=/usr
make

# 2. Install into a temporary tree
rm -rf "$PKG"
mkdir -p "$PKG"
make install DESTDIR="$PKG"
gzip -9n "$PKG"/usr/share/man/man1/*.1 2>/dev/null || true

# Icons and desktop entry
for n in 16 32 48 64 128 256; do
	install -Dm644 "icons/andypop_$n.png" \
		"$PKG/usr/share/icons/hicolor/${n}x${n}/apps/andypop.png"
done
install -Dm644 icons/andypop.svg "$PKG/usr/share/icons/hicolor/scalable/apps/andypop.svg"
install -Dm644 andypop.desktop "$PKG/usr/share/applications/andypop.desktop"
# File type of the compositions (.apop): without it they are seen as ZIP archives
install -Dm644 andypop-mime.xml "$PKG/usr/share/mime/packages/andypop.xml"

# Documentation required in a Debian package: licence and change logs
# (the GPL text itself is NOT copied: Debian points to /usr/share/common-licenses)
install -d "$PKG/usr/share/doc/andypop"
cat > "$PKG/usr/share/doc/andypop/copyright" <<COPYRIGHT
Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/
Upstream-Name: AndyPop
Source: https://andypop.org

Files: *
Copyright: 2004-2026 the authors of mtPaint and AndyPop (see the About window)
License: GPL-3+

License: GPL-3+
 This program is free software: you can redistribute it and/or modify it
 under the terms of the GNU General Public License as published by the Free
 Software Foundation, either version 3 of the License, or (at your option)
 any later version.
 .
 This program is distributed in the hope that it will be useful, but WITHOUT
 ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for
 more details.
 .
 On Debian systems, the complete text of the GNU General Public License
 version 3 can be found in /usr/share/common-licenses/GPL-3.
COPYRIGHT
# Debian-format change log (changelog.Debian.gz); the upstream NEWS is kept apart
cat > "$PKG/usr/share/doc/andypop/changelog.Debian" <<CHANGELOG
andypop (${VERSION}) unstable; urgency=low

  * AndyPop 4.0, fork of mtPaint 3.50.14 (see NEWS).

 -- Victor <vcopovi@gmail.com>  $(date -R)
CHANGELOG
gzip -9n "$PKG/usr/share/doc/andypop/changelog.Debian"
if [ -f NEWS ]; then
	install -Dm644 NEWS "$PKG/usr/share/doc/andypop/NEWS"
	gzip -9n "$PKG/usr/share/doc/andypop/NEWS"
fi

# Smaller binary
strip --strip-debug "$PKG/usr/bin/andypop" 2>/dev/null || true

# 3. Dependencies, worked out from the real binary
mkdir -p debian
printf 'Source: andypop\n\nPackage: andypop\nArchitecture: any\n' > debian/control
DEPS=$(dpkg-shlibdeps -O --ignore-missing-info -e "$PKG/usr/bin/andypop" 2>/dev/null | sed 's/^shlibs:Depends=//')
rm -rf debian
if [ -z "$DEPS" ]; then
	echo "WARNING: dpkg-shlibdeps found nothing, using a short default list" >&2
	DEPS="libgtk-3-0, libpng16-16, zlib1g"
fi
case "$DEPS" in *libc6*) ;; *) DEPS="libc6, $DEPS";; esac
case "$DEPS" in *zlib1g*) ;; *) DEPS="$DEPS, zlib1g";; esac

# 4. Control files
mkdir -p "$PKG/DEBIAN"
SIZE=$(du -sk "$PKG" | cut -f1)
cat > "$PKG/DEBIAN/control" <<CONTROL
Package: andypop
Version: $VERSION
Architecture: $ARCH
Maintainer: Victor <vcopovi@gmail.com>
Installed-Size: $SIZE
Depends: $DEPS
Section: graphics
Priority: optional
Conflicts: handypop, mtpaint, mtpaint-vc
Replaces: handypop, mtpaint, mtpaint-vc
Homepage: https://andypop.org
Description: painting program for pixel art and images (GTK3)
 Fork of mtPaint 3.50.14: layers and animation, compositions (.apop),
 text tool with effects, graphic effects without external dependencies,
 CMYK export for print workflows, and many interface improvements.
CONTROL

# 5. Normal permissions whatever the umask (dirs 755, files 644, program 755)
find "$PKG" -type d -exec chmod 755 {} +
find "$PKG/usr" -type f -exec chmod 644 {} +
chmod 755 "$PKG/usr/bin/andypop"

# 6. Checksums and the package itself
( cd "$PKG" && find usr -type f -exec md5sum {} + > DEBIAN/md5sums )
fakeroot dpkg-deb --build "$PKG" "$OUT"

echo
echo "Done: $OUT"
dpkg-deb -I "$OUT" | head -20
echo "Install with:  sudo apt install $OUT"