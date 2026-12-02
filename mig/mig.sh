#!/bin/bash
#
# SPDX-License-Identifier: BSD-2-Clause
# Copyright (c) 2026 The Minkar contributors
# Part of Minkar.
#
# mig [option ...] file ...: the Mach Interface Generator. Each file goes
# through the C preprocessor and what comes out to migcom, which writes the
# stubs (mig.1, migcom.1).
#
# Written for Minkar in a clean room, from mig.1, migcom.1, migcom's own
# option parser (mig.c), the way the trees' makefiles call it, and the
# commands the script it replaces ran, measured with a compiler and a
# migcom that only log their arguments and input.
#
# MIGCC, MIGCOM: the C compiler and the migcom to use, unless -cc or
# -migcom name others. By default they are this script's neighbors: cc in
# its directory, and a host_migcom there, or migcom in ../libexec.
# SDKROOT: the SDK, unless -isysroot names another.

here=$(cd "$(dirname "$0")" && pwd)

cc=${MIGCC:-}
migcom=${MIGCOM:-}
arch=x86_64
target=()
sysroot=${SDKROOT:-}	# may be the name of an SDK
cppflags=()
migflags=()

# takes_value OPTION: whether the next argument is the option's value.
takes_value() {
	case $1 in
	-i|-user|-server|-header|-sheader|-iheader|-dheader) ;;
	-maxonstack|-max_descrs|-max_reply_descrs) ;;
	-arch|-target|-isysroot|-cc|-cpp|-migcom) ;;
	*) return 1 ;;
	esac
}

while [ $# -gt 0 ]; do
	opt=$1
	value=
	case $opt in
	-*) shift ;;
	*) break ;;
	esac
	if takes_value "$opt"; then
		value=${1:-}
		[ $# -eq 0 ] || shift
	fi
	case $opt in
	-arch) arch=$value ;;
	-target) target=(-target "$value") ;;
	-isysroot)
		# Absolute, whatever the compiler's directory.
		dir=$(cd "$(dirname "$value")" 2> /dev/null && pwd) &&
		    value=${dir%/}/$(basename "$value")
		sysroot=$value ;;
	-cc) cc=$value ;;
	-migcom) migcom=$value ;;
	-cpp) ;;			# ignored (mig.1)
	# migcom's own options; anything else is the preprocessor's.
	-[bBkKlLnNqQrRsStTvVxX]|-novouchers|-split|-mach_msg2)
		migflags+=("$opt") ;;
	*)	if takes_value "$opt"; then
			migflags+=("$opt" "$value")
		else
			cppflags+=("$opt")
		fi ;;
	esac
done

sdk=()
[ -z "$sysroot" ] || sdk=(-isysroot "$sysroot")
[ -n "$cc" ] || cc=$here/cc
if [ -z "$migcom" ]; then
	migcom=$here/../libexec/migcom
	[ ! -x "$here/host_migcom" ] || migcom=$here/host_migcom
fi

tmp=
trap '[ -z "$tmp" ] || rm -rf "$tmp"' EXIT
trap 'exit 1' HUP INT TERM

while [ $# -gt 0 ]; do
	file=$1
	shift
	case $file in
	-*)	# Too late for an option: the files before it are done.
		if takes_value "$file" && [ $# -gt 0 ]; then
			file="$file $1"
			shift
		fi
		echo "warning: option \"$file\" after filename(s) ignored"
		continue ;;
	esac
	if [ ! -r "$file" ]; then
		echo "error: cannot read file $file"
		exit 1
	fi
	[ -n "$tmp" ] || tmp=$(mktemp -d "${TMPDIR:-/tmp}/mig.XXXXXX") || exit 1
	# The compiler takes a .defs for something to link: it gets a copy
	# with a C name, whose lines say where they are from.
	src=$tmp/$(basename "$file" .defs).$$.c
	{ echo "#line 1 \"$file\""; cat "$file"; } > "$src"
	"$cc" -E -arch "$arch" "${target[@]}" -D__MACH30__ "${cppflags[@]}" \
	    -I "$(dirname "$file")" "${sdk[@]}" "$src" |
	    "$migcom" "${migflags[@]}" || exit 1
	rm -f "$src"
done
exit 0
