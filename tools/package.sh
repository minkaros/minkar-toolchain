#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# Copyright (c) 2026 The Minkar contributors
# Part of Minkar.
#
# A release's two archives (README.md):
#
#   package.sh VERSION TOOLCHAIN LLVM_HOST OUT
#
# TOOLCHAIN is the installed toolchain (Default.xctoolchain), LLVM_HOST the
# host build of LLVM (its llvm_host build tree), both built from this
# checkout; OUT the directory for the archives. Writes
#   minkar-toolchain-VERSION-x86_64-linux.tar.xz  the toolchain, and of
#       llvm_host what Minkar's Swift standard library is built against
#       (its cmake packages, headers, static libraries and tblgen), with
#       its paths written as @LLVM_HOST@ and @TOOLCHAIN_SRC@ for the
#       unpacking side to put back;
#   minkar-toolchain-VERSION-src.tar.xz  this checkout at HEAD (git archive);
# and SHA256SUMS. HEAD must be clean and tagged VERSION.
set -eu
[ $# -eq 4 ] || { echo "usage: package.sh VERSION TOOLCHAIN LLVM_HOST OUT" >&2; exit 2; }
ver=$1 tc=$2 host=$3 out=$4
top=$(cd "$(dirname "$0")/.." && pwd)
GIT="git -c safe.directory=* -C $top"
[ -z "$($GIT status --porcelain)" ] || { echo "package.sh: the checkout has changes" >&2; exit 1; }
[ "$($GIT describe --exact-match --tags HEAD 2>/dev/null)" = "$ver" ] ||
    { echo "package.sh: HEAD is not tagged $ver" >&2; exit 1; }
mkdir -p "$out"
out=$(cd "$out" && pwd)
name=minkar-toolchain-$ver
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# The toolchain, without what Minkar's own build installs into it after
# (plktool, codesign and the kernel's libkxld: Minkar's tools/, Developer/).
mkdir -p "$work/$name"
(cd "$(dirname "$tc")" && tar -cf - \
    --exclude=usr/bin/plktool --exclude=usr/bin/codesign \
    --exclude=usr/lib/libkxld.a "$(basename "$tc")") |
    tar -C "$work/$name" -xf -
[ "$(basename "$tc")" = Default.xctoolchain ] ||
    mv "$work/$name/$(basename "$tc")" "$work/$name/Default.xctoolchain"

# llvm_host's part, its absolute paths made placeholders.
mkdir -p "$work/$name/llvm_host"
(cd "$host" && tar -cf - lib/cmake include lib/*.a bin/*tblgen* \
    tools/clang/include tools/lld/include) | tar -C "$work/$name/llvm_host" -xf -
find "$work/$name/llvm_host/lib/cmake" -name '*.cmake' -exec \
    sed -i -e "s#$(cd "$host" && pwd)#@LLVM_HOST@#g" -e "s#$top#@TOOLCHAIN_SRC@#g" {} +
if grep -rq "$top\|$(cd "$host" && pwd)" "$work/$name/llvm_host/lib/cmake"; then
	echo "package.sh: a build path is left in llvm_host's cmake files" >&2
	exit 1
fi

cp "$top/tools/MANIFEST" "$work/$name/MANIFEST"
printf 'version %s\ncommit %s\n' "$ver" "$($GIT rev-parse HEAD)" > "$work/$name/BUILDINFO"

# Deterministic archives: sorted, no owners, the commit's date.
when=$($GIT log -1 --format=%cI)
(cd "$work" && tar --sort=name --owner=0 --group=0 --numeric-owner \
    --mtime="$when" -cf - "$name") | xz -T0 -9 > "$out/$name-x86_64-linux.tar.xz"
$GIT archive --format=tar --prefix="$name-src/" HEAD | xz -T0 -9 > "$out/$name-src.tar.xz"
(cd "$out" && sha256sum "$name-x86_64-linux.tar.xz" "$name-src.tar.xz" > SHA256SUMS && cat SHA256SUMS)
