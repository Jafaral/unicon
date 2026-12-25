#!/bin/sh
# Package targets/web, what unicon -web needs, as unicon-web: a .deb where
# dpkg-deb is installed and an .rpm where rpmbuild is.
#
#   web-package.sh <targets-dir> <version> <outdir>
#
# <targets-dir> is the directory targets of a build configured with
# --enable-web. Its files are the same for every machine, so one package
# of each kind serves every distribution, and it installs them in
# /usr/share/unicon/targets, where unicon looks after its own library
# directory. The normal packages do not need Emscripten: this one is made
# on its own, once (the Web job of packages.yml).
set -eu

if [ $# -ne 3 ] || [ ! -f "$1/web/page.html" ]; then
  echo "usage: $0 <targets-dir with web/page.html> <version> <outdir>" >&2
  exit 2
fi
targets=$(cd "$1" && pwd)
version=$2
here=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$3"
out=$(cd "$3" && pwd)

summary="Web pages of Unicon programs"
description="unicon -web makes a web page of a Unicon program and its files. This package
has what it needs: the Unicon run-time system for web pages."
share=usr/share/unicon/targets/web
doc=usr/share/doc/unicon-web

work=$(mktemp -d)
trap 'rm -r "$work"' EXIT
umask 022
mkdir -p "$work/root/$share" "$work/root/$doc"
cp "$targets/web/page.html" "$work/root/$share/"
cp "$here/doc/web-pages.md" "$work/root/$doc/"
# Debian's name for the licenses of what is in the package
sed -n '/^<script.*data-file="\/page\/licenses.txt"/,/^<\/script>/p' \
  "$targets/web/page.html" | sed '1d;$d' | base64 -d | gzip -dc \
  > "$work/root/$doc/copyright"
test -s "$work/root/$doc/copyright"

made=
if command -v dpkg-deb >/dev/null; then
  mkdir "$work/deb"
  cp -R "$work/root/." "$work/deb/"
  mkdir "$work/deb/DEBIAN"
  {
    echo "Package: unicon-web"
    echo "Version: $version"
    echo "Architecture: all"
    echo "Section: devel"
    echo "Priority: optional"
    echo "Maintainer: Jafar Al-Gharaibeh <to.jafar@gmail.com>"
    echo "Homepage: http://www.unicon.org"
    # the page runs the icode of the unicon that it was built with
    echo "Depends: unicon-translator (>= $version), unicon-translator (<< $version+)"
    echo "Installed-Size: $(du -sk "$work/root" | cut -f1)"
    echo "Description: $summary"
    echo "$description" | sed 's/^/ /'
  } > "$work/deb/DEBIAN/control"
  # xz: the tools of older distributions do not read zstd
  dpkg-deb -Zxz --root-owner-group --build "$work/deb" \
    "$out/unicon-web_${version}_all.deb"
  made=1
fi

if command -v rpmbuild >/dev/null; then
  cat > "$work/unicon-web.spec" <<SPEC
Name: unicon-web
Version: $version
Release: 1
Summary: $summary
License: LGPLv2+ and GPLv2+ and zlib and libpng-2.0 and FTL and IJG and BSD and MIT and OFL
URL: http://www.unicon.org
BuildArch: noarch
Requires: unicon-translator = $version

%description
$description

%install
mkdir -p %{buildroot}
cp -R $work/root/. %{buildroot}/

%files
%dir /usr/share/unicon
/usr/share/unicon/targets
/$doc
SPEC
  rpmbuild -bb --quiet --define "_topdir $work/rpm" "$work/unicon-web.spec"
  cp "$work"/rpm/RPMS/noarch/unicon-web-*.rpm "$out/"
  made=1
fi

if [ -z "$made" ]; then
  echo "neither dpkg-deb nor rpmbuild is installed" >&2
  exit 1
fi
ls -l "$out"
