/*
 * SPDX-License-Identifier: BSD-2-Clause
 * Copyright (c) 2026 The Minkar contributors
 * Part of Minkar.
 *
 * What the Solaris-born CTF code needs that Darwin's headers lack, written
 * for Minkar from what its users (libctf's ctf_impl.h, ctfconvert's
 * hash.c, dump.c, strtab.cpp and ctf_headers.h) leave undeclared.
 */

#ifndef	_DARWIN_SHIM_H
#define	_DARWIN_SHIM_H

/* Solaris's short names of the integer types. */
typedef unsigned char		uchar_t;
typedef unsigned short		ushort_t;
typedef unsigned int		uint_t;
typedef unsigned long		ulong_t;
typedef long long		longlong_t;
typedef unsigned long long	u_longlong_t;

/* x rounded up to a multiple of align, a power of two (Solaris's
 * <sys/sysmacros.h>; libctf's ctf_create.c). */
#ifndef P2ROUNDUP
#define	P2ROUNDUP(x, align)	(-(-(x) & -(align)))
#endif

#endif /* _DARWIN_SHIM_H */
