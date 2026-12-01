/*
 * SPDX-License-Identifier: BSD-2-Clause
 * Copyright (c) 2026 The Minkar contributors
 * Part of Minkar.
 *
 * Sends Sample.iig's messages through the generated stubs, _Dispatch and
 * _Invoke, and bad messages straight to Dispatch.
 */
#include "kernel.h"
#include "Sample.h"

class Sample : public OSObject
{
public:
	struct Meta : OSMetaClass {
		Meta() : OSMetaClass("Sample", &OSObject::gMetaClass) {}
		kern_return_t Dispatch(const IORPC rpc) override;
	};
	typedef Meta MetaClass;
	static Meta gMetaClass;
	const OSMetaClass *getMetaClass() const override { return &gMetaClass; }
	Sample_Methods
	Sample_KernelMethods
	uint32_t sum = 0, later = 0, done = 0;
	OSAction *doneAction = nullptr;
};
Sample::Meta Sample::gMetaClass;

#include "Sample.iig.cpp"

static OSString *gText;
static std::string gName;
static bool gTooMany;

kern_return_t IMPL(Sample, Create) { gName = name; *result = new Sample; return kIOReturnSuccess; }
kern_return_t IMPL(Sample, Copy)
{
	sum = 0;
	for (uint32_t i = 0; i < valuesCount; i++) sum += values[i];
	*text = gText = OSString::withCString("out");
	return valuesCount == 3 ? kIOReturnSuccess : kIOReturnUnsupported;
}
kern_return_t IMPL(Sample, Take) { *length = text ? text->s.size() : 99; return kIOReturnSuccess; }
kern_return_t IMPL(Sample, Fill)
{
	for (uint32_t i = 0; i < *outCount; i++) out[i] = 10 + i;
	if (gTooMany) *outCount = 4;
	return kIOReturnSuccess;
}
bool IMPL(Sample, Ask) { return *question == 42; }
void IMPL(Sample, Done2) { done = status; doneAction = action; }
void IMPL(Sample, Later) { later = what; }
kern_return_t IMPL(Sample, Port) { return port == (mach_port_t) 0x1234 ? kIOReturnSuccess : kIOReturnBadArgument; }
kern_return_t Sample::Create(const SampleName name, Sample **result) { return Create_Call(name, result); }

kern_return_t
OSAction::CreateWithTypeName(OSObject *t, uint64_t targetmsgid, uint64_t msgid, size_t, OSString *name, OSAction **a)
{
	assert(name->s == "OSAction_Sample_Done2");
	*a = new OSAction_Sample_Done2;
	(*a)->target = t;
	(*a)->targetmsgid = targetmsgid;
	(*a)->msgid = msgid;
	return kIOReturnSuccess;
}

// As OSMetaClassBase::Invoke and IOUserServer::target do, without a server.
static uint64_t gFlags;
kern_return_t
OSMetaClassBase::Invoke(const IORPC rpc)
{
	IORPCMessage *m = rpc.kernelContent;
	OSMetaClassBase *object = this;
	gFlags = m->flags;
	m->flags |= kIORPCMessageKernel;
	if (metaCast(&OSAction::gMetaClass)) {
		OSAction *a = (OSAction *) this;
		if (m->msgid == a->msgid) {
			m->msgid = a->targetmsgid;
			m->objects[0] = (OSObjectRef) a->target;
			object = a->target;
		}
	}
	return object->Dispatch(rpc);
}

#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); fails++; } } while (0)

int
main()
{
	int fails = 0;
	Sample *s = nullptr;
	CHECK(Sample::Create("name", &s) == kIOReturnSuccess && s && gName == "name");
	CHECK(Sample::Create("a name that is longer than its array", &s) == kIOReturnOverrun);

	uint32_t v[4] = {1, 2, 3, 100};
	OSString *t = nullptr;
	CHECK(s->Copy(v, 3, &t) == kIOReturnSuccess && t == gText && s->sum == 6 && t->s == "out");
	CHECK(!(gFlags & (kIORPCMessageOneway | kIORPCMessageSimpleReply)));
	CHECK(s->Copy(v, 2, &t) == kIOReturnUnsupported);
	CHECK(s->Copy(v, 5, &t) == kIOReturnOverrun);

	uint64_t length = 0;
	CHECK(s->Take(OSString::withCString("four"), &length) == kIOReturnSuccess && length == 4);
	CHECK(gFlags & kIORPCMessageSimpleReply);
	CHECK(s->Take(NULL, &length) == kIOReturnSuccess && length == 99);

	unsigned out[4] = {0, 0, 0, 7};
	uint32_t n = 2;
	CHECK(s->Fill(out, &n) == kIOReturnSuccess && n == 2 && out[1] == 11 && out[3] == 7);
	gTooMany = true;
	CHECK(s->Fill(out, &n) == kIOReturnOverrun && out[3] == 7);

	uint64_t q = 42;
	CHECK(s->Ask(&q));
	q = 1;
	CHECK(!s->Ask(&q));

	s->Later(5);
	CHECK(s->later == 5 && (gFlags & kIORPCMessageOneway));
	CHECK(s->Port((mach_port_t) 0x1234) == kIOReturnSuccess);

	OSAction *a = nullptr;
	CHECK(s->CreateActionDone2(0, &a) == kIOReturnSuccess && a);
	s->Done(a, 9);
	CHECK(s->done == 9 && s->doneAction == a);
	// An action of another class does not reach a typed target.
	OSAction *plain = new OSAction;
	plain->target = s;
	plain->targetmsgid = Sample_Done2_ID;
	plain->msgid = Sample_Done_ID;
	s->Done(plain, 11);
	CHECK(s->done == 9);

	// Messages that user space could send.
	struct { uint32_t pad; Sample_Copy_Msg m; } b;
	char reply[512];
	auto send = [&](auto change) {
		memset(&b, 0, sizeof(b));
		b.m.mach.msgh_body.msgh_descriptor_count = 1;
		b.m.content.__hdr.msgid = Sample_Copy_ID;
		b.m.content.__hdr.objectRefs = 1;
		b.m.content.valuesCount = 3;
		IORPC r = {&b.m.mach, (IORPCMessageMach *) reply, sizeof(b.m), sizeof(reply), &b.m.content.__hdr};
		change(r);
		return s->Dispatch(r);
	};
	CHECK(send([](IORPC &) {}) == kIOReturnSuccess);
	CHECK(send([&](IORPC &) { b.m.content.valuesCount = 5; }) == kIOReturnBadArgument);
	CHECK(send([&](IORPC &) { b.m.content.__hdr.objectRefs = 2; }) == kIOReturnIPCError);
	CHECK(send([&](IORPC &) { b.m.mach.msgh_body.msgh_descriptor_count = 0; }) == kIOReturnIPCError);
	CHECK(send([&](IORPC &r) { r.sendSize -= 8; }) == kIOReturnIPCError);
	CHECK(send([&](IORPC &r) { r.replySize = 16; }) == kIOReturnIPCError);
	CHECK(send([&](IORPC &r) { r.reply = NULL; }) == kIOReturnIPCError);
	CHECK(send([&](IORPC &) { b.m.content.__hdr.msgid = 1; }) == kIOReturnUnsupported);

	struct { uint32_t pad; Sample_Take_Msg m; } k;
	auto take = [&](OSObject *o) {
		memset(&k, 0, sizeof(k));
		k.m.mach.msgh_body.msgh_descriptor_count = 2;
		k.m.content.__hdr.msgid = Sample_Take_ID;
		k.m.content.__hdr.objectRefs = 2;
		k.m.content.text = (OSObjectRef) o;
		IORPC r = {&k.m.mach, (IORPCMessageMach *) reply, sizeof(k.m), sizeof(reply), &k.m.content.__hdr};
		return s->Dispatch(r);
	};
	CHECK(take(new OSAction) == kIOReturnBadArgument);
	CHECK(take(OSString::withCString("x")) == kIOReturnSuccess);
	printf("runtime: %d failures\n", fails);
	return fails != 0;
}
