AC_INIT([libCTYGL], [0.1.0], [https://github.com/LMauricius/cTYGL/issues])
AC_CONFIG_SRCDIR([libCTYGL/src/parser.c])
AC_CONFIG_AUX_DIR([build-aux])
AC_CONFIG_MACRO_DIR([m4])
AC_CONFIG_HEADERS([config.h])
AM_INIT_AUTOMAKE([1.14 foreign subdir-objects -Wall])
AM_SILENT_RULES([yes])

AC_PROG_CC
AM_PROG_AR
AC_PROG_CC_C99
LT_INIT

AC_CHECK_HEADERS([unistd.h fcntl.h sys/stat.h])
AC_CHECK_FUNCS([open fstat read])

AC_CONFIG_FILES([Makefile ctygl.pc])
AC_OUTPUT
