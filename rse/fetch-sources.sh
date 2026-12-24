#!/bin/sh
# Download the two source archives of the package from GitHub into this
# directory and check them. Any machine with curl and sha256sum.
set -e
cd "$(dirname "$0")"
commit=$(sed -n 's/^%global sdl2_commit *//p' opentyrian2000.spec)
version=$(sed -n 's/^Version: *//p' opentyrian2000.spec)

get() { [ -f "$2" ] || curl -fL --retry 3 -o "$2" "$1"; }
get "https://github.com/kulichbulich/opentyrian-sgi/archive/$version/opentyrian-sgi-$version.tar.gz" \
	"opentyrian-sgi-$version.tar.gz"
get "https://github.com/kulichbulich/sdl2-irix/archive/$commit/sdl2-irix-$commit.tar.gz" \
	"sdl2-irix-$commit.tar.gz"
sha256sum -c sources.sha256
