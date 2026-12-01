/*
 * SPDX-License-Identifier: BSD-2-Clause
 * Copyright (c) 2026 The Minkar contributors
 * Part of Minkar.
 */

#include "iig.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

using namespace iig;

static void
usage()
{
	fprintf(stderr,
	    "usage: iig --def X.iig --header X.h --impl X.iig.cpp\n"
	    "           [--framework-name NAME] [-- compiler flags]\n");
	exit(64);
}

static void
write(const std::string &path, const std::string &text)
{
	std::ofstream out(path, std::ios::binary | std::ios::trunc);
	out << text;
	out.close();
	if (!out) {
		fprintf(stderr, "iig: %s: %s\n", path.c_str(), strerror(errno));
		exit(1);
	}
}

int
main(int argc, char **argv)
{
	Options o;
	int i = 1;

	for (; i < argc; i++) {
		std::string a = argv[i];
		std::string *value = nullptr;

		if (a == "--") {
			i++;
			break;
		}
		if (a == "--def") {
			value = &o.def;
		} else if (a == "--header") {
			value = &o.header;
		} else if (a == "--impl") {
			value = &o.impl;
		} else if (a == "--framework-name") {
			value = &o.framework;
		} else {
			// OTHER_IIG_FLAGS of xnu's makefile: nothing defined for them.
			fprintf(stderr, "iig: warning: option %s ignored\n", a.c_str());
			continue;
		}
		if (++i >= argc) {
			usage();
		}
		*value = argv[i];
	}
	// The compiler's flags: only -I and -D matter here.
	for (; i < argc; i++) {
		std::string a = argv[i];
		for (const char *flag : {"-I", "-D"}) {
			if (a.compare(0, 2, flag) != 0) {
				continue;
			}
			std::string v = a.substr(2);
			if (v.empty() && i + 1 < argc) {
				v = argv[++i];
			}
			if (flag[1] == 'I') {
				o.includeDirs.push_back(v);
			} else {
				size_t eq = v.find('=');
				o.defines[v.substr(0, eq)] =
				    eq == std::string::npos ? "1" : v.substr(eq + 1);
			}
			break;
		}
	}
	if (o.def.empty() || o.header.empty() || o.impl.empty()) {
		usage();
	}

	Model model;
	parse(o, model);
	write(o.header, emitHeader(o, model));
	write(o.impl, emitImplementation(o, model));
	return 0;
}
