/*
 * SPDX-License-Identifier: BSD-2-Clause
 * Copyright (c) 2026 The Minkar contributors
 * Part of Minkar.
 *
 * iig: the interface generator for DriverKit's .iig files.
 * The design and the source of every format decision: DESIGN.md.
 */

#ifndef MINKAR_IIG_H
#define MINKAR_IIG_H

#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace iig {

struct Options {
	std::string def;
	std::string header;
	std::string impl;
	std::string framework;
	std::vector<std::string> includeDirs;       // -I after "--"
	std::map<std::string, std::string> defines; // -D after "--"
};

struct Token {
	enum Kind { Ident, Number, String, Punct, End } kind;
	std::string text;
	size_t pos; // offset in the file's text
};

// What a parameter is on the wire.
enum class Kind {
	Scalar,      // by value
	ScalarIn,    // const T *: one T, sent
	ScalarOut,   // T *: one T, returned
	ScalarInOut, // T * count of an output array: capacity sent, count returned
	String,      // const char [N]
	ArrayIn,     // const T [N]
	ArrayOut,    // T [N]
	ObjectIn,    // C *
	ObjectOut,   // C **
	ObjectArray, // C * const [N]
	Port,        // mach_port_t
	Block,       // a block: never carried between kernel and user
	Other        // valid only in LOCALONLY methods
};

struct Param {
	std::string type;  // declared type without the name and array bounds
	std::string name;
	std::string bound; // array bound as declared, empty if none
	std::vector<std::string> annotations;
	std::string typeAnnotation; // TYPE(x)

	Kind kind = Kind::Other;
	std::string element; // the element or pointee type, or the class name
	std::string extent;  // number of elements, an expression
	bool serializable = false;
	bool target = false;
	int countOf = -1; // this parameter counts the elements of that array
	int count = -1;   // the parameter that counts this array's elements

	std::string declaration() const; // "type name[bound]"
};

struct Class;

struct Method {
	Class *owner = nullptr;
	std::string result;
	std::string name;
	std::vector<Param> params;
	bool isVirtual = false, isStatic = false, isConst = false;
	bool isPure = false, isOverride = false;
	std::set<std::string> annotations;
	std::string typeAnnotation; // TYPE(x) on the method
	Method *base = nullptr;     // the declaration this overrides
	size_t pos = 0;

	bool has(const std::string &a) const;
	const Method *root() const;
	bool localOnly() const { return root()->has("LOCALONLY"); }
	bool isVoid() const { return result == "void"; }
	bool returnsStatus() const;
	std::string idName() const; // the macro that holds the message id
	uint64_t id() const;
	int targetParam() const;
};

struct Class {
	std::string name, superName, extends;
	bool kernel = false, native = false;
	bool parseOnly = false; // only visible to iig (#if __IIG)
	bool fromMain = false;  // declared in the file being translated
	size_t begin = 0, end = 0; // span in the file, the ';' included
	std::vector<std::unique_ptr<Method>> methods;
	Class *super = nullptr;
};

struct Model {
	std::map<std::string, std::unique_ptr<Class>> classes;
	std::vector<Class *> order;      // main file's classes, as declared
	std::vector<std::unique_ptr<Class>> extensions;
	std::set<std::string> classNames; // declared or forward declared
	std::set<std::string> serializable;
	struct ArrayType { std::string element, bound; };
	std::map<std::string, ArrayType> arrays; // typedef T name[N]
	std::set<std::string> blocks;            // typedef R (^name)(...)
	std::map<std::string, std::string> classPointers; // typedef C * name

	std::string text;                       // the main file's text
	std::vector<std::string> implementation; // lines of "@iig implementation"
};

[[noreturn]] void fail(const std::string &file, const std::string &text,
    size_t pos, const std::string &message);

void parse(const Options &options, Model &model);
std::string emitHeader(const Options &options, const Model &model);
std::string emitImplementation(const Options &options, const Model &model);

} // namespace iig

#endif
