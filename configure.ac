AC_PREREQ([2.69])
AC_INIT([ditty],
        m4_esyscmd_s([cat version 2>/dev/null || echo "0.0.0-unknown"]),
        [https://codeberg.org/thomasc/ditty/issues])
AC_CONFIG_SRCDIR([src/lisp.c])
AC_CONFIG_HEADERS([config.h])
AC_CONFIG_AUX_DIR([build-aux])
AC_CONFIG_MACRO_DIR([m4])

AM_INIT_AUTOMAKE([1.14 foreign subdir-objects -Wall -Werror])
AM_SILENT_RULES([yes])

AC_CANONICAL_HOST

dnl Detect target platform
case "$host_os" in
  mingw*|msys*) host_windows=yes ;;
  *)            host_windows=no ;;
esac
AM_CONDITIONAL([HOST_WINDOWS], [test "x$host_windows" = "xyes"])

dnl Recompute the version at configure time so a rebuild after new commits
dnl picks up the current version without needing to re-run autoreconf. Falls
dnl back to PACKAGE_VERSION (set at autoreconf time via m4_esyscmd_s above)
dnl for tarball builds where build-aux/git-version.sh has nothing to read.
DITTY_VERSION=`"$srcdir/build-aux/git-version.sh" "$srcdir" 2>/dev/null`
AS_IF([test -z "$DITTY_VERSION"],
      [DITTY_VERSION="$PACKAGE_VERSION"])
AC_SUBST([DITTY_VERSION])
AC_MSG_NOTICE([ditty version: $DITTY_VERSION])

dnl Derive the automake VERSION (and thus the dist tarball name and the
dnl PACKAGE_VERSION/VERSION macros in config.h) from the version recomputed
dnl above, not the one baked into configure by autoreconf.  Without this,
dnl `make dist` after a tag still names the tarball with the autoreconf-time
dnl version, so shipping a new release requires re-running autogen.sh.
PACKAGE_VERSION="$DITTY_VERSION"
VERSION="$DITTY_VERSION"

# Checks for programs
# Save CFLAGS before AC_PROG_CC so we can detect whether the user
# set them or whether AC_PROG_CC applied its default (-g -O2).
user_cflags="$CFLAGS"
AC_PROG_CC
AC_PROG_RANLIB
AM_PROG_AR

# Build mode selection (--enable-release > --enable-debug > default ASan)
AC_ARG_ENABLE([debug],
  [AS_HELP_STRING([--enable-debug],
    [unsanitized debug build (-O0 -g3, no ASan)])],
  [enable_debug=$enableval],
  [enable_debug=no])

AC_ARG_ENABLE([release],
  [AS_HELP_STRING([--enable-release],
    [optimized release build (-O3 -DNDEBUG)])],
  [enable_release=$enableval],
  [enable_release=no])

if test "x$enable_release" = "xyes"; then
  CFLAGS="-O3 -DNDEBUG"
  AC_MSG_NOTICE([Release mode: CFLAGS set to -O3 -DNDEBUG])
elif test "x$enable_debug" = "xyes"; then
  CFLAGS="-O0 -g3"
  AC_MSG_NOTICE([Debug mode: CFLAGS set to -O0 -g3])
elif test "x$user_cflags" = "x"; then
  dnl ASan/UBSan is not available on Windows/MinGW. Fall back to
  dnl unsanitized debug when building natively on Windows (MinGW
  dnl does not ship libasan/libubsan).
  if test "x$host_windows" = "xyes"; then
    CFLAGS="-O1 -g3 -fno-omit-frame-pointer -fno-common"
    AC_MSG_NOTICE([Debug mode (no ASan on Windows): CFLAGS=$CFLAGS])
  else
    CFLAGS="-O1 -g3 -fno-omit-frame-pointer -fno-common -fsanitize=address,undefined,float-cast-overflow -fno-sanitize-recover=undefined,float-cast-overflow"
    LDFLAGS="-fsanitize=address,undefined $LDFLAGS"
    AC_MSG_NOTICE([ASan+UBSan mode (default): CFLAGS=$CFLAGS])
  fi
fi

# Check for pkg-config
PKG_PROG_PKG_CONFIG

# Check for required libraries via pkg-config
PKG_CHECK_MODULES([GC], [bdw-gc], [],
    [AC_MSG_ERROR([Boehm GC (bdw-gc) is required. Install with: apt install libgc-dev (Debian/Ubuntu), dnf install gc-devel (Fedora), or brew install bdw-gc (macOS)])])

PKG_CHECK_MODULES([PCRE2], [libpcre2-8], [],
    [AC_MSG_ERROR([PCRE2 is required. Install with: apt install libpcre2-dev (Debian/Ubuntu), dnf install pcre2-devel (Fedora), or brew install pcre2 (macOS)])])

dnl ------------------------------------------------------------------
dnl TLS backend: mbedTLS on every platform (one code path).
dnl
dnl mbedTLS is optional so the HTTP stack still builds as plain HTTP
dnl when it is absent: --with-tls=mbedtls makes it required,
dnl --with-tls=none disables HTTPS; the default tries mbedTLS and
dnl falls back to plain HTTP with a warning.
dnl ------------------------------------------------------------------
AC_ARG_WITH([tls],
  [AS_HELP_STRING([--with-tls=BACKEND],
    [TLS backend for HTTPS: mbedtls or none (default: mbedtls when found)])],
  [with_tls=$withval],
  [with_tls=auto])

tls_backend=none
TLS_LIBS=""
TLS_CFLAGS=""
if test "x$host_windows" = "xyes"; then
  TLS_LIBS="-lws2_32"
fi
if test "x$with_tls" != "xnone"; then
  PKG_CHECK_MODULES([MBEDTLS], [mbedtls >= 2.28 mbedx509 mbedcrypto],
    [tls_backend=mbedtls
     AC_DEFINE([DITTY_TLS_MBEDTLS], [1], [TLS backend: mbedTLS])
     TLS_LIBS="$MBEDTLS_LIBS $TLS_LIBS"
     TLS_CFLAGS="$MBEDTLS_CFLAGS"
     if test "x$host_windows" = "xyes"; then
       TLS_LIBS="$TLS_LIBS -lcrypt32"
     fi
     AC_MSG_NOTICE([TLS backend: mbedTLS])],
    [AS_IF([test "x$with_tls" = "xmbedtls"],
       [AC_MSG_ERROR([--with-tls=mbedtls requested but mbedTLS >= 2.28 not found])],
       [AC_MSG_WARN([mbedTLS not found — HTTPS disabled, plain HTTP only])])])
fi
if test "x$tls_backend" = "xnone" && test "x$with_tls" = "xnone"; then
  AC_MSG_NOTICE([TLS disabled (--with-tls=none): plain HTTP only])
fi
AC_SUBST([TLS_LIBS])
AC_SUBST([TLS_CFLAGS])
AM_CONDITIONAL([TLS_MBEDTLS], [test "x$tls_backend" = "xmbedtls"])
AM_CONDITIONAL([TLS_NONE], [test "x$tls_backend" = "xnone"])

# nacre is optional (enables TUI REPL when available).
# The floor here and CI's checkout tag move together: this is the release the
# REPL is built and tested against. The name floor is 0.12.0 - the first
# release carrying the nacre name, installing nacre.pc and include/nacre/,
# while every earlier tag still installs boba.pc and include/boba/; pkg-config
# matches the module by name, so a boba-era install cannot satisfy this check
# no matter how high its version number is. Above that, the version pins the
# API the REPL drives (post-reset textinput surface - TuiTextInputGeometry,
# TuiTextInputConfig.wrap, opaque model - with TUI_MSG_WINDOW_SIZE routed to
# it and the history ring read back through tui_textinput_history_count/_entry).
PKG_CHECK_MODULES([NACRE], [nacre >= 0.14.1],
    [have_nacre=yes],
    [have_nacre=no])
AM_CONDITIONAL([HAVE_NACRE], [test "x$have_nacre" = "xyes"])
if test "x$have_nacre" = "xyes"; then
    AC_DEFINE([HAVE_NACRE], [1], [Define if nacre TUI library is available])
    NACRE_VERSION_STRING=$($PKG_CONFIG --modversion nacre)
    AC_DEFINE_UNQUOTED([NACRE_VERSION], ["$NACRE_VERSION_STRING"], [nacre library version])
fi

# Check for Windows resource compiler (windres) — used to embed icons
# and version metadata into the .exe on MinGW/MSYS2 builds.
if test "x$host_windows" = "xyes"; then
  AC_CHECK_TOOL([WINDRES], [windres], [no])
  if test "x$WINDRES" = "xno"; then
    AC_MSG_WARN([windres not found — .exe will not have an embedded icon])
  fi
fi
AM_CONDITIONAL([HAVE_WINDRES], [test "x$host_windows" = "xyes" && test "x$WINDRES" != "xno"])

# Record the C compiler version for --version output
BUILD_CC_VERSION=$($CC --version 2>/dev/null | head -1 || echo "$CC")
AC_DEFINE_UNQUOTED([BUILD_CC], ["$BUILD_CC_VERSION"], [C compiler version string])

# Check for math library (not needed on Windows — math is in the CRT)
# libditty is a static archive, so every consumer links libm itself. Record
# what AC_SEARCH_LIBS found ("none required" means it lives in libc) and
# export it through ditty.pc.
MATH_LIBS=""
if test "x$host_windows" != "xyes"; then
  AC_SEARCH_LIBS([floor], [m],
      [case "$ac_cv_search_floor" in
         "none required") MATH_LIBS="" ;;
         *) MATH_LIBS="$ac_cv_search_floor" ;;
       esac],
      [AC_MSG_ERROR([Math library not found])])
fi
AC_SUBST([MATH_LIBS])

# Checks for header files
AC_CHECK_HEADERS([stdlib.h string.h unistd.h termios.h sys/ioctl.h sys/socket.h netdb.h netinet/in.h fcntl.h sys/select.h])

# Checks for typedefs, structures, and compiler characteristics
AC_TYPE_SIZE_T


AC_CONFIG_FILES([
    Makefile
    include/Makefile
    src/Makefile
    flare/Makefile
    cli/Makefile
    emacs/Makefile
    tests/Makefile
    ditty.pc
    ditty.desktop
])

AC_OUTPUT
