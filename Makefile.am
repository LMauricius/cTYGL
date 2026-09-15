ACLOCAL_AMFLAGS = -I m4

AM_CPPFLAGS = -I$(srcdir)/libCTYGL/include

lib_LTLIBRARIES = libCTYGL.la

libCTYGL_la_SOURCES = \
	libCTYGL/src/arena.c \
	libCTYGL/src/dict.c \
	libCTYGL/src/document.c \
	libCTYGL/src/io.c \
	libCTYGL/src/number.c \
	libCTYGL/src/parser.c \
	libCTYGL/src/string.c \
	libCTYGL/src/internal.h

libCTYGL_la_LDFLAGS = -version-info 0:0:0 -no-undefined

ctygldir = $(includedir)/CTYGL
ctygl_HEADERS = libCTYGL/include/CTYGL/ctygl.h

pkgconfigdir = $(libdir)/pkgconfig
pkgconfig_DATA = ctygl.pc

check_PROGRAMS = tests/test_parse tests/test_errors
tests_test_parse_SOURCES = tests/test_parse.c
tests_test_parse_LDADD = libCTYGL.la
tests_test_errors_SOURCES = tests/test_errors.c
tests_test_errors_LDADD = libCTYGL.la

TESTS = $(check_PROGRAMS)
AM_TESTS_ENVIRONMENT = srcdir='$(srcdir)'; export srcdir;

EXTRA_DIST = \
	autogen.sh \
	tests/data/users.tygl \
	tests/data/features.tygl
