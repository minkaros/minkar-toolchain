%{
/*
 * SPDX-License-Identifier: BSD-2-Clause
 * Copyright (c) 2026 The Minkar contributors
 * Part of Minkar.
 *
 * migcom's scanner, written for Minkar in a clean room from what the rest
 * of mig asks of it (parser.y's tokens and the Look*() calls of lexxer.h,
 * error.c's lineno and yyinname, type.c's use of the symbolic types) and
 * from the published descriptions of the MIG language. Its input is the
 * C preprocessor's output: "# <line> "<file>"" lines say where the text
 * that follows comes from.
 *
 * Keywords, symbolic types and IPC flags are recognized whatever their
 * case. The parser switches the scanner into one of three states just
 * before the token that needs it, and the scanner goes back to the
 * normal state after that token:
 * LookString	a word of letters, digits and _ . - $ / (the value of
 *		MsgOption, WaitTime, SendTime, ConsumeOnSendError)
 * LookFileName	a file name with its "" or <> (the import statements)
 * LookQString	a quoted string, with its quotes (RCSId)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <mach/message.h>

#include "strdefs.h"
#include "type.h"
#include "statement.h"
#include "routine.h"
#include "global.h"
#include "error.h"
#include "lexxer.h"
#include "y.tab.h"

/*
 * After a "# <line>" directive, the line the scanner is on plus one:
 * error.c prints lineno - 1. Text with no directive starts at 0.
 */
int lineno = 0;

static int keyword(const char *word);
static void cpp_line(const char *text);
%}

%option noyywrap nounput noinput never-interactive

%x String FileName QString

ID	[A-Za-z_][A-Za-z0-9_]*
WS	[ \t\f\r\v]

%%

<INITIAL,String,FileName,QString>^{WS}*#.*\n	{ cpp_line(yytext); }
<INITIAL,String,FileName,QString>\n		{ lineno++; }
<INITIAL,String,FileName,QString>{WS}+		;

<String>[-A-Za-z0-9_.$/]+	{
			BEGIN(INITIAL);
			yylval.string = strmake(yytext);
			return syString;
		}
<FileName>\"[^"\n]*\"|<[^>\n]*>	{
			BEGIN(INITIAL);
			yylval.string = strmake(yytext);
			return syFileName;
		}
<QString>\"[^"\n]*\"	{
			BEGIN(INITIAL);
			yylval.string = strmake(yytext);
			return syQString;
		}
<String,FileName,QString>.	{
			/* Not what the parser waited for: scan it as usual. */
			BEGIN(INITIAL);
			yyless(0);
		}

[0-9]+			{ yylval.number = (u_int)strtoul(yytext, NULL, 10); return syNumber; }
{ID}			{ return keyword(yytext); }

":"	{ return syColon; }
";"	{ return sySemi; }
","	{ return syComma; }
"+"	{ return syPlus; }
"-"	{ return syMinus; }
"*"	{ return syStar; }
"/"	{ return syDiv; }
"("	{ return syLParen; }
")"	{ return syRParen; }
"="	{ return syEqual; }
"^"	{ return syCaret; }
"~"	{ return syTilde; }
"<"	{ return syLAngle; }
">"	{ return syRAngle; }
"["	{ return syLBrack; }
"]"	{ return syRBrack; }
"|"	{ return syBar; }
.	{ return syError; }

%%

static const struct {
	const char *name;
	int token;
} keywords[] = {
	{ "routine",		syRoutine },
	{ "simpleroutine",	sySimpleRoutine },
	{ "skip",		sySkip },
	{ "subsystem",		sySubsystem },
	{ "kerneluser",		syKernelUser },
	{ "kernelserver",	syKernelServer },
	{ "msgoption",		syMsgOption },
	{ "usespecialreplyport", syUseSpecialReplyPort },
	{ "consumeonsenderror",	syConsumeOnSendError },
	{ "msgseqno",		syMsgSeqno },
	{ "waittime",		syWaitTime },
	{ "sendtime",		sySendTime },
	{ "nowaittime",		syNoWaitTime },
	{ "nosendtime",		syNoSendTime },
	{ "error",		syErrorProc },
	{ "serverprefix",	syServerPrefix },
	{ "userprefix",		syUserPrefix },
	{ "serverdemux",	syServerDemux },
	{ "rcsid",		syRCSId },
	{ "import",		syImport },
	{ "uimport",		syUImport },
	{ "simport",		sySImport },
	{ "iimport",		syIImport },
	{ "dimport",		syDImport },
	{ "in",			syIn },
	{ "out",		syOut },
	{ "inout",		syInOut },
	{ "userimpl",		syUserImpl },
	{ "serverimpl",		syServerImpl },
	{ "requestport",	syRequestPort },
	{ "replyport",		syReplyPort },
	{ "sreplyport",		sySReplyPort },
	{ "ureplyport",		syUReplyPort },
	{ "type",		syType },
	{ "array",		syArray },
	{ "struct",		syStruct },
	{ "of",			syOf },
	{ "intran",		syInTran },
	{ "outtran",		syOutTran },
	{ "destructor",		syDestructor },
	{ "ctype",		syCType },
	{ "cusertype",		syCUserType },
	{ "usertypelimit",	syUserTypeLimit },
	{ "onstacklimit",	syOnStackLimit },
	{ "cservertype",	syCServerType },
	{ "pointerto",		syPointerTo },
	{ "pointertoifnot",	syPointerToIfNot },
	{ "valueof",		syValueOf },
	{ "c_string",		syCString },
	{ "sectoken",		sySecToken },
	{ "usersectoken",	syUserSecToken },
	{ "serversectoken",	syServerSecToken },
	{ "audittoken",		syAuditToken },
	{ "useraudittoken",	syUserAuditToken },
	{ "serveraudittoken",	syServerAuditToken },
	{ "servercontexttoken",	syServerContextToken },
};

static const struct {
	const char *name;
	ipc_flags_t flag;
} ipc_flags[] = {
	{ "physicalcopy",	flPhysicalCopy },
	{ "overwrite",		flOverwrite },
	{ "dealloc",		flDealloc },
	{ "notdealloc",		flNotDealloc },
	{ "samecount",		flSameCount },
	{ "countinout",		flCountInOut },
	{ "retcode",		flRetCode },
	{ "auto",		flAuto },
	{ "const",		flConst },
};

/*
 * The message types a type may be declared as: the value sent, the value
 * received (a port right sent with COPY_SEND or MAKE_SEND arrives as a
 * send right, and so on), and the size in bits of one element. A
 * PORT_RECEIVE, PORT_SEND or PORT_SEND_ONCE type is sent with whichever
 * disposition the caller gives, so it is polymorphic when sent. type.c
 * prints the values as numbers; polymorphic is printed as its
 * definition.
 */
#define T(n)	MACH_MSG_TYPE_##n
static const struct {
	const char *name;
	u_int innumber;
	u_int outnumber;
	u_int size;
} symtypes[] = {
	{ "MACH_MSG_TYPE_UNSTRUCTURED",	T(UNSTRUCTURED),	T(UNSTRUCTURED),	0 },
	{ "MACH_MSG_TYPE_BIT",		T(BIT),			T(BIT),			1 },
	{ "MACH_MSG_TYPE_BOOLEAN",	T(BOOLEAN),		T(BOOLEAN),		32 },
	{ "MACH_MSG_TYPE_INTEGER_8",	T(INTEGER_8),		T(INTEGER_8),		8 },
	{ "MACH_MSG_TYPE_INTEGER_16",	T(INTEGER_16),		T(INTEGER_16),		16 },
	{ "MACH_MSG_TYPE_INTEGER_32",	T(INTEGER_32),		T(INTEGER_32),		32 },
	{ "MACH_MSG_TYPE_INTEGER_64",	T(INTEGER_64),		T(INTEGER_64),		64 },
	{ "MACH_MSG_TYPE_CHAR",		T(CHAR),		T(CHAR),		8 },
	{ "MACH_MSG_TYPE_BYTE",		T(BYTE),		T(BYTE),		8 },
	{ "MACH_MSG_TYPE_REAL_32",	T(REAL_32),		T(REAL_32),		32 },
	{ "MACH_MSG_TYPE_REAL_64",	T(REAL_64),		T(REAL_64),		64 },
	{ "MACH_MSG_TYPE_MOVE_RECEIVE",	T(MOVE_RECEIVE),	T(PORT_RECEIVE),	32 },
	{ "MACH_MSG_TYPE_MOVE_SEND",	T(MOVE_SEND),		T(PORT_SEND),		32 },
	{ "MACH_MSG_TYPE_MOVE_SEND_ONCE", T(MOVE_SEND_ONCE),	T(PORT_SEND_ONCE),	32 },
	{ "MACH_MSG_TYPE_COPY_SEND",	T(COPY_SEND),		T(PORT_SEND),		32 },
	{ "MACH_MSG_TYPE_MAKE_SEND",	T(MAKE_SEND),		T(PORT_SEND),		32 },
	{ "MACH_MSG_TYPE_MAKE_SEND_ONCE", T(MAKE_SEND_ONCE),	T(PORT_SEND_ONCE),	32 },
	{ "MACH_MSG_TYPE_PORT_NAME",	T(PORT_NAME),		T(PORT_NAME),		32 },
	{ "MACH_MSG_TYPE_PORT_RECEIVE",	T(POLYMORPHIC),		T(PORT_RECEIVE),	32 },
	{ "MACH_MSG_TYPE_PORT_SEND",	T(POLYMORPHIC),		T(PORT_SEND),		32 },
	{ "MACH_MSG_TYPE_PORT_SEND_ONCE", T(POLYMORPHIC),	T(PORT_SEND_ONCE),	32 },
	{ "MACH_MSG_TYPE_POLYMORPHIC",	T(POLYMORPHIC),		T(POLYMORPHIC),		32 },
};
#undef T

#define STRINGIFY(x)	#x
#define EXPANDED(x)	STRINGIFY(x)

static string_t
name_string(u_int number)
{
	if (number == MACH_MSG_TYPE_POLYMORPHIC)
		return strmake(EXPANDED(MACH_MSG_TYPE_POLYMORPHIC));
	return strNULL;
}

static int
keyword(const char *word)
{
	size_t i;

	for (i = 0; i < sizeof(keywords) / sizeof(keywords[0]); i++)
		if (strcasecmp(word, keywords[i].name) == 0)
			return keywords[i].token;
	for (i = 0; i < sizeof(ipc_flags) / sizeof(ipc_flags[0]); i++)
		if (strcasecmp(word, ipc_flags[i].name) == 0) {
			yylval.flag = ipc_flags[i].flag;
			return syIPCFlag;
		}
	/* The MACH_MSG_TYPE_ names are matched as written, polymorphic is not. */
	if (strcasecmp(word, "polymorphic") == 0)
		word = "MACH_MSG_TYPE_POLYMORPHIC";
	for (i = 0; i < sizeof(symtypes) / sizeof(symtypes[0]); i++)
		if (strcmp(word, symtypes[i].name) == 0) {
			yylval.symtype.innumber = symtypes[i].innumber;
			yylval.symtype.instr = name_string(symtypes[i].innumber);
			yylval.symtype.outnumber = symtypes[i].outnumber;
			yylval.symtype.outstr = name_string(symtypes[i].outnumber);
			yylval.symtype.size = symtypes[i].size;
			return sySymbolicType;
		}
	yylval.identifier = strmake(yytext);
	return syIdentifier;
}

/*
 * "# 12 "file.defs" 2": the next line is line 12 of file.defs. #pragma is
 * skipped; any other directive is an error.
 */
static void
cpp_line(const char *text)
{
	const char *p = text, *q;
	char *end;
	long n;

	while (*p == ' ' || *p == '\t' || *p == '\f' || *p == '\r' ||
	    *p == '\v')
		p++;
	p++;			/* the '#' */
	while (*p == ' ' || *p == '\t')
		p++;
	n = strtol(p, &end, 10);
	if (end == p) {
		if (strncmp(p, "pragma", 6) != 0)
			error("illegal # directive");
		lineno++;
		return;
	}
	lineno = (int)n + 1;
	for (p = end; *p == ' ' || *p == '\t'; p++)
		;
	if (*p == '"' && (q = strchr(p + 1, '"')) != NULL) {
		size_t len = (size_t)(q - p - 1);
		char *name = malloc(len + 1);

		if (name != NULL) {
			memcpy(name, p + 1, len);
			name[len] = '\0';
			yyinname = strmake(name);
			free(name);
		}
	}
}

void
LookNormal(void)
{
	BEGIN(INITIAL);
}

void
LookString(void)
{
	BEGIN(String);
}

void
LookFileName(void)
{
	BEGIN(FileName);
}

void
LookQString(void)
{
	BEGIN(QString);
}
