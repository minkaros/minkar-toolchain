#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# Copyright (c) 2026 The Minkar contributors
# Part of Minkar.
#
# check.sh: iig's tests. IIG is the binary to test. With XNU set to an xnu
# source tree, every .iig of its DriverKit and of TestServices is translated
# too. Whether the results compile in the kernel is the kernel build's test.

IIG=${IIG:?the iig to test}
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d) || exit 2
trap 'rm -rf "$tmp"' EXIT
fails=0

ok() { # name, condition's exit status
	if [ "$2" -eq 0 ]; then
		echo "ok   $1"
	else
		echo "FAIL $1"
		fails=$((fails + 1))
	fi
}
has() { # file, fixed string
	grep -qF -- "$2" "$tmp/$1"
	ok "$1: $2" $?
}
hasnot() {
	! grep -qF -- "$2" "$tmp/$1"
	ok "$1: no $2" $?
}
refuse() { # name, class body
	{
		echo '#include "Base.iig"'
		echo "class KERNEL Bad : public OSObject { $2 };"
	} > "$tmp/Bad.iig"
	cp "$here/Base.iig" "$tmp/"
	! "$IIG" --def "$tmp/Bad.iig" --header "$tmp/Bad.h" --impl "$tmp/Bad.cpp" -- 2>"$tmp/bad.err"
	ok "refused: $1" $?
}

"$IIG" --def "$here/Sample.iig" --header "$tmp/Sample.h" --impl "$tmp/Sample.iig.cpp" \
    --framework-name Test -- -x c++ -D__IIG=1
ok "Sample.iig" $?

has Sample.h 'kern_return_t Copy(const uint32_t values[4], uint32_t valuesCount, OSString * * text, OSDispatchMethod supermethod = NULL);'
has Sample.h 'static kern_return_t Create_Call(const SampleName name, Sample * * result);'
has Sample.h 'kern_return_t CreateActionDone2(size_t referenceSize, OSAction ** action);'
has Sample.h '#define Sample_Copy_Args const uint32_t values[4], uint32_t valuesCount'
has Sample.h 'class OSAction_Sample_Done2 : public OSAction'
has Sample.h 'kern_return_t Port_Impl(mach_port_t port);'
has Sample.h '#include "Base.h"'
has Sample.h 'typedef char SampleName[32];'
hasnot Sample.h 'Absent'
hasnot Sample.h 'init'
hasnot Sample.h 'Done_Impl'
hasnot Sample.h '@iig'
hasnot Sample.h 'SAMPLE_IMPLEMENTATION'
has Sample.iig.cpp '#define SAMPLE_IMPLEMENTATION 1'
has Sample.iig.cpp '#include <Test/Sample.h>'
has Sample.iig.cpp '_msg->text__descriptor.type = MACH_MSG_OOL_DESCRIPTOR;'
has Sample.iig.cpp 'if (_msg->valuesCount > (4))'
has Sample.iig.cpp 'if (_msg->outCount > (4))'
has Sample.iig.cpp 'strnlen(_msg->name, sizeof(_msg->name))'
has Sample.iig.cpp 'MACH_MSG_TYPE_MAKE_SEND'
has Sample.iig.cpp 'uint8_t __result;'
has Sample.iig.cpp 'OSTypeID(OSAction_Sample_Done2)'
has Sample.iig.cpp '    return OSObject::_Dispatch(self, rpc);'
hasnot Sample.iig.cpp 'Absent'
ok "one way: Later" "$(sed -n '/^Sample::Later(/,/^}/p' "$tmp/Sample.iig.cpp" | grep -c 'kIORPCMessageOneway' | sed 's/1/0/;t;s/.*/1/')"

# The same input gives the same bytes.
cp "$tmp/Sample.h" "$tmp/first.h"
cp "$tmp/Sample.iig.cpp" "$tmp/first.cpp"
"$IIG" --def "$here/Sample.iig" --header "$tmp/Sample.h" --impl "$tmp/Sample.iig.cpp" \
    --framework-name Test -- -x c++ -D__IIG=1
cmp -s "$tmp/Sample.h" "$tmp/first.h" && cmp -s "$tmp/Sample.iig.cpp" "$tmp/first.cpp"
ok "deterministic" $?

refuse "a pointer of unknown size" 'virtual kern_return_t F(void * p);'
refuse "an output of a one-way method" 'virtual void F(uint32_t * p);'
refuse "an overloaded remote method" 'virtual kern_return_t F(int a); virtual kern_return_t F(long b);'
refuse "a port without a disposition" 'virtual kern_return_t F(mach_port_t p);'
refuse "an override of nothing" 'virtual kern_return_t F() override;'
refuse "an unknown TYPE" 'virtual kern_return_t F(OSAction * a TYPE(Nothing));'
refuse "an unterminated class" 'virtual kern_return_t F('

if [ -n "$XNU" ]; then
	n=0
	mkdir "$tmp/xnu"
	for def in "$XNU"/iokit/DriverKit/*.iig "$XNU"/iokit/Tests/TestServices/*.iig; do
		base=$(basename "$def" .iig)
		"$IIG" --def "$def" --header "$tmp/xnu/$base.h" --impl "$tmp/xnu/$base.iig.cpp" \
		    --framework-name DriverKit -- -I"$XNU/iokit" -x c++ -D__IIG=1 \
		    -DDRIVERKIT_PRIVATE=1 -DPRIVATE_WIFI_ONLY=1
		ok "$base.iig" $?
		n=$((n + 1))
	done
	[ "$n" -eq 19 ]
	ok "19 interfaces" $?
	ids=$(cat "$tmp"/xnu/*.h | grep -E '^#define [A-Za-z0-9_]+_ID +0x' | awk '{print $3}')
	[ "$(echo "$ids" | sort | uniq -d | wc -l)" -eq 0 ]
	ok "no repeated message id ($(echo "$ids" | wc -l) ids)" $?
fi

# The generated code run on the host, with xnu's IORPC.h.
if [ -n "$XNU" ]; then
	r=$tmp/run
	mkdir -p "$r/libkern/c++" "$r/IOKit" "$r/Test"
	for h in libkern/c++/OSArray libkern/c++/OSBoolean libkern/c++/OSData \
	    libkern/c++/OSDictionary libkern/c++/OSNumber libkern/c++/OSOrderedSet \
	    libkern/c++/OSSet libkern/c++/OSString IOKit/IORPC IOKit/IOReturn IOKit/IOLib Test/Sample; do
		: > "$r/$h.h"
	done
	cp "$tmp/Sample.h" "$tmp/Sample.iig.cpp" "$r"
	: > "$r/Base.h"
	${CXX:-clang++} -std=gnu++2b -DKERNEL=1 -fsanitize=address,undefined \
	    -fno-sanitize=alignment -w "-DIORPC_H=\"$XNU/iokit/DriverKit/IORPC.h\"" \
	    '-DIMPL(c,m)=c::m##_Impl(c##_##m##_Args)' \
	    -I"$r" -I"$here/runtime" "$here/runtime/test.cpp" -o "$r/test" &&
	    ASAN_OPTIONS=detect_leaks=0 "$r/test"
	ok "runtime" $?
fi

echo "$fails failures"
[ "$fails" -eq 0 ]
