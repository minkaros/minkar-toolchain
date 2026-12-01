/*
 * SPDX-License-Identifier: BSD-2-Clause
 * Copyright (c) 2026 The Minkar contributors
 * Part of Minkar.
 *
 * The few pieces of the kernel that generated code needs, for a test that
 * runs on the host. The messages are xnu's own IORPC.h.
 */
#ifndef KERNEL_H
#define KERNEL_H
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>

typedef int kern_return_t;
typedef int IOReturn;
#define XNU_PLATFORM_DriverKit 1
#define DRIVERKIT_PRIVATE 1
#include IORPC_H

#define __unused __attribute__((unused))
#define APPLE_KEXT_OVERRIDE override
enum { kIOReturnSuccess, kIOReturnBadArgument = 1, kIOReturnIPCError, kIOReturnOverrun,
    kIOReturnNoMemory, kIOReturnUnsupported };
inline void bzero_(void *p, size_t n) { memset(p, 0, n); }
#define bzero(p, n) bzero_((p), (n))
#define bcopy(s, d, n) memmove((d), (s), (n))
inline size_t strlcpy_(char *d, const char *s, size_t n)
{
	size_t l = strlen(s);
	if (n) { size_t c = l < n - 1 ? l : n - 1; memcpy(d, s, c); d[c] = 0; }
	return l;
}
#define strlcpy strlcpy_

class OSMetaClass;
class OSMetaClassBase
{
public:
	virtual ~OSMetaClassBase() {}
	virtual const OSMetaClass *getMetaClass() const = 0;
	virtual kern_return_t Dispatch(const IORPC) { return kIOReturnUnsupported; }
	kern_return_t Invoke(const IORPC rpc); // the test's
	const OSMetaClassBase *metaCast(const OSMetaClass *m) const;
};
class OSObject;
class OSMetaClass : public OSMetaClassBase
{
public:
	const char *name;
	const OSMetaClass *super;
	OSMetaClass(const char *n, const OSMetaClass *s) : name(n), super(s) {}
	const OSMetaClass *getMetaClass() const override { return this; }
};
inline const OSMetaClassBase *OSMetaClassBase::metaCast(const OSMetaClass *m) const
{
	for (const OSMetaClass *c = getMetaClass(); c; c = c->super) if (c == m) return this;
	return nullptr;
}
#define OSTypeID(t) (&t::gMetaClass)
#define OSMTypeID(t) (&t::gMetaClass)
#define OSDynamicCast(t, o) iig_cast<t>(o, &t::gMetaClass)
template <class T> T *iig_cast(OSObject *o, const OSMetaClass *m);

class OSObject : public OSMetaClassBase
{
public:
	static inline OSMetaClass gMetaClass{"OSObject", nullptr};
	mutable int refs = 1;
	const OSMetaClass *getMetaClass() const override { return &gMetaClass; }
	void retain() const { refs++; }
	void release() const { refs--; }
	static kern_return_t _Dispatch(OSObject *self, const IORPC rpc)
	{ return self->OSMetaClassBase::Dispatch(rpc); }
};
template <class T> T *iig_cast(OSObject *o, const OSMetaClass *m)
{ return o && o->metaCast(m) ? static_cast<T *>(o) : nullptr; }

class OSString : public OSObject
{
public:
	static inline OSMetaClass gMetaClass{"OSString", &OSObject::gMetaClass};
	std::string s;
	const OSMetaClass *getMetaClass() const override { return &gMetaClass; }
	static OSString *withCString(const char *c) { auto *o = new OSString; o->s = c; return o; }
};
class OSAction : public OSObject
{
public:
	static inline OSMetaClass gMetaClass{"OSAction", &OSObject::gMetaClass};
	OSObject *target = nullptr;
	uint64_t targetmsgid = 0, msgid = 0;
	const OSMetaClass *getMetaClass() const override { return &gMetaClass; }
	static kern_return_t CreateWithTypeName(OSObject *, uint64_t, uint64_t, size_t, OSString *, OSAction **);
};
#define OSDeclareDefaultStructors(c) public: \
	static inline OSMetaClass gMetaClass{#c, &OSAction::gMetaClass}; \
	const OSMetaClass *getMetaClass() const override { return &gMetaClass; }
#define OSDefineMetaClassAndStructors(c, s)
#endif
