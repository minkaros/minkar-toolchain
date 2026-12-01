/*
 * SPDX-License-Identifier: BSD-2-Clause
 * Copyright (c) 2026 The Minkar contributors
 * Part of Minkar.
 *
 * Reads a .iig file, and the .iig files it includes, into a Model.
 *
 * A .iig is C++ restricted to what declares an interface, so this is a
 * parser of that subset and not of C++: conditionals are evaluated, class
 * bodies are parsed, and everything else is skipped (the header keeps it
 * verbatim).
 */

#include "iig.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace iig {

void
fail(const std::string &file, const std::string &text, size_t pos,
    const std::string &message)
{
	size_t line = 1 + std::count(text.begin(),
	    text.begin() + std::min(pos, text.size()), '\n');
	fprintf(stderr, "%s:%zu: error: %s\n", file.c_str(), line, message.c_str());
	exit(1);
}

namespace {

using Macros = std::map<std::string, std::string>;

// The annotations of OSObject.iig, in both spellings.
const std::set<std::string> kPlain = {
	"KERNEL", "NATIVE", "LOCAL", "LOCALONLY", "REMOTE", "LOCALHOST",
	"INVOKEREPLY", "REPLY", "PORTMAKESEND", "PORTCOPYSEND", "TARGET",
	"SERIALIZABLE", "CONCRETE"
};
const std::set<std::string> kWithArgument = { "TYPE", "EXTENDS", "QUEUENAME" };

std::string
unprefixed(const std::string &s)
{
	return s.compare(0, 4, "IIG_") == 0 ? s.substr(4) : s;
}

bool
isIdent(char c)
{
	return isalnum((unsigned char)c) || c == '_';
}

// Comments become spaces (newlines stay), so offsets do not change. The
// lines of an "@iig implementation ... @iig end" block are collected.
std::string
blankComments(const std::string &s, std::vector<std::string> *implementation)
{
	std::string out = s;
	size_t i = 0;

	while (i < s.size()) {
		size_t end = i;
		if (s.compare(i, 2, "//") == 0) {
			end = s.find('\n', i);
			end = end == std::string::npos ? s.size() : end;
		} else if (s.compare(i, 2, "/*") == 0) {
			end = s.find("*/", i + 2);
			end = end == std::string::npos ? s.size() : end + 2;
			size_t b = s.find("@iig implementation", i);
			size_t e = s.find("@iig end", i);
			if (implementation && b < e && e < end) {
				std::istringstream in(s.substr(b, e - b));
				std::string line;
				std::getline(in, line);
				while (std::getline(in, line)) {
					line.erase(0, line.find_first_not_of(" \t"));
					if (!line.empty()) {
						implementation->push_back(line);
					}
				}
			}
		} else if (s[i] == '"' || s[i] == '\'') {
			char quote = s[i++];
			while (i < s.size() && s[i] != quote) {
				i += s[i] == '\\' ? 2 : 1;
			}
			i++;
			continue;
		} else {
			i++;
			continue;
		}
		for (; i < end; i++) {
			if (out[i] != '\n') {
				out[i] = ' ';
			}
		}
	}
	return out;
}

std::vector<Token>
tokenize(const std::string &s, size_t base = 0)
{
	std::vector<Token> v;
	size_t i = 0;

	while (i < s.size()) {
		size_t b = i;
		if (isspace((unsigned char)s[i])) {
			i++;
			continue;
		}
		Token::Kind kind = Token::Punct;
		if (isdigit((unsigned char)s[i])) {
			kind = Token::Number;
			while (i < s.size() && (isIdent(s[i]) || s[i] == '.')) {
				i++;
			}
		} else if (isIdent(s[i])) {
			kind = Token::Ident;
			while (i < s.size() && isIdent(s[i])) {
				i++;
			}
		} else if (s[i] == '"' || s[i] == '\'') {
			kind = Token::String;
			char quote = s[i++];
			while (i < s.size() && s[i] != quote) {
				i += s[i] == '\\' ? 2 : 1;
			}
			i = std::min(i + 1, s.size());
		} else {
			static const char *two[] = {
				"::", "&&", "||", "==", "!=", "<=", ">=", "<<", ">>"
			};
			i++;
			for (const char *t : two) {
				if (s.compare(b, 2, t) == 0) {
					i = b + 2;
					break;
				}
			}
		}
		v.push_back({kind, s.substr(b, i - b), base + b});
	}
	v.push_back({Token::End, "", base + s.size()});
	return v;
}

// The #if expressions.
class Condition {
public:
	Condition(const std::string &s, const Macros &m) : tokens(tokenize(s)), macros(m) {}
	bool value() { return binary(0) != 0; }

private:
	std::vector<Token> tokens;
	const Macros &macros;
	size_t at = 0;

	const Token &peek() { return tokens[at]; }
	Token next() { return tokens[peek().kind == Token::End ? at : at++]; }
	bool accept(const char *t)
	{
		if (peek().text != t) {
			return false;
		}
		at++;
		return true;
	}
	static int precedence(const std::string &op)
	{
		static const std::map<std::string, int> p = {
			{"||", 1}, {"&&", 2}, {"==", 6}, {"!=", 6}, {"<", 7}, {">", 7},
			{"<=", 7}, {">=", 7}, {"+", 9}, {"-", 9}
		};
		auto it = p.find(op);
		return it == p.end() ? 0 : it->second;
	}
	long long binary(int limit)
	{
		long long a = unary();
		for (;;) {
			std::string op = peek().text;
			int p = precedence(op);
			if (p == 0 || p <= limit) {
				return a;
			}
			next();
			long long b = binary(p);
			if (op == "||") a = a || b;
			else if (op == "&&") a = a && b;
			else if (op == "==") a = a == b;
			else if (op == "!=") a = a != b;
			else if (op == "<") a = a < b;
			else if (op == ">") a = a > b;
			else if (op == "<=") a = a <= b;
			else if (op == ">=") a = a >= b;
			else if (op == "+") a = a + b;
			else a = a - b;
		}
	}
	long long unary()
	{
		if (accept("!")) {
			return !unary();
		}
		if (accept("-")) {
			return -unary();
		}
		if (accept("(")) {
			long long v = binary(0);
			accept(")");
			return v;
		}
		Token t = next();
		if (t.kind == Token::Number) {
			return strtoll(t.text.c_str(), nullptr, 0);
		}
		if (t.kind != Token::Ident) {
			return 0;
		}
		if (t.text == "defined") {
			bool paren = accept("(");
			std::string name = next().text;
			if (paren) {
				accept(")");
			}
			return macros.count(name);
		}
		if (accept("(")) { // __has_attribute(x) and the like
			for (int depth = 1; depth > 0 && peek().kind != Token::End;) {
				std::string x = next().text;
				depth += x == "(" ? 1 : x == ")" ? -1 : 0;
			}
			return 0;
		}
		auto it = macros.find(t.text);
		return it == macros.end() ? 0 : strtoll(it->second.c_str(), nullptr, 0);
	}
};

struct Include { std::string name; bool quoted; };

// Evaluates the conditionals of text (comments already blanked): inactive
// lines and the directives themselves become spaces.
std::string
activate(const std::string &text, Macros &macros, std::vector<Include> *includes)
{
	std::string out = text;
	struct Level { bool parent, taken, active; };
	std::vector<Level> levels;
	bool active = true;
	size_t i = 0;

	while (i < text.size()) {
		size_t end = i, b = i;
		for (;;) { // a logical line
			end = text.find('\n', end);
			if (end == std::string::npos) {
				end = text.size();
				break;
			}
			if (end == 0 || text[end - 1] != '\\') {
				break;
			}
			end++;
		}
		i = end + 1;
		std::string line = text.substr(b, end - b);
		size_t h = line.find_first_not_of(" \t");
		bool directive = h != std::string::npos && line[h] == '#';

		if (directive) {
			std::string s = line.substr(h + 1);
			for (size_t p; (p = s.find("\\\n")) != std::string::npos;) {
				s.replace(p, 2, "  ");
			}
			size_t k = s.find_first_not_of(" \t");
			size_t e = k;
			while (e < s.size() && isIdent(s[e])) {
				e++;
			}
			std::string word = k == std::string::npos ? "" : s.substr(k, e - k);
			std::string rest = k == std::string::npos ? "" : s.substr(e);
			std::vector<Token> t = tokenize(rest);

			if (word == "if" || word == "ifdef" || word == "ifndef") {
				bool v = false;
				if (active) {
					v = word == "if" ? Condition(rest, macros).value()
					    : (macros.count(t[0].text) != 0) == (word == "ifdef");
				}
				levels.push_back({active, v, active && v});
				active = active && v;
			} else if (word == "elif" && !levels.empty()) {
				Level &l = levels.back();
				l.active = l.parent && !l.taken && Condition(rest, macros).value();
				l.taken |= l.active;
				active = l.active;
			} else if (word == "else" && !levels.empty()) {
				Level &l = levels.back();
				l.active = l.parent && !l.taken;
				l.taken = true;
				active = l.active;
			} else if (word == "endif" && !levels.empty()) {
				active = levels.back().parent;
				levels.pop_back();
			} else if (active && word == "define" && t[0].kind == Token::Ident) {
				size_t v = rest.find(t[0].text) + t[0].text.size();
				// __attribute__ annotations are not values, and KERNEL
				// is an annotation for iig and a condition for nobody.
				if (!kPlain.count(unprefixed(t[0].text))) {
					macros[t[0].text] = rest.substr(v);
				}
			} else if (active && word == "undef") {
				macros.erase(t[0].text);
			} else if (active && includes && word == "include") {
				size_t q = rest.find_first_of("<\"");
				size_t z = q == std::string::npos ? q
				    : rest.find(rest[q] == '<' ? '>' : '"', q + 1);
				if (z != std::string::npos) {
					includes->push_back({rest.substr(q + 1, z - q - 1), rest[q] == '"'});
				}
			}
		}
		if (directive || !active) {
			for (size_t p = b; p < end; p++) {
				if (out[p] != '\n') {
					out[p] = ' ';
				}
			}
		}
	}
	return out;
}

std::string
join(const std::vector<Token> &t, size_t b, size_t e)
{
	std::string s;
	for (size_t i = b; i < e; i++) {
		if (!s.empty()) {
			s += ' ';
		}
		s += t[i].text;
	}
	return s;
}

class Parser {
public:
	Parser(const Options &o, Model &m) : options(o), model(m), macros(o.defines)
	{
		macros["__IIG"] = "1";
	}

	void file(const std::string &path, bool main)
	{
		std::ifstream in(path, std::ios::binary);
		if (!in) {
			fprintf(stderr, "iig: %s: cannot read\n", path.c_str());
			exit(1);
		}
		std::ostringstream all;
		all << in.rdbuf();
		std::string text = all.str();
		if (main) {
			model.text = text;
		}
		std::string clean = blankComments(text,
		    main ? &model.implementation : nullptr);
		std::vector<Include> includes;

		// What the compiler will see of the header: no __IIG. A class that
		// is not there is known to iig only (OSMetaClassBase).
		Macros compiled = macros;
		compiled.erase("__IIG");
		compiled["KERNEL"] = "1";
		std::string visible = activate(clean, compiled, nullptr);
		std::string active = activate(clean, macros, &includes);

		for (const Include &i : includes) {
			include(i, path);
		}

		Scope saved = std::move(scope);
		scope = {path, text, visible, tokenize(active), 0, main};
		declarations();
		scope = std::move(saved);
	}

	void finish();

private:
	struct Scope {
		std::string path, text, visible;
		std::vector<Token> t;
		size_t at = 0;
		bool main = false;
	};
	const Options &options;
	Model &model;
	Macros macros;
	Scope scope;
	std::set<std::string> seen;
	std::vector<std::pair<Class *, std::string>> errors;

	const Token &peek(size_t n = 0)
	{
		return scope.t[std::min(scope.at + n, scope.t.size() - 1)];
	}
	Token next()
	{
		Token t = peek();
		if (t.kind != Token::End) {
			scope.at++;
		}
		return t;
	}
	bool is(const char *s, size_t n = 0) { return peek(n).text == s; }
	bool accept(const char *s)
	{
		if (!is(s)) {
			return false;
		}
		next();
		return true;
	}
	[[noreturn]] void error(const std::string &m)
	{
		fail(scope.path, scope.text, peek().pos, m);
	}
	void expect(const char *s)
	{
		if (!accept(s)) {
			error(std::string("expected '") + s + "' before '" + peek().text + "'");
		}
	}
	// Consumes a balanced (...), [...] or {...}; returns what is inside.
	std::string balanced()
	{
		std::string open = next().text;
		std::string close = open == "(" ? ")" : open == "[" ? "]" : "}";
		size_t b = scope.at;
		for (int depth = 1; depth > 0;) {
			if (peek().kind == Token::End) {
				error("unbalanced '" + open + "'");
			}
			std::string x = next().text;
			depth += x == open ? 1 : x == close ? -1 : 0;
		}
		return join(scope.t, b, scope.at - 1);
	}
	void include(const Include &i, const std::string &from)
	{
		if (i.name.size() < 4 || i.name.compare(i.name.size() - 4, 4, ".iig") != 0) {
			return; // only interfaces carry what iig needs
		}
		if (!seen.insert(i.name).second) {
			return;
		}
		std::vector<std::string> dirs = options.includeDirs;
		if (i.quoted) {
			size_t slash = from.rfind('/');
			dirs.insert(dirs.begin(),
			    slash == std::string::npos ? "." : from.substr(0, slash));
		}
		for (const std::string &d : dirs) {
			std::string path = d + "/" + i.name;
			if (std::ifstream(path)) {
				file(path, false);
				return;
			}
		}
		fprintf(stderr, "%s: error: %s not found\n", from.c_str(), i.name.c_str());
		exit(1);
	}

	bool annotation(std::set<std::string> &set, std::string &type, std::string &extends)
	{
		std::string a = unprefixed(peek().text);
		if (is("__attribute__") && is("(", 1)) {
			next();
			balanced(); // availability: for the user side's declarations
			return true;
		}
		if (kPlain.count(a)) {
			next();
			set.insert(a);
			return true;
		}
		if (kWithArgument.count(a) && is("(", 1)) {
			next();
			std::string arg = balanced();
			std::string compact;
			for (char c : arg) {
				if (c != ' ') {
					compact += c;
				}
			}
			if (a == "TYPE") {
				type = compact;
			} else if (a == "EXTENDS") {
				extends = compact;
			}
			set.insert(a);
			return true;
		}
		return false;
	}

	void declarations();
	void typedefinition();
	void classDeclaration();
	void member(Class &c);
	Param parameter();
	void classify(Method &m, Param &p);
	Method *overridden(Class &c, const Method &m);
};

void
Parser::declarations()
{
	while (peek().kind != Token::End) {
		if (is("typedef")) {
			typedefinition();
		} else if (is("class")) {
			classDeclaration();
		} else if (is("{") || is("(")) {
			balanced();
		} else {
			next();
		}
	}
}

void
Parser::typedefinition()
{
	size_t b = scope.at + 1;
	while (!is(";")) {
		if (peek().kind == Token::End) {
			error("unterminated typedef");
		}
		if (is("{")) {
			balanced();
		} else {
			next();
		}
	}
	size_t e = scope.at;
	next();
	const std::vector<Token> &t = scope.t;

	for (size_t i = b; i + 2 < e; i++) {
		if (t[i].text == "(" && t[i + 1].text == "^") {
			model.blocks.insert(t[i + 2].text);
			return;
		}
		if (t[i].text == "(") {
			return; // function pointer
		}
	}
	if (e - b >= 4 && t[e - 1].text == "]") {
		size_t o = e - 1;
		while (o > b && t[o].text != "[") {
			o--;
		}
		if (o > b + 1) {
			model.arrays[t[o - 1].text] = {join(t, b, o - 1), join(t, o + 1, e - 1)};
		}
	} else if (e - b == 3 && t[b + 1].text == "*" && model.classNames.count(t[b].text)) {
		model.classPointers[t[b + 2].text] = t[b].text;
	}
}

void
Parser::classDeclaration()
{
	size_t begin = next().pos;
	std::set<std::string> set;
	std::string type, extends;

	while (annotation(set, type, extends)) {
	}
	std::string name = next().text;
	model.classNames.insert(name);
	if (set.count("SERIALIZABLE")) {
		model.serializable.insert(name);
	}
	if (accept(";")) {
		return;
	}
	std::unique_ptr<Class> c(new Class);
	c->name = name;
	c->extends = extends;
	c->kernel = set.count("KERNEL");
	c->native = set.count("NATIVE");
	c->begin = begin;
	c->fromMain = scope.main;
	c->parseOnly = scope.visible.compare(begin, 5, "class") != 0;
	if (accept(":")) {
		accept("public");
		c->superName = next().text;
		auto it = model.classes.find(c->superName);
		if (it == model.classes.end()) {
			error("superclass " + c->superName + " is not declared");
		}
		c->super = it->second.get();
	}
	expect("{");
	while (!is("}")) {
		if (peek().kind == Token::End) {
			error("unterminated class " + name);
		}
		if ((is("public") || is("private") || is("protected")) && is(":", 1)) {
			next();
			next();
			continue;
		}
		if (accept(";")) {
			continue;
		}
		member(*c);
	}
	expect("}");
	c->end = peek().pos + 1;
	expect(";");

	if (!extends.empty()) {
		auto it = model.classes.find(extends);
		if (it == model.classes.end() || it->second->fromMain != scope.main) {
			error("EXTENDS(" + extends + "): the class must be in the same file");
		}
		Class *base = it->second.get();
		for (auto &m : c->methods) {
			m->owner = base;
			base->methods.push_back(std::move(m));
		}
		c->methods.clear();
		model.extensions.push_back(std::move(c));
		return;
	}
	if (model.classes.count(name)) {
		error("class " + name + " is declared twice");
	}
	if (scope.main && !c->parseOnly) {
		model.order.push_back(c.get());
	}
	model.classes[name] = std::move(c);
}

void
Parser::member(Class &c)
{
	std::unique_ptr<Method> m(new Method);
	m->owner = &c;
	m->pos = peek().pos;
	for (;;) {
		if (accept("virtual")) {
			m->isVirtual = true;
		} else if (accept("static")) {
			m->isStatic = true;
		} else {
			break;
		}
	}
	size_t b = scope.at;
	while (!is("(") && !is(";") && !is("}") && peek().kind != Token::End) {
		next();
	}
	if (!is("(") || scope.at < b + 2) {
		error("class " + c.name + ": only methods can be declared");
	}
	m->name = scope.t[scope.at - 1].text;
	m->result = join(scope.t, b, scope.at - 1);
	next();
	if (is("void") && is(")", 1)) {
		next();
	}
	while (!is(")")) {
		m->params.push_back(parameter());
		if (!accept(",") && !is(")")) {
			error("expected ',' or ')' before '" + peek().text + "'");
		}
	}
	next();
	std::string extends;
	while (!is(";")) {
		if (annotation(m->annotations, m->typeAnnotation, extends)) {
			continue;
		}
		if (accept("const")) {
			m->isConst = true;
		} else if (accept("override")) {
			m->isOverride = true;
		} else if (is("=") && is("0", 1)) {
			next();
			next();
			m->isPure = true;
		} else {
			error("unexpected '" + peek().text + "' after " + m->name + "()");
		}
	}
	next();
	// Classified here, while this file's positions are at hand.
	m->base = c.extends.empty() ? overridden(c, *m) : nullptr;
	if (m->isOverride && !m->base) {
		fail(scope.path, scope.text, m->pos, m->name + " overrides nothing");
	}
	if (!m->localOnly()) {
		for (Param &p : m->params) {
			classify(*m, p);
		}
		for (size_t i = 0; i < m->params.size(); i++) {
			for (size_t j = 0; j < m->params.size(); j++) {
				Param &a = m->params[i], &n = m->params[j];
				bool array = a.kind == Kind::ArrayIn || a.kind == Kind::ArrayOut ||
				    a.kind == Kind::ObjectArray;
				if (!array || n.name != a.name + "Count") {
					continue;
				}
				if (n.kind != Kind::Scalar &&
				    !(n.kind == Kind::ScalarOut && a.kind == Kind::ArrayOut)) {
					continue;
				}
				if (n.kind == Kind::ScalarOut) {
					n.kind = Kind::ScalarInOut;
				}
				a.count = (int)j;
				n.countOf = (int)i;
			}
		}
		int targets = 0;
		for (Param &p : m->params) {
			targets += p.target;
		}
		if (targets > 1) {
			fail(scope.path, scope.text, m->pos, m->name + ": more than one TARGET");
		}
		bool replies = false;
		for (Param &p : m->params) {
			replies |= p.kind == Kind::ScalarOut || p.kind == Kind::ScalarInOut ||
			    p.kind == Kind::ArrayOut || p.kind == Kind::ObjectOut;
		}
		if (m->isVoid() && replies) {
			fail(scope.path, scope.text, m->pos,
			    m->name + ": a method without result is one way and returns nothing");
		}
		if (m->result.find('*') != std::string::npos) {
			fail(scope.path, scope.text, m->pos,
			    m->name + ": a remote method cannot return a pointer");
		}
	}
	if (!m->localOnly() && !m->base) {
		for (auto &other : c.methods) {
			if (!other->localOnly() && other->name == m->name) {
				fail(scope.path, scope.text, m->pos,
				    m->name + ": remote methods cannot be overloaded");
			}
		}
	}
	c.methods.push_back(std::move(m));
}

Param
Parser::parameter()
{
	Param p;
	std::set<std::string> set;
	std::string extends;
	std::vector<Token> t;
	size_t pos = peek().pos;

	while (!is(",") && !is(")") && !is("[")) {
		if (peek().kind == Token::End) {
			error("unterminated parameter list");
		}
		if (is("(")) {
			error("write a typedef for this parameter's type");
		}
		if (!annotation(set, p.typeAnnotation, extends)) {
			t.push_back(next());
		}
	}
	if (is("[")) {
		p.bound = balanced();
		while (annotation(set, p.typeAnnotation, extends)) {
		}
		if (!is(",") && !is(")")) {
			error("expected ',' or ')' before '" + peek().text + "'");
		}
	}
	if (t.size() < 2 || t.back().kind != Token::Ident) {
		fail(scope.path, scope.text, pos, "a parameter needs a type and a name");
	}
	p.name = t.back().text;
	p.type = join(t, 0, t.size() - 1);
	p.annotations.assign(set.begin(), set.end());
	p.target = set.count("TARGET");
	return p;
}

void
Parser::classify(Method &m, Param &p)
{
	std::vector<Token> t = tokenize(p.type);
	t.pop_back();
	bool constant = false; // of what the pointer or array holds
	bool constPointer = false;
	int stars = 0;
	std::string base;

	for (const Token &x : t) {
		if (x.text == "const") {
			(stars ? constPointer : constant) = true;
		} else if (x.text == "*") {
			stars++;
		} else if (x.text != "struct") {
			base += (base.empty() ? "" : " ") + x.text;
		}
	}
	auto bad = [&](const std::string &why) {
		fail(scope.path, scope.text, m.pos, m.name + ": parameter " + p.name + ": " + why);
	};
	auto pointer = model.classPointers.find(base);
	if (pointer != model.classPointers.end()) {
		base = pointer->second;
		stars++;
	}
	std::string extent = p.bound;
	auto array = model.arrays.find(base);
	if (array != model.arrays.end() && stars == 0 && extent.empty()) {
		base = array->second.element;
		extent = array->second.bound;
		if (base.find('*') != std::string::npos) {
			bad("an array type of pointers is not supported");
		}
	}
	p.element = base;
	p.extent = extent;
	p.serializable = model.serializable.count(base);
	bool isClass = model.classNames.count(base);

	if (model.blocks.count(base)) {
		if (stars || !extent.empty()) {
			bad("only a block by value is supported");
		}
		p.kind = Kind::Block;
	} else if (base == "mach_port_t") {
		bool make = std::count(p.annotations.begin(), p.annotations.end(), "PORTMAKESEND");
		bool copy = std::count(p.annotations.begin(), p.annotations.end(), "PORTCOPYSEND");
		if (stars || !extent.empty() || make == copy) {
			bad("a port is passed by value, with PORTMAKESEND or PORTCOPYSEND");
		}
		p.kind = Kind::Port;
	} else if (isClass) {
		if (!extent.empty()) {
			if (stars != 1 || !constPointer || p.serializable) {
				bad("only 'C * const name[N]' is supported");
			}
			p.kind = Kind::ObjectArray;
		} else if (stars == 1 || (stars == 2 && !constant && !constPointer)) {
			p.kind = stars == 1 ? Kind::ObjectIn : Kind::ObjectOut;
		} else {
			bad("an object is passed as 'C *' or returned as 'C **'");
		}
	} else if (base == "void" || (base == "char" && extent.empty() && stars)) {
		bad("the size of what it points to is not known");
	} else if (!extent.empty()) {
		if (stars) {
			bad("an array of pointers is not supported");
		}
		p.kind = base == "char" && constant ? Kind::String
		    : constant ? Kind::ArrayIn : Kind::ArrayOut;
	} else if (stars == 0) {
		p.kind = Kind::Scalar;
	} else if (stars == 1) {
		p.kind = constant ? Kind::ScalarIn : Kind::ScalarOut;
	} else {
		bad("not supported in a remote method");
	}
	if (p.target && (p.kind != Kind::ObjectIn || base != "OSAction")) {
		bad("TARGET is for an OSAction");
	}
}

Method *
Parser::overridden(Class &c, const Method &m)
{
	for (Class *s = c.super; s; s = s->super) {
		for (auto &o : s->methods) {
			if (!o->isVirtual || o->name != m.name ||
			    o->params.size() != m.params.size() || o->isConst != m.isConst) {
				continue;
			}
			bool same = true;
			for (size_t i = 0; i < m.params.size(); i++) {
				same = same && o->params[i].type == m.params[i].type &&
				    o->params[i].bound == m.params[i].bound;
			}
			if (same) {
				return o.get();
			}
		}
	}
	return nullptr;
}

void
Parser::finish()
{
	// Two methods must never share a message id.
	std::map<uint64_t, std::string> ids;
	for (auto &c : model.classes) {
		for (auto &m : c.second->methods) {
			if (m->localOnly() || m->base) {
				continue;
			}
			std::string &who = ids[m->id()];
			if (!who.empty()) {
				fprintf(stderr, "iig: %s and %s have the same message id\n",
				    who.c_str(), m->idName().c_str());
				exit(1);
			}
			who = m->idName();
		}
	}
}

} // namespace

bool
Method::has(const std::string &a) const
{
	return annotations.count(a) != 0;
}

const Method *
Method::root() const
{
	const Method *m = this;
	while (m->base) {
		m = m->base;
	}
	return m;
}

bool
Method::returnsStatus() const
{
	return result == "kern_return_t" || result == "IOReturn";
}

std::string
Method::idName() const
{
	const Method *r = root();
	return r->owner->name + "_" + r->name + "_ID";
}

// FNV-1a of "Class::Method"; the top bit is kIORPCMessageIDKernel.
uint64_t
Method::id() const
{
	const Method *r = root();
	uint64_t h = 0xcbf29ce484222325ULL;
	for (char c : r->owner->name + "::" + r->name) {
		h = (h ^ (unsigned char)c) * 0x100000001b3ULL;
	}
	h &= ~(1ULL << 63);
	// Never 0, and never OSObject_Instantiate_ID (class part 1).
	if ((h >> 32) <= 1) {
		h |= 1ULL << 62;
	}
	return r->has("KERNEL") ? h | (1ULL << 63) : h;
}

int
Method::targetParam() const
{
	for (size_t i = 0; i < params.size(); i++) {
		if (params[i].target) {
			return (int)i;
		}
	}
	return -1;
}

std::string
Param::declaration() const
{
	if (kind == Kind::ObjectArray) {
		return element + " ** " + name;
	}
	return type + " " + name + (bound.empty() ? "" : "[" + bound + "]");
}

void
parse(const Options &options, Model &model)
{
	Parser p(options, model);
	p.file(options.def, true);
	p.finish();
}

} // namespace iig
