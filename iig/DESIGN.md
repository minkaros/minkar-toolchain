<!--
SPDX-License-Identifier: BSD-2-Clause
Copyright (c) 2026 The Minkar contributors
Part of Minkar.
-->

# iig: what it generates and why

`iig` reads a DriverKit interface (`X.iig`) and writes `X.h` and `X.iig.cpp`. It is
written from scratch. This document is the record of where each decision comes from.

Sources used, and nothing else:

- xnu-12377.121.6 as published (commit `ac9718fb1af6`). Paths below are relative to it;
  `IOUserServer.cpp` is `iokit/Kernel/IOUserServer.cpp` and `IORPC.h` is
  `iokit/DriverKit/IORPC.h`. The exported symbol lists (`config/*.exports`) give the
  mangled names of what is generated, with their parameter types.
- The comments of the `.iig` files themselves.

No page of developer.apple.com was needed. No output of another IIG was read, nor the
`iig.cpp` that was here before. Where no source decides something, the entry says
**own choice**.

## Structure

`main.cpp` (options), `parse.cpp` (`.iig` to a model), `emit.cpp` (model to files).
C++17, no dependencies.

**Own choice:** a parser of its own and not libclang. A `.iig` is a small subset of C++
(conditionals, typedefs, class declarations with annotations), and the tool must build
with the host's compiler before any of the toolchain's LLVM exists. From what follows
`--` only `-I` (to find the `.iig` files a `.iig` includes) and `-D` are used; other
headers are not read.

Conditionals are evaluated with the `-D` given and `__IIG=1`. `KERNEL` is an annotation
for iig (OSObject.iig:79-81), so in a condition it is not defined. A class that only exists with
`__IIG` (OSMetaClassBase, OSObject.iig:259) is used for the hierarchy and not emitted.

## The header

| What | Source |
|---|---|
| The file's text stays as it is (typedefs, enums, comments, license); classes are replaced by what is generated, `.iig` includes become `.h` | `iokit/DriverKit/Makefile`: `X.h` is installed in place of `X.iig`; the `#if !__IIG` and `#if KERNEL` parts of the `.iig` files only make sense in the header |
| The lines of `@iig implementation ... @iig end` go to `X.iig.cpp` | OSObject.iig:277-279, IOService.iig, TestDextRematch.iig: they are `#include`s of what the implementation needs |
| `X_Methods`, `X_KernelMethods` macros | `OSMetaClass.h:1834`, `_OS_ADD_METHODS_dispatch` expands both in a class body |
| `X::MetaClass::Dispatch` is defined by the generated code | `OSMetaClass.h:1829` declares it; `Libkern.exports:451` |
| `virtual Dispatch(const IORPC)`, `static _Dispatch(X *, const IORPC)` | `OSMetaClass.h:929` and `:1838` (`SUPERDISPATCH` is `&super::_Dispatch`); `Libkern.exports:390`, `:394`, `:452` |
| `X_method_Args` | OSObject.iig:309 (`DEFN`) and `:318` (`IMPL`); `IOUserServer.cpp:1337` |
| `OSDispatchMethod supermethod = NULL` after the arguments of an instance method | mangled names, e.g. `Private.exports:165`; `Start(provider, SUPERDISPATCH)` in TestDextRematchKernel.cpp |
| A static method has no `supermethod` | `IOKit.exports:1295` (`IODataQueueDispatchSource::Create`) |
| `method_Impl`, with the parameters as declared | definitions in `IOUserServer.cpp` |
| An `INVOKEREPLY` method's `_Impl` and handler start with `const IORPC` | `IOUserServer.cpp:1661`, `IOKit.exports:843` |
| `C * const name[N]` is passed as `C **` | `IOUserServer.cpp:804` |
| `method_Invoke(IORPC, OSMetaClassBase *, handler)`; a static one without the object | mangled names, e.g. `Private.exports:161` and `:169`. The handler type's name, `method_Handler`, is **own choice** (not part of a mangled name) |
| A second `_Invoke` with a `const OSMetaClass *` for a method with a `TARGET` | `Private.exports:170` |
| `LOCAL` static: `X::method` is only declared, and `X::method_Call` sends the message | `IOUserServer.cpp:1337` defines `OSAction::Create` itself; `Private.exports:159` |
| `LOCALONLY`: declared, not virtual, when the class is the kernel's own; as written when it is `NATIVE` | `IOUserServer.cpp:499`, `:666`, `:5520` define the ones the kernel has. A virtual one (`init`, `ExternalMethod`) cannot be declared again in a class the kernel declares by hand (`OSObject.h:261`, `IOUserClient.h:385`) |
| A `NATIVE` class is declared whole: `OSDeclareDefaultStructorsWithDispatch`, `ivars`, `super` | no header of xnu declares it; `IOUserServer.cpp` uses `ivars` of type `X_IVars *` (`:195`, `:204`, `:1434`) and `super::` after `#undef super` (`:191`, `:1430`), so `super` is a typedef of the class |
| `EXTENDS(X)` methods are X's | `IOKit.exports:164` (`IODispatchQueue::SetPort`) |
| `OSAction_Class_Method` for a method with `TYPE` | `Private.exports:208-210`; must derive directly from OSAction, `IOUserServer.cpp:1263` |
| `CreateActionMethod(size_t, OSAction **)` | OSAction.iig:48-52, `IOUserServer.cpp:6592` |
| Everything generated is `public` | `IOUserServer.cpp:6592` calls IOUserClient's from a derived class, `:1303` another class's `ivars`. Finer access: **own choice** not to have it in the kernel |
| `__attribute__((availability(...)))` on methods is dropped | **own choice**: for `driverkit`, it has no meaning in the kernel |

The header declares nothing for user space yet (`#if KERNEL` wraps the classes).

## Messages

The published example of a message is OSObject_Instantiate (`IOUserServer.h:56-90`).
A method's structs follow it:

```
X_m_Msg { IORPCMessageMach mach; T arg__descriptor...; X_m_Msg_Content content; }  // pack 4
X_m_Msg_Content { IORPCMessage __hdr; OSObjectRef __object; <objects>; <the rest> }
```

| What | Source |
|---|---|
| `__object` first, then each object argument; objects are contiguous after the header | `IOUserServer.h:63`, `IORPC.h:188` (`objects[0]`), `IOUserServer.cpp:3760` and `:3908` walk them |
| One descriptor per object, in the same order; `mach` ports follow and are not counted in `objectRefs` | `IOUserServer.cpp:3908`: `isObjectPort = idx < refs` |
| A serializable class (`IIG_SERIALIZABLE`) has an OOL descriptor, any other a port one | `IOUserServer.cpp:3760`, `:3908`; OSObject.iig:76. That this is what the annotation selects is deduced: only property-list classes carry it and only OOL is serialized |
| `msgh_id`, `msgid`, `flags`, `objectRefs` of a reply, and the reply's `kIORPCMessageOneway` | `IOUserServer.cpp:3122-3135` (objectInstantiate fills one by hand) |
| A reply has no `__object`; output objects first | `IOUserServer.h:69`: the reply has none |
| No `__result` in the reply of a method that returns `kern_return_t` | **own choice**, deduced: an error travels as IORPCMessageErrorReturn (`IOUserServer.cpp:3358`, `:3671`), so a reply always means success. OSObject_Instantiate_Rpl does have one, but its result is not an error of the RPC |
| `__result` after the objects for another result (TestDextRematch's `bool`) | **own choice** |
| A method without result is one way | `IOUserServer.cpp:3302`, `:3608`; the `void` methods are those that expect no answer |
| `LOCALHOST` sets `kIORPCMessageLocalHost` | `IOUserServer.cpp:2454`; OSAction::Aborted, which the kernel calls (`IOUserClient.cpp:309`) |
| `kIORPCMessageSimpleReply` when there is a reply without objects | `IOUserServer.cpp:3470` and the trap's refusal of reply descriptors |
| `TARGET`: the object of the message is the action itself, and the action is an argument as well | `IOUserServer.cpp:3181` (target() replaces `objects[0]`) and the trap, which puts the action in `objects[1]` |
| `REPLY` (InterruptOccurred): takes the IORPC and writes its message into `rpc.reply` | `IOUserServer.cpp:1712` |
| A `REPLY` message has `msgh_id` kIORPCVersionCurrentReply, and its objects are retained | deduced: `IOUserServer.cpp:3350` refuses any other id (`:3684`), and with it copyOutObjects() releases the objects (`:3354`). The comment at `:3354` says an InvokeReply has another id; with these sources that could not work. See the open questions |
| Pointers to const are sent by value, pointers to non-const are returned; `const char[N]` is a string | the `_Impl`s (IODMACommand::Create, `:959`; SetName, `:242`) |
| A parameter `xCount` counts the array `x` | deduced from the five arrays of these interfaces and from `IOUserServer.cpp:801` and `:1056`, which use the count without a limit: somebody has to check it before. If it is a pointer it is sent too (`:1056` reads it) |
| Content has natural alignment; `bool` is a byte that is compared with 0 | **own choice** |
| `PORTMAKESEND`, `PORTCOPYSEND`: the disposition sent | OSObject.iig:67-68. Received: only a send right, which copyin makes of both |
| A block is a 64-bit slot that is always 0; the `_Impl` gets NULL | **own choice**: a block cannot be called across the boundary, its address must not leave the kernel, and one from user space must not be called in it. No `_Impl` of xnu uses it |

`rpc.kernelContent` and not `rpc.message` gives the content of a message received
(`IOUserServer.cpp:3227`, `:3321`: header and content are in different buffers).

## Message ids

FNV-1a, 64 bits, of `Class::Method` of the method that is not an override; bit 63
cleared, and set if the method is annotated `KERNEL`; ids whose upper half is 0 or 1 get
bit 62, so none is `OSObject_Instantiate_ID` (`IOUserServer.h:56`). Two methods with the
same id stop the translation. **Own choice:** the vendor's ids cannot be deduced from
xnu. Nothing in xnu depends on their value; IOUserServer looks them up in the sorted
table that the user side registers (`IOUserServer.cpp:2863`). Bit 63 is
`kIORPCMessageIDKernel` (`IORPC.h:173`), which xnu never tests; that it corresponds to
`KERNEL` is a guess. `X_m_ID` as the macro's name: from `OSObject_Instantiate_ID`.

## Dispatch

`_Dispatch` is a `switch` on `msgid` with the methods that have an `_Impl` (not
`LOCALONLY`, not `= 0`), the overrides included, that calls `_Invoke` with a function
which calls the class's `_Impl`; the default is the superclass's `_Dispatch` **by the
`.iig` hierarchy**, and for OSObject, OSMetaClassBase::Dispatch
(`IOUserServer.cpp:2431`). `MetaClass::Dispatch` has the static ones. A method with
`TYPE` uses the `_Invoke` of the one it implements, with its OSAction class (deduced
from `Private.exports:170` and the absence of a `KernelCompletion_Invoke`).

There is no method table in the kernel: OSClassDescription (`IORPC.h:241`) is what user
space registers (IOUserServer::registerClass), so the kernel side does not emit it, and
`QUEUENAME` is parsed and unused.

## Checks on what comes from user space

All **own choice**. An `_Invoke` requires the exact descriptor and object counts and at
least the message's size; casts each object to its class (NULL is accepted,
another class is kIOReturnBadArgument); requires strings to end within
their array, counts to be within theirs and ports to be send rights. It calls the
handler with outputs in local memory and writes the reply afterwards, because in
a call within the kernel the reply shares the memory of the message (rpc() leaves the
answer in the message's buffer, `IOUserServer.cpp:3626`, so a stub needs it so). A
reply that a stub receives is checked the same way, and its references are released
if it is not what was expected. A count returned is never above what the caller
had room for. Buffers are zeroed before they are filled.

Two consequences: IOUserServer::Panic with an unterminated reason is refused
before its `_Impl`, which would accept it (`IOUserServer.cpp:2318`); and a
CheckForWork that the kernel sent would have no reader for its answer, as nothing in
xnu sends one.

## User side

Not emitted. The structs and ids above are independent of `KERNEL`. To add: the user
classes with LOCAL and LOCALONLY semantics, OSClassDescription with QUEUENAME,
the descriptors' user sizes, and the availability attributes.

## Tests

`bmake check` in `iig/` (with `XNU=` an xnu source tree): tests/check.sh checks the text
generated from Sample.iig, inputs that must be refused, and the 19 interfaces of xnu; and
runs Sample's generated code on the host (tests/runtime) with xnu's IORPC.h: calls through
the stubs, an OSAction with its type, and malformed messages. The kernel build is the
test that the output compiles there.

## Open questions

1. The vendor's message ids.
2. Whether a REPLY message's `msgh_id` should be kIORPCVersionCurrent.
3. Whether a success reply carries `__result`.
4. What `REMOTE`, `CONCRETE` and kIORPCMessageIDKernel mean; no interface uses them.
5. The layout of the fields that are not objects (order and alignment).
