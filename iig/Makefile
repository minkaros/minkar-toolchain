CXX := ${HOST_CXX}
SRCS = main.cpp parse.cpp emit.cpp
OBJS = main.o parse.o emit.o
CXXFLAGS += -std=gnu++17 -Wall -Wextra

all: ${TOOLS}/iig

${OBJS}: iig.h

${TOOLS}/iig: ${OBJS}
	mkdir -p ${TOOLS}
	${CXX} -o ${.TARGET} ${OBJS}

# With XNU set to a Darwin 25 xnu source tree, its interfaces are tested too.
check: ${TOOLS}/iig
	IIG=${TOOLS}/iig CXX="${CXX}" XNU="${XNU}" sh ${.CURDIR}/tests/check.sh

.PHONY: check
