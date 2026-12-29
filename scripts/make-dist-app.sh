#!/bin/bash
# make-dist-app.sh — assemble a portable macOS .app bundle of ditty.
#
# Produces a ZIP containing a .app bundle that runs without Homebrew installed.
# Layout inside the ZIP:
#
#   ditty-<version>-macos-<arch>/
#     Ditty.app/
#       Contents/
#         Info.plist
#         PkgInfo
#         MacOS/
#           ditty          — wrapper script (sets DITTY_LISP_PATH, then runs real)
#           ditty.real     — REPL executable
#           flare          — syntax highlighter
#         Frameworks/
#           *.dylib        — all runtime dylib dependencies
#         Resources/
#           share/ditty/lisp/lisp-fmt.lisp
#           share/ditty/lisp/terminal.lisp
#           share/emacs/site-lisp/ditty-mode.el
#           share/icons/hicolor/scalable/apps/ditty.svg
#           ditty.icns
#     README-PORTABLE.txt
#
# Usage (invoked from the top-level Makefile):
#   make dist-app
#
# Or directly:
#   scripts/make-dist-app.sh [BUILD_DIR] [SRC_DIR]
#
# BUILD_DIR defaults to "build", SRC_DIR defaults to the repo root.
# The resulting file is ditty-<version>-macos-<arch>.zip.

set -eu

# Resolve paths
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
SRC_DIR="${2:-$(cd "$SCRIPT_DIR/.." && pwd)}"
BUILD_DIR="${1:-$SRC_DIR/build}"

# Get version from the same script configure uses
VERSION="$("$SRC_DIR/build-aux/git-version.sh" "$SRC_DIR" 2>/dev/null || echo "0.0.0-unknown")"

# --- Binaries ---------------------------------------------------------------
# libtool wraps the real binary in .libs/ — use that if it exists.
REAL_DITTY="$BUILD_DIR/cli/ditty"
if [ -f "$BUILD_DIR/cli/.libs/ditty" ]; then
	REAL_DITTY="$BUILD_DIR/cli/.libs/ditty"
fi

REAL_FLARE="$BUILD_DIR/flare/flare"
if [ -f "$BUILD_DIR/flare/.libs/flare" ]; then
	REAL_FLARE="$BUILD_DIR/flare/.libs/flare"
fi

# Detect target architecture from the built binary
ARCH=$(file "$REAL_DITTY" 2>/dev/null | grep -oq 'arm64\|aarch64' && echo "arm64" || echo "x86_64")
PKG_NAME="ditty-${VERSION}-macos-${ARCH}"
STAGE_DIR="$SRC_DIR/$PKG_NAME"
APP_DIR="$STAGE_DIR/Ditty.app"
ZIP_FILE="$SRC_DIR/${PKG_NAME}.zip"

echo "==> Packaging ditty $VERSION (macOS $ARCH)"

# Fresh staging directory
rm -rf "$STAGE_DIR"
mkdir -p "$APP_DIR/Contents/MacOS" \
	"$APP_DIR/Contents/Frameworks" \
	"$APP_DIR/Contents/Resources/share/ditty/lisp" \
	"$APP_DIR/Contents/Resources/share/emacs/site-lisp" \
	"$APP_DIR/Contents/Resources/share/icons/hicolor/scalable/apps"

# --- Binaries ---------------------------------------------------------------
echo "==> Copying ditty (from $REAL_DITTY)"
cp "$REAL_DITTY" "$APP_DIR/Contents/MacOS/ditty.real"

echo "==> Copying flare (from $REAL_FLARE)"
cp "$REAL_FLARE" "$APP_DIR/Contents/MacOS/flare"

# --- Bundle dylibs ---------------------------------------------------------
echo "==> Bundling dylibs"
DYLIB_DIR="$APP_DIR/Contents/Frameworks"

# Read load commands rather than splitting otool -L output on spaces.
# LC_ID_DYLIB is the library's own name, not a dependency to bundle.
macho_dependencies() {
	local commands
	commands=$(otool -l "$1") || return 1
	printf '%s\n' "$commands" | awk '
		$1 == "cmd" {
			dependency = ($2 ~ /^LC_(LOAD|LOAD_WEAK|REEXPORT|LOAD_UPWARD|LAZY_LOAD)_DYLIB$/)
		}
		dependency && $1 == "name" {
			sub(/^[[:space:]]*name /, "")
			sub(/ \(offset [0-9]+\)$/, "")
			print
			dependency = 0
		}'
}

# Resolve a relative install name the way dyld would: next to the
# referrer (a shared formula installs its libraries side by side), then
# through the referrer's LC_RPATHs, then the usual Homebrew prefixes.
# Prints the resolved path, or nothing when it stays unresolved.
resolve_dependency() {
	local dep="$1" referrer="$2" name dir candidate
	name="${dep##*/}"

	{
		if [ -n "$referrer" ]; then
			dirname "$referrer"
		fi
		if [ -n "$referrer" ] && [ -f "$referrer" ]; then
			otool -l "$referrer" | awk '
				$1 == "cmd" { rpath = ($2 == "LC_RPATH") }
				rpath && $1 == "path" {
					sub(/^[[:space:]]*path /, "")
					sub(/ \(offset [0-9]+\)$/, "")
					print
					rpath = 0
				}'
		fi
		printf '%s\n' "${HOMEBREW_PREFIX:-}/lib" /opt/homebrew/lib /usr/local/lib
	} | while IFS= read -r dir; do
		[ -n "$dir" ] || continue
		case "$dir" in
		"@loader_path"*) dir="$(dirname "$referrer")/${dir#@loader_path}" ;;
		esac
		candidate="$dir/$name"
		if [ -f "$candidate" ]; then
			printf '%s\n' "$candidate"
			break
		fi
	done
}

bundle_dylib() {
	local lib_path="$1" referrer="${2:-}"
	local base deps dep resolved
	case "$lib_path" in
	/usr/lib/* | /System/Library/*) return ;;
	/*) ;;
	*)
		resolved="$(resolve_dependency "$lib_path" "$referrer")"
		if [ -z "$resolved" ]; then
			echo "ERROR: Cannot bundle unresolved dependency: $lib_path" >&2
			exit 1
		fi
		echo "  resolving: $lib_path -> $resolved"
		lib_path="$resolved"
		;;
	esac
	if [ ! -f "$lib_path" ]; then
		echo "ERROR: Dependency not found: $lib_path" >&2
		exit 1
	fi
	base="$(basename "$lib_path")"

	# Copies remain unmodified until the full dependency graph is collected.
	if [ -f "$DYLIB_DIR/$base" ]; then
		if ! cmp -s "$lib_path" "$DYLIB_DIR/$base"; then
			echo "ERROR: Different dependencies share the name $base: $lib_path" >&2
			exit 1
		fi
		return
	fi

	echo "  bundling: $base"
	cp "$lib_path" "$DYLIB_DIR/$base"
	chmod 755 "$DYLIB_DIR/$base"

	# Recurse into the dylib's own dependencies
	deps=$(macho_dependencies "$lib_path")
	while IFS= read -r dep; do
		[ -n "$dep" ] || continue
		bundle_dylib "$dep" "$lib_path"
	done <<EOF
$deps
EOF
}

# Process the main binaries' dependencies
for bin in "$REAL_DITTY" "$REAL_FLARE"; do
	deps=$(macho_dependencies "$bin")
	while IFS= read -r dep; do
		[ -n "$dep" ] || continue
		bundle_dylib "$dep" "$bin"
	done <<EOF
$deps
EOF
done

# install_name_tool warns whenever it edits a signed Mach-O. Homebrew ships
# signed dylibs, and the bundle is ad-hoc signed again after relocation, so
# drop the build-host signature before editing to keep CI output clean.
drop_signature() {
	local binary="$1"
	codesign --remove-signature "$binary" 2>/dev/null || true
}

# Bind every non-system edge to this bundle, including transitive edges.
# Explicit loader paths cannot accidentally prefer an installed Homebrew lib.
relocate_macho() {
	local binary="$1" relative_dir="$2"
	local deps dep commands rpaths rpath
	drop_signature "$binary"
	deps=$(macho_dependencies "$binary")
	while IFS= read -r dep; do
		case "$dep" in
		"" | /usr/lib/* | /System/Library/*) continue ;;
		esac
		install_name_tool -change "$dep" "$relative_dir/$(basename "$dep")" "$binary"
	done <<EOF
$deps
EOF
	commands=$(otool -l "$binary")
	rpaths=$(printf '%s\n' "$commands" | awk '
		$1 == "cmd" { rpath = ($2 == "LC_RPATH") }
		rpath && $1 == "path" {
			sub(/^[[:space:]]*path /, "")
			sub(/ \(offset [0-9]+\)$/, "")
			print
			rpath = 0
		}')
	while IFS= read -r rpath; do
		[ -n "$rpath" ] || continue
		install_name_tool -delete_rpath "$rpath" "$binary"
	done <<EOF
$rpaths
EOF
}

for dylib in "$DYLIB_DIR"/*; do
	[ -f "$dylib" ] || continue
	relocate_macho "$dylib" '@loader_path'
	install_name_tool -id "@rpath/$(basename "$dylib")" "$dylib"
done
relocate_macho "$APP_DIR/Contents/MacOS/ditty.real" '@loader_path/../Frameworks'
relocate_macho "$APP_DIR/Contents/MacOS/flare" '@loader_path/../Frameworks'

# --- Data files ------------------------------------------------------------
echo "==> Copying data files (lisp, emacs, icons)"
if [ -f "$SRC_DIR/lisp/lisp-fmt.lisp" ]; then
	cp "$SRC_DIR/lisp/lisp-fmt.lisp" \
		"$APP_DIR/Contents/Resources/share/ditty/lisp/lisp-fmt.lisp"
fi
if [ -f "$SRC_DIR/lisp/fmt.lisp" ]; then
	cp "$SRC_DIR/lisp/fmt.lisp" \
		"$APP_DIR/Contents/Resources/share/ditty/lisp/fmt.lisp"
fi
if [ -f "$SRC_DIR/lisp/terminal.lisp" ]; then
	cp "$SRC_DIR/lisp/terminal.lisp" \
		"$APP_DIR/Contents/Resources/share/ditty/lisp/terminal.lisp"
fi
if [ -f "$SRC_DIR/emacs/ditty-mode.el" ]; then
	cp "$SRC_DIR/emacs/ditty-mode.el" \
		"$APP_DIR/Contents/Resources/share/emacs/site-lisp/ditty-mode.el"
fi
if [ -f "$SRC_DIR/icons/hicolor/scalable/apps/ditty.svg" ]; then
	cp "$SRC_DIR/icons/hicolor/scalable/apps/ditty.svg" \
		"$APP_DIR/Contents/Resources/share/icons/hicolor/scalable/apps/ditty.svg"
fi

# --- Info.plist ------------------------------------------------------------
echo "==> Writing Info.plist"
cat >"$APP_DIR/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleName</key>
    <string>Ditty</string>
    <key>CFBundleDisplayName</key>
    <string>Ditty</string>
    <key>CFBundleIdentifier</key>
    <string>so.chestso.ditty</string>
    <key>CFBundleVersion</key>
    <string>${VERSION}</string>
    <key>CFBundleShortVersionString</key>
    <string>${VERSION}</string>
    <key>CFBundleExecutable</key>
    <string>ditty</string>
    <key>CFBundlePackageType</key>
    <string>APPL</string>
    <key>CFBundleIconFile</key>
    <string>ditty.icns</string>
    <key>LSMinimumSystemVersion</key>
    <string>11.0</string>
    <key>NSHighResolutionCapable</key>
    <true/>
    <key>NSSupportsAutomaticGraphicsSwitching</key>
    <true/>
</dict>
</plist>
PLIST

# Generate .icns from SVG if tools are available, else skip
if command -v rsvg-convert >/dev/null 2>&1 && command -v iconutil >/dev/null 2>&1; then
	echo "==> Generating app icon"
	ICONSET="$APP_DIR/Contents/Resources/icon.iconset"
	mkdir -p "$ICONSET"
	for size in 16 32 64 128 256 512; do
		rsvg-convert -w "$size" -h "$size" \
			"$SRC_DIR/icons/hicolor/scalable/apps/ditty.svg" \
			-o "$ICONSET/icon_${size}x${size}.png"
	done
	iconutil -c icns "$ICONSET" -o "$APP_DIR/Contents/Resources/ditty.icns"
	rm -rf "$ICONSET"
else
	echo "  WARNING: rsvg-convert or iconutil not found — skipping icon"
fi

# --- PkgInfo ---------------------------------------------------------------
echo "APPL????" >"$APP_DIR/Contents/PkgInfo"

# --- Launcher wrapper ------------------------------------------------------
# The executable in Contents/MacOS/ditty is a wrapper script that sets
# DITTY_LISP_PATH so the REPL finds lisp-fmt.lisp/terminal.lisp, then
# launches the real binary.
cat >"$APP_DIR/Contents/MacOS/ditty" <<WRAPPER
#!/bin/bash
RES_DIR="\$(dirname "\$0")/../Resources"
export DITTY_LISP_PATH="\$RES_DIR/share/ditty/lisp"
exec "\$(dirname "\$0")/ditty.real" "\$@"
WRAPPER
chmod 755 "$APP_DIR/Contents/MacOS/ditty"

# Mach-O edits invalidate existing signatures. Sign only after all relocation
# is complete, then verify the bytes that will enter the ZIP.
echo "==> Signing and verifying bundled Mach-O files"
for dylib in "$DYLIB_DIR"/*; do
	[ -f "$dylib" ] || continue
	codesign --force --sign - "$dylib"
	codesign --verify --strict "$dylib"
done
for bin in "$APP_DIR/Contents/MacOS/ditty.real" "$APP_DIR/Contents/MacOS/flare"; do
	codesign --force --sign - "$bin"
	codesign --verify --strict "$bin"
done

# --- README ----------------------------------------------------------------
echo "==> Writing README-PORTABLE.txt"
cat >"$STAGE_DIR/README-PORTABLE.txt" <<'README'
Ditty (macOS Portable)
======================

This is a self-contained .app bundle of ditty.

Quick start:
  1. Extract the ZIP.
  2. Drag Ditty.app to /Applications (or anywhere).
  3. Run it from a terminal (ditty is a terminal program):
       /path/to/Ditty.app/Contents/MacOS/ditty

The bundle includes all required dylibs and Lisp libraries. No Homebrew
or external dependencies needed.

First launch: the bundle is ad-hoc signed, not notarized, so macOS
quarantines it after a browser download. If Gatekeeper refuses it, open
System Settings > Privacy & Security and click "Open Anyway", or clear
the quarantine flag yourself:
  xattr -dr com.apple.quarantine /path/to/Ditty.app

flare is a syntax-highlighting CLI (cat-like):
  /path/to/Ditty.app/Contents/MacOS/flare somefile.lisp

Emacs integration:
  Add share/emacs/site-lisp to your load-path, then (require 'ditty-mode).

To uninstall:
  Delete Ditty.app. Ditty stores no data outside its own directory.
README

# --- Create ZIP ------------------------------------------------------------
echo "==> Creating ZIP: $(basename "$ZIP_FILE")"
rm -f "$ZIP_FILE"
(cd "$SRC_DIR" && zip -r -9 "$(basename "$ZIP_FILE")" "$PKG_NAME" >/dev/null)

# Clean up staging dir
rm -rf "$STAGE_DIR"

echo "==> Done: $ZIP_FILE"
echo "    Size: $(du -h "$ZIP_FILE" | cut -f1)"
