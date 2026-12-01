/*
 * SPDX-License-Identifier: BSD-2-Clause
 * Copyright (c) 2026 The Minkar contributors
 * Part of Minkar.
 *
 * Writes the header and the implementation. See DESIGN.md for what each
 * part of the output is and where in xnu it comes from.
 */

#include "iig.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

namespace iig {
namespace {

std::string
f(const char *format, ...)
{
	char buffer[4096];
	va_list ap;
	va_start(ap, format);
	vsnprintf(buffer, sizeof(buffer), format, ap);
	va_end(ap);
	return buffer;
}

// The lines of a macro.
std::string
macro(const std::string &name, const std::vector<std::string> &lines)
{
	std::string s = "#define " + name;
	for (const std::string &l : lines) {
		s += " \\\n" + l;
	}
	return s + "\n";
}

std::string
baseName(const std::string &path)
{
	size_t slash = path.rfind('/');
	return slash == std::string::npos ? path : path.substr(slash + 1);
}

// What a class emits of a method.
bool
remote(const Method &m)
{
	return !m.localOnly();
}

bool
introduces(const Method &m) // the stub and the _Invoke are this class's
{
	return remote(m) && !m.base && m.typeAnnotation.empty();
}

bool
implements(const Method &m) // an _Impl exists for the kernel to call
{
	return remote(m) && !m.isPure;
}

bool
invokeReply(const Method &m)
{
	return m.root()->has("INVOKEREPLY");
}

std::string
arguments(const Method &m)
{
	std::string s;
	for (const Param &p : m.params) {
		s += (s.empty() ? "" : ", ") + p.declaration();
	}
	return s;
}

std::string
names(const Method &m)
{
	std::string s;
	for (const Param &p : m.params) {
		s += (s.empty() ? "" : ", ") + p.name;
	}
	return s;
}

std::string
implArguments(const Method &m)
{
	std::string a = arguments(m);
	return invokeReply(m) ? "const IORPC rpc" + std::string(a.empty() ? "" : ", ") + a : a;
}

std::string
handlerArguments(const Method &m)
{
	std::string s = m.isStatic ? "" : "OSMetaClassBase * _target";
	std::string a = implArguments(m);
	return s + (s.empty() || a.empty() ? "" : ", ") + a;
}

std::string
stubArguments(const Method &m, bool defaults)
{
	std::string a = arguments(m);
	std::string comma = a.empty() ? "" : ", ";
	if (m.isStatic) {
		return a;
	}
	if (m.has("REPLY")) {
		return "IORPC rpc" + comma + a;
	}
	return a + comma + "OSDispatchMethod supermethod" + (defaults ? " = NULL" : "");
}

std::string
orVoid(const std::string &s)
{
	return s.empty() ? "void" : s;
}

// The method whose message and _Invoke a method uses: its own, the one it
// overrides or, with TYPE on the method, the one it implements.
struct Reference { const Class *c; const Method *m; };

Reference
typeOf(const Model &model, const Class &c, const std::string &type)
{
	const Class *owner = &c;
	std::string name = type;
	size_t colon = type.find("::");
	if (colon != std::string::npos) {
		auto it = model.classes.find(type.substr(0, colon));
		owner = it == model.classes.end() ? nullptr : it->second.get();
		name = type.substr(colon + 2);
	}
	if (owner) {
		for (auto &m : owner->methods) {
			if (remote(*m) && m->name == name) {
				return {owner, m->root()};
			}
		}
	}
	fprintf(stderr, "iig: TYPE(%s) in class %s: no such method\n", type.c_str(), c.name.c_str());
	exit(1);
}

std::string
actionClass(const Class &c, const Method &m)
{
	return "OSAction_" + c.name + "_" + m.name;
}

// ---------------------------------------------------------------- header

std::vector<std::string>
methodDeclarations(const Class &c)
{
	std::vector<std::string> v = {
		"public:",
		"    virtual kern_return_t Dispatch(const IORPC rpc) APPLE_KEXT_OVERRIDE;",
		"    static kern_return_t _Dispatch(" + c.name + " * self, const IORPC rpc);",
	};
	for (auto &p : c.methods) {
		const Method &m = *p;
		if (!remote(m)) {
			// A class written by hand in the kernel declares its own
			// virtual methods; only a NATIVE one gets them from here.
			if (m.isVirtual && !c.native) {
				continue;
			}
			v.push_back(std::string("    ") + (m.isStatic ? "static " : "") +
			    (m.isVirtual ? "virtual " : "") + m.result + " " + m.name + "(" +
			    orVoid(arguments(m)) + ")" + (m.isConst ? " const" : "") +
			    (m.base ? " APPLE_KEXT_OVERRIDE" : "") + ";");
			continue;
		}
		if (!m.typeAnnotation.empty()) {
			v.push_back("    kern_return_t CreateAction" + m.name +
			    "(size_t referenceSize, OSAction ** action);");
			continue;
		}
		if (!introduces(m)) {
			continue;
		}
		std::string result = m.has("REPLY") ? "kern_return_t" : m.result;
		v.push_back(std::string("    ") + (m.isStatic ? "static " : "") + result + " " +
		    m.name + "(" + orVoid(stubArguments(m, true)) + ");");
		if (m.isStatic && m.has("LOCAL")) {
			v.push_back("    static " + result + " " + m.name + "_Call(" +
			    orVoid(arguments(m)) + ");");
		}
		v.push_back("    typedef " + m.result + " (*" + m.name + "_Handler)(" +
		    orVoid(handlerArguments(m)) + ");");
		std::string invoke = "    static kern_return_t " + m.name + "_Invoke(const IORPC rpc, " +
		    (m.isStatic ? "" : "OSMetaClassBase * target, ") + m.name + "_Handler handler";
		v.push_back(invoke + ");");
		if (m.targetParam() >= 0) {
			v.push_back(invoke + ", const OSMetaClass * targetActionClass);");
		}
	}
	return v;
}

std::vector<std::string>
kernelDeclarations(const Class &c)
{
	std::vector<std::string> v = { "public:" };
	for (auto &p : c.methods) {
		const Method &m = *p;
		if (implements(m)) {
			v.push_back(std::string("    ") + (m.isStatic ? "static " : "") + m.result + " " +
			    m.name + "_Impl(" + orVoid(implArguments(m)) + ");");
		}
	}
	return v;
}

std::string
classHeader(const Class &c)
{
	std::string s = "class " + c.name + ";\n\n";

	for (auto &m : c.methods) {
		if (remote(*m) && !m->base) {
			s += f("#define %-40s 0x%016llxULL\n", m->idName().c_str(),
			    (unsigned long long)m->id());
		}
	}
	s += "\n";
	for (auto &m : c.methods) {
		if (remote(*m)) {
			s += "#define " + c.name + "_" + m->name + "_Args " + implArguments(*m) + "\n";
		}
	}
	s += "\n" + macro(c.name + "_Methods", methodDeclarations(c));
	s += "\n" + macro(c.name + "_KernelMethods", kernelDeclarations(c));
	if (c.native) {
		s += "\n#if KERNEL\n"
		    "struct " + c.name + "_IVars;\n\n"
		    "class " + c.name + " : public " + c.superName + "\n{\n"
		    "    OSDeclareDefaultStructorsWithDispatch(" + c.name + ");\n"
		    "public:\n"
		    "    typedef " + c.superName + " super;\n"
		    "    " + c.name + "_IVars * ivars;\n"
		    "};\n"
		    "#endif /* KERNEL */\n";
	}
	for (auto &m : c.methods) {
		if (remote(*m) && !m->typeAnnotation.empty()) {
			std::string a = actionClass(c, *m);
			s += "\n#if KERNEL\n"
			    "class " + a + " : public OSAction\n{\n"
			    "    OSDeclareDefaultStructors(" + a + ");\n"
			    "};\n"
			    "#endif /* KERNEL */\n";
		}
	}
	return s;
}

// -------------------------------------------------------- implementation

// One slot of a message's descriptors and objects.
struct Slot { std::string name, count; bool ool; };

struct Layout {
	std::vector<Slot> in, out;   // objects; in[0] is __object
	std::vector<const Param *> ports;
	std::vector<const Param *> inFields, outFields;
	bool result = false;         // the result travels in the reply
	bool oneway = false;
	std::string prefix;
};

Layout
layout(const Class &c, const Method &m)
{
	Layout l;
	l.prefix = c.name + "_" + m.name;
	l.oneway = m.isVoid();
	l.result = !m.isVoid() && !m.returnsStatus();
	l.in.push_back({"__object", "", false});
	for (const Param &p : m.params) {
		switch (p.kind) {
		case Kind::ObjectIn:
			l.in.push_back({p.name, "", p.serializable});
			break;
		case Kind::ObjectArray:
			l.in.push_back({p.name, p.extent, false});
			break;
		case Kind::ObjectOut:
			l.out.push_back({p.name, "", p.serializable});
			break;
		case Kind::Port:
			l.ports.push_back(&p);
			break;
		case Kind::Scalar:
		case Kind::ScalarIn:
		case Kind::String:
		case Kind::ArrayIn:
		case Kind::Block:
			l.inFields.push_back(&p);
			break;
		case Kind::ScalarOut:
		case Kind::ArrayOut:
			l.outFields.push_back(&p);
			break;
		case Kind::ScalarInOut:
			l.inFields.push_back(&p);
			l.outFields.push_back(&p);
			break;
		case Kind::Other:
			break;
		}
	}
	return l;
}

std::string
total(const std::vector<Slot> &slots, size_t extra = 0)
{
	size_t n = extra;
	std::string s;
	for (const Slot &x : slots) {
		if (x.count.empty()) {
			n++;
		} else {
			s += " + (" + x.count + ")";
		}
	}
	return f("%zu", n) + s;
}

std::string
field(const Param &p)
{
	std::string type = p.element;
	if (type == "bool") {
		type = "uint8_t"; // a byte from the other side need not be 0 or 1
	}
	if (p.kind == Kind::Block) {
		return "uint64_t " + p.name;
	}
	bool array = p.kind == Kind::String || p.kind == Kind::ArrayIn || p.kind == Kind::ArrayOut;
	return type + " " + p.name + (array ? "[" + p.extent + "]" : "");
}

std::string
content(const std::string &name, const std::vector<Slot> &slots,
    const std::vector<const Param *> &fields, const std::string &result)
{
	std::string s = "struct " + name + "_Content\n{\n    IORPCMessage __hdr;\n";
	for (const Slot &x : slots) {
		s += "    OSObjectRef  " + x.name + (x.count.empty() ? "" : "[" + x.count + "]") + ";\n";
	}
	if (!result.empty()) {
		s += "    " + std::string(result == "bool" ? "uint8_t" : result) + " __result;\n";
	}
	for (const Param *p : fields) {
		s += "    " + field(*p) + ";\n";
	}
	return s + "};\n";
}

std::string
message(const std::string &name, const std::vector<Slot> &slots,
    const std::vector<const Param *> &ports)
{
	std::string s = "struct " + name + "\n{\n    IORPCMessageMach mach;\n";
	for (const Slot &x : slots) {
		s += "    " + std::string(x.ool ? "mach_msg_ool_descriptor_t " : "mach_msg_port_descriptor_t ") +
		    x.name + "__descriptor" + (x.count.empty() ? "" : "[" + x.count + "]") + ";\n";
	}
	for (const Param *p : ports) {
		s += "    mach_msg_port_descriptor_t " + p->name + "__descriptor;\n";
	}
	return s + "    " + name + "_Content content;\n};\n";
}

std::string
structures(const Layout &l, const Method &m)
{
	std::string s = content(l.prefix + "_Msg", l.in, l.inFields, "");
	s += content(l.prefix + "_Rpl", l.out, l.outFields, l.result ? m.result : "");
	s += "#pragma pack(push, 4)\n";
	s += message(l.prefix + "_Msg", l.in, l.ports);
	s += message(l.prefix + "_Rpl", l.out, {});
	s += "#pragma pack(pop)\n\n";
	return s;
}

void
descriptorTypes(std::string &s, const std::vector<Slot> &slots, const std::string &at)
{
	for (const Slot &x : slots) {
		std::string type = x.ool ? "MACH_MSG_OOL_DESCRIPTOR" : "MACH_MSG_PORT_DESCRIPTOR";
		if (x.count.empty()) {
			s += "    " + at + x.name + "__descriptor.type = " + type + ";\n";
		} else {
			s += "    for (unsigned _i = 0; _i < (" + x.count + "); _i++) {\n"
			    "        " + at + x.name + "__descriptor[_i].type = " + type + ";\n    }\n";
		}
	}
}

std::string
failure(const Method &m, const std::string &code)
{
	if (m.has("REPLY")) {
		return "return " + code + ";";
	}
	return m.isVoid() ? "return;" : m.returnsStatus() ? "return " + code + ";"
	    : "return (" + m.result + ") 0;";
}

// Fills the content of the message from the arguments.
std::string
marshalIn(const Method &m, const std::string &at)
{
	std::string s;
	for (const Param &p : m.params) {
		const std::string &n = p.name;
		switch (p.kind) {
		case Kind::Scalar:
			s += "    " + at + "content." + n + " = " + n + ";\n";
			break;
		case Kind::ScalarIn:
			s += "    if (" + n + ") {\n        bcopy(" + n + ", &" + at + "content." + n +
			    ", sizeof(" + at + "content." + n + "));\n    }\n";
			break;
		case Kind::ScalarInOut:
			s += "    " + at + "content." + n + " = " + n + " ? *" + n + " : 0;\n";
			s += "    if (" + at + "content." + n + " > (" + m.params[p.countOf].extent + ")) {\n"
			    "        " + at + "content." + n + " = (" + m.params[p.countOf].extent + ");\n    }\n";
			break;
		case Kind::String:
			s += "    if (" + n + " && strlcpy(" + at + "content." + n + ", " + n + ", sizeof(" + at +
			    "content." + n + ")) >= sizeof(" + at + "content." + n + ")) {\n        " +
			    failure(m, "kIOReturnOverrun") + "\n    }\n";
			break;
		case Kind::ArrayIn:
		case Kind::ObjectArray: {
			std::string count = "(" + p.extent + ")";
			if (p.count >= 0) {
				count = m.params[p.count].name;
				s += "    if (" + count + " > (" + p.extent + ")) {\n        " +
				    failure(m, "kIOReturnOverrun") + "\n    }\n";
			}
			s += "    for (unsigned _i = 0; " + n + " && _i < " + count + "; _i++) {\n"
			    "        " + at + "content." + n + "[_i] = " +
			    (p.kind == Kind::ObjectArray ? "(OSObjectRef) " : "") + n + "[_i];\n    }\n";
			break;
		}
		case Kind::ObjectIn:
			s += "    " + at + "content." + n + " = (OSObjectRef) " + n + ";\n";
			break;
		case Kind::Port: {
			bool make = std::count(p.annotations.begin(), p.annotations.end(), "PORTMAKESEND");
			std::string d = "    " + at + n + "__descriptor.";
			s += d + "type = MACH_MSG_PORT_DESCRIPTOR;\n" + d + "disposition = " +
			    (make ? "MACH_MSG_TYPE_MAKE_SEND" : "MACH_MSG_TYPE_COPY_SEND") + ";\n" +
			    d + "name = " + n + ";\n";
			break;
		}
		default: // a block stays 0: see DESIGN.md
			break;
		}
	}
	return s;
}

std::string
fillHeader(const Layout &l, const Method &m)
{
	std::string flags;
	if (l.oneway) {
		flags += " | kIORPCMessageOneway";
	}
	if (m.has("LOCALHOST")) {
		flags += " | kIORPCMessageLocalHost";
	}
	if (!l.oneway && l.out.empty() && !invokeReply(m)) {
		flags += " | kIORPCMessageSimpleReply";
	}
	std::string s =
	    "    _msg->mach.msgh.msgh_id = kIORPCVersionCurrent;\n"
	    "    _msg->mach.msgh.msgh_size = sizeof(*_msg);\n"
	    "    _msg->mach.msgh_body.msgh_descriptor_count = " + total(l.in, l.ports.size()) + ";\n"
	    "    _msg->content.__hdr.msgid = " + m.idName() + ";\n"
	    "    _msg->content.__hdr.flags = 0" + flags + ";\n"
	    "    _msg->content.__hdr.objectRefs = " + total(l.in) + ";\n";
	descriptorTypes(s, l.in, "_msg->");
	return s;
}

// The stub: sends the message, returns what the reply carries.
std::string
stub(const Layout &l, const Class &c, const Method &m)
{
	int target = m.targetParam();
	bool call = m.isStatic && m.has("LOCAL");
	std::string object = m.isStatic ? "OSMTypeID(" + c.name + ")"
	    : target >= 0 ? m.params[target].name : "this";
	std::string s = m.result + "\n" + c.name + "::" + m.name + (call ? "_Call" : "") + "(" +
	    orVoid(stubArguments(m, false)) + ")\n{\n";

	if (target >= 0) {
		s += "    if (!" + object + ") {\n        " + failure(m, "kIOReturnBadArgument") + "\n    }\n";
	}
	// The word before the message leaves its content 8-byte aligned.
	s += "    struct {\n"
	    "        uint32_t __pad;\n"
	    "#pragma pack(push, 4)\n"
	    "        union {\n"
	    "            " + l.prefix + "_Msg msg;\n" +
	    (l.oneway ? "" : "            " + l.prefix + "_Rpl rpl;\n"
	        "            IORPCMessageErrorReturn error;\n") +
	    "        } u;\n"
	    "#pragma pack(pop)\n"
	    "    } _buffer __attribute__((aligned(8)));\n"
	    "    " + l.prefix + "_Msg * const _msg = &_buffer.u.msg;\n"
	    "    kern_return_t _ret;\n\n"
	    "    bzero(&_buffer, sizeof(_buffer));\n";
	s += fillHeader(l, m);
	s += "    _msg->content.__object = (OSObjectRef) " + object + ";\n";
	s += marshalIn(m, "_msg->");
	s += "\n    IORPC _rpc = {\n"
	    "        .message = &_msg->mach,\n" +
	    std::string(l.oneway ? "        .reply = NULL,\n" : "        .reply = &_buffer.u.rpl.mach,\n") +
	    "        .sendSize = sizeof(*_msg),\n" +
	    (l.oneway ? "        .replySize = 0,\n" : "        .replySize = sizeof(_buffer.u),\n") +
	    "        .kernelContent = &_msg->content.__hdr,\n"
	    "    };\n";
	if (m.isStatic) {
		s += "    _ret = " + object + "->Invoke(_rpc);\n";
	} else {
		s += "    if (supermethod) {\n"
		    "        _ret = supermethod(this, _rpc);\n"
		    "    } else {\n"
		    "        _ret = " + object + "->Invoke(_rpc);\n"
		    "    }\n";
	}
	if (l.oneway) {
		return s + "    (void) _ret;\n}\n\n";
	}
	if (invokeReply(m)) {
		// The reply is a message for the user side; nothing here reads it.
		return s + "    return _ret;\n}\n\n";
	}

	std::string failed = m.returnsStatus() ? "return _ret;" : "return (" + m.result + ") 0;";
	s += "    if (kIOReturnSuccess != _ret) {\n        " + failed + "\n    }\n"
	    "    if (!iig_reply_check(&_buffer.u.rpl.mach, " + m.idName() + ", sizeof(_buffer.u.rpl), " +
	    total(l.out) + ")) {\n        " + failure(m, "kIOReturnIPCError") + "\n    }\n";

	std::string release;
	for (const Slot &x : l.out) {
		release += "        iig_release(_rpl->content." + x.name + ");\n";
	}
	bool used = !l.out.empty() || !l.outFields.empty() || l.result;
	if (used) {
		s += "    const " + l.prefix + "_Rpl * const _rpl = &_buffer.u.rpl;\n";
	}
	for (const Param &p : m.params) {
		if (p.kind != Kind::ObjectOut) {
			continue;
		}
		s += "    " + p.element + " * _" + p.name + " = OSDynamicCast(" + p.element +
		    ", (OSObject *) _rpl->content." + p.name + ");\n"
		    "    if (!_" + p.name + " && _rpl->content." + p.name + ") {\n" + release +
		    "        " + failure(m, "kIOReturnBadArgument") + "\n    }\n";
	}
	for (const Param &p : m.params) {
		if (p.kind == Kind::ScalarInOut) {
			// Never more than the caller has room for, whoever answers.
			const std::string &x = m.params[p.countOf].extent;
			s += "    if (_rpl->content." + p.name + " > (" + x + ") || (" + p.name +
			    " && _rpl->content." + p.name + " > *" + p.name + ")) {\n" + release +
			    "        " + failure(m, "kIOReturnOverrun") + "\n    }\n";
		}
	}
	for (const Param &p : m.params) {
		const std::string &n = p.name;
		if (p.kind == Kind::ObjectOut) {
			s += "    if (" + n + ") {\n        *" + n + " = _" + n + ";\n    } else {\n"
			    "        iig_release(_rpl->content." + n + ");\n    }\n";
		} else if (p.kind == Kind::ScalarOut || p.kind == Kind::ScalarInOut) {
			s += "    if (" + n + ") {\n        *" + n + " = _rpl->content." + n + ";\n    }\n";
		} else if (p.kind == Kind::ArrayOut) {
			std::string count = p.count >= 0 ? "_rpl->content." + m.params[p.count].name
			    : "(" + p.extent + ")";
			std::string guard = n;
			if (p.count >= 0 && m.params[p.count].kind == Kind::ScalarInOut) {
				guard += " && " + m.params[p.count].name;
			} else if (p.count >= 0) {
				count = "(" + p.extent + ") && _i < " + m.params[p.count].name;
			}
			s += "    for (unsigned _i = 0; " + guard + " && _i < " + count + "; _i++) {\n"
			    "        " + n + "[_i] = _rpl->content." + n + "[_i];\n    }\n";
		}
	}
	if (l.result) {
		s += "    return _rpl->content.__result" + std::string(m.result == "bool" ? " != 0" : "") + ";\n";
	} else {
		s += "    return _ret;\n";
	}
	return s + "}\n\n";
}

// A REPLY method writes its message as the answer to an INVOKEREPLY one.
std::string
replyStub(const Layout &l, const Class &c, const Method &m)
{
	int target = m.targetParam();
	std::string object = target >= 0 ? m.params[target].name : "this";
	std::string s = "kern_return_t\n" + c.name + "::" + m.name + "(" + stubArguments(m, false) + ")\n{\n"
	    "    " + l.prefix + "_Msg * const _msg = (" + l.prefix + "_Msg *) rpc.reply;\n\n"
	    "    if (!" + object + ") {\n        return kIOReturnBadArgument;\n    }\n"
	    "    if (!_msg || rpc.replySize < sizeof(*_msg)) {\n        return kIOReturnIPCError;\n    }\n";
	if (!l.ports.empty()) {
		fprintf(stderr, "iig: %s::%s: a REPLY cannot carry ports\n", c.name.c_str(), m.name.c_str());
		exit(1);
	}
	s += "    bzero(_msg, sizeof(*_msg));\n" + fillHeader(l, m);
	// IORPCMessageFromMachReply() refuses any other id in an answer.
	s += "    _msg->mach.msgh.msgh_id = kIORPCVersionCurrentReply;\n"
	    "    _msg->content.__object = (OSObjectRef) " + object + ";\n" + marshalIn(m, "_msg->") +
	    "    // IOUserServer::copyOutObjects() releases what an answer carries.\n"
	    "    " + object + "->retain();\n";
	for (const Param &p : m.params) {
		if (p.kind == Kind::ObjectIn) {
			s += "    if (" + p.name + ") {\n        " + p.name + "->retain();\n    }\n";
		} else if (p.kind == Kind::ObjectArray) {
			fprintf(stderr, "iig: %s::%s: a REPLY cannot carry an object array\n",
			    c.name.c_str(), m.name.c_str());
			exit(1);
		}
	}
	return s + "    return kIOReturnSuccess;\n}\n\n";
}

std::string
invoke(const Layout &l, const Class &c, const Method &m, bool typed)
{
	bool reply = !l.oneway && !invokeReply(m);
	std::string s = "kern_return_t\n" + c.name + "::" + m.name + "_Invoke(const IORPC rpc, " +
	    (m.isStatic ? "" : "OSMetaClassBase * target, ") + m.name + "_Handler handler" +
	    (typed ? ", const OSMetaClass * targetActionClass" : "") + ")\n{\n";

	if (m.targetParam() >= 0 && !typed) {
		return s + "    return " + m.name + "_Invoke(rpc, target, handler, NULL);\n}\n\n";
	}
	s += "    const " + l.prefix + "_Msg_Content * const _msg = (const " + l.prefix +
	    "_Msg_Content *) rpc.kernelContent;\n"
	    "    kern_return_t _ret = iig_message_check(rpc, sizeof(" + l.prefix + "_Msg), " +
	    total(l.in, l.ports.size()) + ", " + total(l.in) + ");\n"
	    "    if (kIOReturnSuccess != _ret) {\n        return _ret;\n    }\n";
	if (reply) {
		s += "    if (!rpc.reply || rpc.replySize < sizeof(" + l.prefix + "_Rpl)) {\n"
		    "        return kIOReturnIPCError;\n    }\n";
	}
	if (!l.ports.empty()) {
		s += "    const " + l.prefix + "_Msg * const _mach = (const " + l.prefix + "_Msg *) rpc.message;\n";
	}

	std::string call;
	auto pass = [&](const std::string &x) { call += (call.empty() ? "" : ", ") + x; };
	if (!m.isStatic) {
		pass("target");
	}
	if (invokeReply(m)) {
		pass("rpc");
	}
	for (const Param &p : m.params) {
		const std::string &n = p.name;
		std::string at = "_msg->" + n;
		switch (p.kind) {
		case Kind::Scalar:
			if (p.countOf >= 0) {
				s += "    if (" + at + " > (" + m.params[p.countOf].extent +
				    ")) {\n        return kIOReturnBadArgument;\n    }\n";
			}
			pass(p.element == "bool" ? at + " != 0" : at);
			break;
		case Kind::ScalarIn:
			s += "    " + p.element + " _" + n + ";\n    bcopy(&" + at + ", &_" + n + ", sizeof(_" + n + "));\n";
			pass("&_" + n);
			break;
		case Kind::String:
			s += "    if (strnlen(" + at + ", sizeof(" + at + ")) >= sizeof(" + at + ")) {\n"
			    "        return kIOReturnBadArgument;\n    }\n";
			pass("&" + at + "[0]");
			break;
		case Kind::ArrayIn:
			pass("&" + at + "[0]");
			break;
		case Kind::ObjectIn:
			s += "    " + p.element + " * _" + n + " = OSDynamicCast(" + p.element + ", (OSObject *) " + at + ");\n"
			    "    if (!_" + n + " && " + at + ") {\n        return kIOReturnBadArgument;\n    }\n";
			if (p.target) {
				s += "    if (!_" + n + " || (targetActionClass && !_" + n +
				    "->metaCast(targetActionClass))) {\n        return kIOReturnBadArgument;\n    }\n";
			}
			pass("_" + n);
			break;
		case Kind::ObjectArray:
			s += "    " + p.element + " * _" + n + "[" + p.extent + "];\n"
			    "    for (unsigned _i = 0; _i < (" + p.extent + "); _i++) {\n"
			    "        _" + n + "[_i] = OSDynamicCast(" + p.element + ", (OSObject *) " + at + "[_i]);\n"
			    "        if (!_" + n + "[_i] && " + at + "[_i]) {\n            return kIOReturnBadArgument;\n        }\n"
			    "    }\n";
			pass("_" + n);
			break;
		case Kind::Port:
			s += "    if (!iig_port_check(rpc, &_mach->" + n + "__descriptor)) {\n"
			    "        return kIOReturnBadArgument;\n    }\n";
			pass("_mach->" + n + "__descriptor.name");
			break;
		case Kind::Block:
			pass("NULL");
			break;
		case Kind::ScalarInOut:
			s += "    if (" + at + " > (" + m.params[p.countOf].extent +
			    ")) {\n        return kIOReturnBadArgument;\n    }\n";
			s += "    " + p.element + " _" + n + " = " + at + ";\n";
			pass("&_" + n);
			break;
		case Kind::ScalarOut:
			s += "    " + p.element + " _" + n + ";\n    bzero(&_" + n + ", sizeof(_" + n + "));\n";
			pass("&_" + n);
			break;
		case Kind::ArrayOut:
			s += "    " + p.element + " _" + n + "[" + p.extent + "];\n    bzero(&_" + n + ", sizeof(_" + n + "));\n";
			pass("&_" + n + "[0]");
			break;
		case Kind::ObjectOut:
			s += "    " + p.element + " * _" + n + " = NULL;\n";
			pass("&_" + n);
			break;
		case Kind::Other:
			break;
		}
	}
	s += "\n";
	if (m.isVoid()) {
		return s + "    handler(" + call + ");\n    return kIOReturnSuccess;\n}\n\n";
	}
	if (l.result) {
		s += "    " + m.result + " _result = handler(" + call + ");\n";
	} else {
		s += "    _ret = handler(" + call + ");\n"
		    "    if (kIOReturnSuccess != _ret) {\n        return _ret;\n    }\n";
	}
	if (!reply) {
		return s + "    return kIOReturnSuccess;\n}\n\n";
	}
	for (const Param &p : m.params) {
		if (p.kind == Kind::ScalarInOut) {
			s += "    if (_" + p.name + " > (" + m.params[p.countOf].extent + ")) {\n        return kIOReturnOverrun;\n    }\n";
		}
	}
	// Only now: the reply may share its memory with the message.
	s += "\n    " + l.prefix + "_Rpl * const _rpl = (" + l.prefix + "_Rpl *) rpc.reply;\n"
	    "    bzero(_rpl, sizeof(*_rpl));\n"
	    "    _rpl->mach.msgh.msgh_id = kIORPCVersionCurrentReply;\n"
	    "    _rpl->mach.msgh.msgh_size = sizeof(*_rpl);\n"
	    "    _rpl->mach.msgh_body.msgh_descriptor_count = " + total(l.out) + ";\n"
	    "    _rpl->content.__hdr.msgid = " + m.idName() + ";\n"
	    "    _rpl->content.__hdr.flags = kIORPCMessageOneway;\n"
	    "    _rpl->content.__hdr.objectRefs = " + total(l.out) + ";\n";
	descriptorTypes(s, l.out, "_rpl->");
	if (l.result) {
		s += "    _rpl->content.__result = _result;\n";
	}
	for (const Param &p : m.params) {
		const std::string &n = p.name;
		if (p.kind == Kind::ObjectOut) {
			s += "    _rpl->content." + n + " = (OSObjectRef) _" + n + ";\n";
		} else if (p.kind == Kind::ScalarOut || p.kind == Kind::ScalarInOut) {
			s += "    _rpl->content." + n + " = _" + n + ";\n";
		} else if (p.kind == Kind::ArrayOut) {
			s += "    bcopy(&_" + n + "[0], &_rpl->content." + n + "[0], sizeof(_rpl->content." + n + "));\n";
		}
	}
	return s + "    return kIOReturnSuccess;\n}\n\n";
}

// A case of a _Dispatch: the arguments pass to the class's _Impl.
std::string
dispatchCase(const Model &model, const Class &c, const Method &m)
{
	Reference r = {m.root()->owner, m.root()};
	std::string extra;
	if (!m.typeAnnotation.empty()) {
		r = typeOf(model, c, m.typeAnnotation);
		extra = ", OSTypeID(" + actionClass(c, m) + ")";
	}
	std::string call = names(m);
	if (invokeReply(m)) {
		call = "rpc" + std::string(call.empty() ? "" : ", ") + call;
	}
	std::string invokeName = r.c->name + "::" + r.m->name + "_Invoke";
	std::string s = "    case " + m.idName() + ":\n";
	if (m.isStatic) {
		return s + "        return " + invokeName + "(rpc, &" + c.name + "::" + m.name + "_Impl);\n";
	}
	return s + "        return " + invokeName + "(rpc, self,\n"
	    "            [](" + handlerArguments(m) + ") -> " + m.result + " {\n"
	    "                return static_cast<" + c.name + " *>(_target)->" + m.name + "_Impl(" + call + ");\n"
	    "            }" + extra + ");\n";
}

std::string
dispatch(const Model &model, const Class &c)
{
	std::string cases, metaCases;
	for (auto &m : c.methods) {
		if (implements(*m)) {
			(m->isStatic ? metaCases : cases) += dispatchCase(model, c, *m);
		}
	}
	bool root = !c.super || c.super->parseOnly;
	std::string fallback = root ? "self->OSMetaClassBase::Dispatch(rpc)"
	    : c.superName + "::_Dispatch(self, rpc)";
	auto body = [](const std::string &cases, const std::string &fallback) {
		return "    if (!rpc.kernelContent) {\n        return kIOReturnIPCError;\n    }\n"
		    "    switch (rpc.kernelContent->msgid) {\n" + cases +
		    "    default:\n        return " + fallback + ";\n    }\n}\n\n";
	};
	return "kern_return_t\n" + c.name + "::Dispatch(const IORPC rpc)\n{\n"
	    "    return _Dispatch(this, rpc);\n}\n\n"
	    "kern_return_t\n" + c.name + "::_Dispatch(" + c.name + " * self, const IORPC rpc)\n{\n" +
	    body(cases, fallback) +
	    "kern_return_t\n" + c.name + "::MetaClass::Dispatch(const IORPC rpc)\n{\n" +
	    body(metaCases, "OSMetaClassBase::Dispatch(rpc)");
}

const char kHelpers[] = R"(
static_assert(sizeof(mach_msg_port_descriptor_t) == sizeof(mach_msg_ool_descriptor_t),
    "the descriptors of an object have one size in the kernel");

static __unused void
iig_release(OSObjectRef ref)
{
    if (ref) {
        ((OSObject *) ref)->release();
    }
}

// A message that reaches an _Invoke: what its fixed layout says it carries.
static __unused kern_return_t
iig_message_check(const IORPC & rpc, size_t size, uint64_t descriptors, uint64_t refs)
{
    if (!rpc.kernelContent || !rpc.message || rpc.sendSize < size
        || rpc.message->msgh_body.msgh_descriptor_count != descriptors
        || rpc.kernelContent->objectRefs != refs) {
        return kIOReturnIPCError;
    }
    return kIOReturnSuccess;
}

// From user space only a send right is accepted: copyin has made it one.
static __unused bool
iig_port_check(const IORPC & rpc, const mach_msg_port_descriptor_t * descriptor)
{
    return MACH_MSG_PORT_DESCRIPTOR == descriptor->type
        && ((kIORPCMessageKernel & rpc.kernelContent->flags)
        || MACH_MSG_TYPE_MOVE_SEND == descriptor->disposition);
}

// The reply to a message sent from here, which user space may have written.
// One that is not what was expected is dropped, with the references it holds.
static __unused bool
iig_reply_check(IORPCMessageMach * mach, uint64_t msgid, size_t size, uint64_t refs)
{
    const size_t   base  = sizeof(IORPCMessageMach);
    const size_t   total = mach->msgh.msgh_size;
    const uint64_t count = mach->msgh_body.msgh_descriptor_count;
    IORPCMessage * message;
    size_t         offset;

    if (kIORPCVersionCurrentReply != mach->msgh.msgh_id || total < base + sizeof(*message)
        || count > (total - base - sizeof(*message)) / sizeof(mach->objects[0])) {
        return false;
    }
    offset  = base + count * sizeof(mach->objects[0]);
    message = (IORPCMessage *)((uintptr_t) mach + offset);
    if (kIORPCMessageError & message->flags) {
        return false;
    }
    if (total == size && count == refs && message->objectRefs == refs && message->msgid == msgid) {
        return true;
    }
    for (uint64_t idx = 0; idx < message->objectRefs && idx < count
        && idx < (total - offset - sizeof(*message)) / sizeof(OSObjectRef); idx++) {
        iig_release(message->objects[idx]);
        message->objects[idx] = 0;
    }
    return false;
}

)";

} // namespace

std::string
emitHeader(const Options &o, const Model &model)
{
	struct Edit { size_t begin, end; std::string text; };
	std::vector<Edit> edits;

	for (const Class *c : model.order) {
		edits.push_back({c->begin, c->end, classHeader(*c)});
	}
	for (auto &c : model.extensions) {
		if (c->fromMain) {
			edits.push_back({c->begin, c->end, "/* merged into class " + c->extends + " */"});
		}
	}
	std::sort(edits.begin(), edits.end(),
	    [](const Edit &a, const Edit &b) { return a.begin > b.begin; });

	// The file itself, with its classes replaced.
	std::string text = model.text;
	for (const Edit &e : edits) {
		text.replace(e.begin, e.end - e.begin, e.text);
	}
	// The "@iig implementation" blocks go to the other file.
	for (size_t b; (b = text.find("@iig implementation")) != std::string::npos;) {
		size_t e = text.find("@iig end", b);
		size_t n = e == std::string::npos ? b + 19 : e + 8;
		text.replace(b, n - b, "");
	}
	std::string out;
	size_t at = 0;
	while (at < text.size()) {
		size_t end = text.find('\n', at);
		end = end == std::string::npos ? text.size() : end;
		std::string line = text.substr(at, end - at);
		size_t h = line.find_first_not_of(" \t");
		if (h != std::string::npos && line[h] == '#' && line.find("include") != std::string::npos) {
			for (const char *z : {".iig>", ".iig\""}) {
				size_t p = line.find(z);
				if (p != std::string::npos) {
					line.replace(p, 4, ".h");
				}
			}
		}
		out += line + "\n";
		at = end + 1;
	}
	return "/* Generated by Minkar's iig from " + baseName(o.def) + ". */\n" + out;
}

std::string
emitImplementation(const Options &o, const Model &model)
{
	std::string header = baseName(o.header);
	std::string s = "/* Generated by Minkar's iig from " + baseName(o.def) + ". */\n\n"
	    "#if KERNEL\n\n";

	s += o.framework.empty() ? "#include \"" + header + "\"\n"
	    : "#include <" + o.framework + "/" + header + ">\n";
	for (const std::string &line : model.implementation) {
		s += line + "\n";
	}
	for (const char *h : {"libkern/c++/OSArray.h", "libkern/c++/OSBoolean.h", "libkern/c++/OSData.h",
	    "libkern/c++/OSDictionary.h", "libkern/c++/OSNumber.h", "libkern/c++/OSOrderedSet.h",
	    "libkern/c++/OSSet.h", "libkern/c++/OSString.h", "IOKit/IORPC.h", "IOKit/IOReturn.h",
	    "IOKit/IOLib.h"}) {
		s += "#include <" + std::string(h) + ">\n";
	}
	if (!model.order.empty()) {
		s += kHelpers;
	}
	for (const Class *c : model.order) {
		if (c->native) {
			s += "OSDefineMetaClassAndStructors(" + c->name + ", " + c->superName + ");\n\n";
		}
		for (auto &m : c->methods) {
			if (remote(*m) && !m->typeAnnotation.empty()) {
				s += "OSDefineMetaClassAndStructors(" + actionClass(*c, *m) + ", OSAction);\n\n";
			}
		}
		s += dispatch(model, *c);
		for (auto &m : c->methods) {
			if (remote(*m) && !m->typeAnnotation.empty()) {
				Reference r = typeOf(model, *c, m->typeAnnotation);
				std::string a = actionClass(*c, *m);
				s += "kern_return_t\n" + c->name + "::CreateAction" + m->name +
				    "(size_t referenceSize, OSAction ** action)\n{\n"
				    "    OSString * typeName = OSString::withCString(\"" + a + "\");\n"
				    "    if (!typeName) {\n        return kIOReturnNoMemory;\n    }\n"
				    "    kern_return_t ret = OSAction::CreateWithTypeName(this, " + m->idName() + ",\n"
				    "        " + r.m->idName() + ", referenceSize, typeName, action);\n"
				    "    typeName->release();\n"
				    "    return ret;\n}\n\n";
				continue;
			}
			// TYPE on a parameter: the method it names must exist.
			for (const Param &p : m->params) {
				if (!p.typeAnnotation.empty()) {
					typeOf(model, *c, p.typeAnnotation);
				}
			}
			if (!introduces(*m)) {
				continue;
			}
			Layout l = layout(*c, *m);
			s += structures(l, *m);
			s += m->has("REPLY") ? replyStub(l, *c, *m) : stub(l, *c, *m);
			s += invoke(l, *c, *m, m->targetParam() >= 0);
			if (m->targetParam() >= 0) {
				s += invoke(l, *c, *m, false);
			}
		}
	}
	return s + "#endif /* KERNEL */\n";
}

} // namespace iig
