#!/bin/sh
# build-kk.sh — builds KosmicKrisp for Squark the way fxgl/steamac host/kosmickrisp/build.sh does, outside the
# steamac tree, so the launcher's driver can be rebuilt and extended. The base is steamac STEAMAC_TAG
# (v1.9.14 since 2026-11-17, patches 0001-0098; v1.9.7 with 0001-0077 before that, same Mesa commit).
#
#   tools/kk-build/build-kk.sh fetch                    download steamac STEAMAC_TAG's host/kosmickrisp and
#                                                       host/moltenvk/probe into $KK/steamac-<tag> (prepare
#                                                       does it when the folder is missing)
#   tools/kk-build/build-kk.sh prepare [our patches…]   fresh source: Mesa MESA_COMMIT + steamac's patches
#                                                       + the given patches, in order
#   tools/kk-build/build-kk.sh build                    (1) mesa_clc/vtn_bindgen2, (2) the driver, util test,
#                                                       stage into $KK/stage-<name> (name = $KK_NAME or "dev")
#   tools/kk-build/build-kk.sh driver                   rebuild only the driver (incremental) and stage it
#   tools/kk-build/build-kk.sh repro [dylib]            steamac's host reproductions (host/moltenvk/repro/run.sh,
#                                                       REPRO_DRIVER=kosmickrisp: native Vulkan programs through
#                                                       Homebrew's vulkan-loader, about a minute) on a staged
#                                                       driver, default $KK/stage-<name> (the release build:
#                                                       KK_NAME=rel), with the driver's default settings;
#                                                       log in $KK/work/repro.log
#
# Layout (persistent, never /tmp):
#   $KK            ~/GitHub/msfs-src/kk
#   $KK/src        Mesa tree (git clone --shared of ~/GitHub/mesa, detached at MESA_COMMIT, patches applied)
#   $KK/steamac-<tag>  fxgl/steamac at STEAMAC_TAG: host/kosmickrisp + host/moltenvk/probe and repro (steamac-1914)
#   $KK/steamac-<tag>-repro  the folders repro's run.sh expects around itself (links, and its build output)
#   $KK/work       venv, build-clc, clc, build
#
# Same meson options as steamac's build.sh: clc tools with Homebrew LLVM (shared) + SPIRV-LLVM-Translator;
# the driver release, -Db_ndebug=true, -Dllvm=disabled -Dmesa-clc=system, --prefer-static,
# MACOSX_DEPLOYMENT_TARGET=26.0, install_name @rpath/libvulkan_kosmickrisp.dylib, ad-hoc signed.
# Ours: -Dshader-cache-max-size (CACHE_MAX below).
# Not part of `build` as in steamac's script: host/moltenvk/repro (the `repro` command runs it, against
# Homebrew's vulkan headers instead of MoltenVK's, like the probe). Skipped: test/copy-buffer-null.py (it
# needs the steamac MoltenVK build).
set -eu
MESA_COMMIT=ce576c29ed90822ea15564e1e60cb48e455881bb
KK=${KK:-$HOME/GitHub/msfs-src/kk}
src=$KK/src
work=$KK/work
clc=$work/clc
STEAMAC_TAG=${STEAMAC_TAG:-v1.9.14}
steamac=$KK/steamac-$(printf %s "${STEAMAC_TAG#v}" | tr -d .)
# The tag's patches, concatenated, sha256's first 8 hex digits (the "rev" in KOSMICKRISP.txt). prepare stops
# when the downloaded patches differ, so a tag moved or recreated upstream cannot change the build without
# notice. A tag not listed here stops prepare too, until its rev is added; STEAMAC_REV=<rev> checks against that
# instead, STEAMAC_REV= (set, empty) skips the check.
case $STEAMAC_TAG in
	v1.9.14) rev_known=8b63e1f8 ;;
	v1.9.7) rev_known=3f928d92 ;;
	*) rev_known= ;;
esac
rev_given=${STEAMAC_REV+yes}
STEAMAC_REV=${STEAMAC_REV-$rev_known}
NAME=${KK_NAME:-dev}
JOBS=${JOBS:-8}
# Default size limit of Mesa's on-disk shader cache (~/.cache/mesa_shader_cache), built in as
# MESA_SHADER_CACHE_MAX_SIZE; the environment variable still overrides it. Mesa's own default is 1 GB, which
# MSFS 2024 filled (11/4); the cache is LRU, so a larger limit only costs disk the games actually use.
CACHE_MAX=${KK_SHADER_CACHE_MAX_SIZE:-8G}
python=$(command -v python3.14 || command -v python3.13 || command -v python3.12)

# The tag's tarball from GitHub (public repository), unpacked in a folder of its own; only the two folders
# this script reads are kept.
fetch() {
	rm -rf "$steamac" "$steamac.dl"; mkdir -p "$steamac" "$steamac.dl"
	curl -fsSL "https://codeload.github.com/fxgl/steamac/tar.gz/refs/tags/$STEAMAC_TAG" -o "$steamac.dl/steamac.tar.gz"
	top=$(tar tzf "$steamac.dl/steamac.tar.gz" | head -1 | cut -d/ -f1)
	tar xzf "$steamac.dl/steamac.tar.gz" -C "$steamac" --strip-components=2 "$top/host/kosmickrisp" \
		"$top/host/moltenvk/probe" "$top/host/moltenvk/repro"
	rm -rf "$steamac.dl"
	echo "steamac $STEAMAC_TAG: $(ls "$steamac"/kosmickrisp/patches/*.patch | wc -l | tr -d ' ') patches in $steamac"
}

steamac_rev() { cat "$steamac"/kosmickrisp/patches/*.patch | shasum -a 256 | cut -c1-8; }

prepare() {
	[ -d "$steamac/kosmickrisp/patches" ] || fetch
	rev=$(steamac_rev)
	if [ -z "$STEAMAC_REV" ] && [ -z "$rev_given" ]; then
		echo "steamac $STEAMAC_TAG is not in rev_known (its patches are revision $rev): add it to $0 once the" \
			"patches are checked, or STEAMAC_REV= to go on unchecked; nothing applied" >&2
		exit 1
	elif [ -z "$STEAMAC_REV" ]; then
		echo "steamac $STEAMAC_TAG patch revision $rev not checked (STEAMAC_REV= given)" >&2
	elif [ "$rev" != "$STEAMAC_REV" ]; then
		echo "steamac $STEAMAC_TAG patches in $steamac are revision $rev, expected $STEAMAC_REV: the tag changed upstream" \
			"or the folder was edited; nothing applied" >&2
		exit 1
	fi
	[ -d "$src/.git" ] || git clone -q --shared --no-checkout "$HOME/GitHub/mesa" "$src"
	git -C "$src" checkout -q -f --detach "$MESA_COMMIT"
	git -C "$src" clean -q -fdx
	for p in "$steamac"/kosmickrisp/patches/*.patch "$@"; do
		echo ">> applying $(basename "$p")"
		git -C "$src" apply --whitespace=nowarn "$p"
	done
	echo "steamac patch revision $rev"
}

venv() {
	if [ ! -x "$work/venv/bin/python3" ]; then
		mkdir -p "$work"
		"$python" -m venv "$work/venv"
		"$work/venv/bin/pip" -q install "mako==1.3.10" "pyyaml==6.0.3" "packaging==25.0"
	fi
}

build_clc() {
	rm -rf "$work/build-clc" "$clc"
	PATH="$work/venv/bin:$PATH:$(brew --prefix llvm)/bin" meson setup "$work/build-clc" "$src" \
		--prefix="$clc" --buildtype=release -Db_ndebug=true \
		-Dplatforms= -Dvulkan-drivers= -Dgallium-drivers= -Dopengl=false -Dglx=disabled \
		-Degl=disabled -Dgbm=disabled -Dzstd=disabled \
		-Dllvm=enabled -Dshared-llvm=enabled \
		-Dmesa-clc=enabled -Dinstall-mesa-clc=true \
		-Dprecomp-compiler=enabled -Dinstall-precomp-compiler=true > "$work/clc-setup.log"
	PATH="$work/venv/bin:$PATH:$(brew --prefix llvm)/bin" ninja -j "$JOBS" -C "$work/build-clc" install > "$work/clc-build.log"
}

setup_driver() {
	rm -rf "$work/build"
	PATH="$clc/bin:$work/venv/bin:$PATH" MACOSX_DEPLOYMENT_TARGET=26.0 meson setup "$work/build" "$src" \
		--buildtype=release -Db_ndebug=true \
		-Dplatforms=macos -Dvulkan-drivers=kosmickrisp -Dgallium-drivers= -Dopengl=false \
		-Dglx=disabled -Degl=disabled -Dgbm=disabled -Dzstd=disabled -Dexpat=disabled \
		-Dllvm=disabled -Dspirv-tools=disabled -Dmesa-clc=system -Dprecomp-compiler=enabled \
		-Dshader-cache-max-size="$CACHE_MAX" --prefer-static > "$work/driver-setup.log"
}

# Keep an existing build's options in step with this script (meson only rebuilds what they change).
sync_driver_options() {
	PATH="$clc/bin:$work/venv/bin:$PATH" meson configure "$work/build" -Dshader-cache-max-size="$CACHE_MAX" > /dev/null
}

build_driver() {
	PATH="$clc/bin:$work/venv/bin:$PATH" MACOSX_DEPLOYMENT_TARGET=26.0 ninja -j "$JOBS" -C "$work/build" > "$work/driver-build.log" ||
		{ grep -E 'error|FAILED' "$work/driver-build.log" | head -40; exit 1; }
}

util_test() {
	uqf=$work/util_queue_finish
	eval xcrun clang $("$work/venv/bin/python3" "$steamac/kosmickrisp/test/util-cflags.py" "$work/build") \
		"$steamac/kosmickrisp/test/util_queue_finish.c" "$work/build/src/util/libmesa_util.a" \
		"$work/build/src/c11/impl/libmesa_util_c11.a" -lz -lpthread -framework CoreFoundation -o "$uqf"
	"$uqf"
	# NIR serialization of shaders with more than 2^20 objects (steamac 0080); steamac tags before it lack the test
	if [ -f "$steamac/kosmickrisp/test/nir_object_ids.c" ]; then
		noi=$work/nir_object_ids
		eval xcrun clang $("$work/venv/bin/python3" "$steamac/kosmickrisp/test/util-cflags.py" "$work/build" src/compiler/nir/nir_serialize.c) \
			"$steamac/kosmickrisp/test/nir_object_ids.c" "$work/build/src/compiler/nir/libnir.a" "$work/build/src/compiler/libcompiler.a" \
			"$work/build/src/util/libmesa_util.a" "$work/build/src/util/blake3/libblake3.a" \
			"$work/build/src/c11/impl/libmesa_util_c11.a" -lz -lpthread -framework CoreFoundation -o "$noi"
		"$noi"
	fi
	# kk_timeline_wait against a deterministic clock (steamac 0089), no GPU
	if [ -f "$steamac/kosmickrisp/test/sync-diagnostics.py" ]; then
		"$work/venv/bin/python3" "$steamac/kosmickrisp/test/sync-diagnostics.py" "$src"
	fi
}

stage() {
	stage=$KK/stage-$NAME
	rm -rf "$stage"; mkdir -p "$stage"
	staged=$stage/libvulkan_kosmickrisp.dylib
	cp "$work/build/src/kosmickrisp/vulkan/libvulkan_kosmickrisp.dylib" "$staged"
	install_name_tool -id @rpath/libvulkan_kosmickrisp.dylib "$staged"
	if otool -L "$staged" | sed 1,2d | grep -qv -e '^[[:space:]]*/usr/lib/' -e '^[[:space:]]*/System/'; then
		echo "libvulkan_kosmickrisp links non-system libraries:" >&2; otool -L "$staged" >&2; exit 1
	fi
	nm -gU "$staged" | grep -q ' _vk_icdGetInstanceProcAddr$'
	codesign --force -s - "$staged"
	printf '{\n    "file_format_version": "1.0.1",\n    "ICD": {\n        "library_path": "./libvulkan_kosmickrisp.dylib",\n        "api_version": "1.3.0"\n    }\n}\n' > "$stage/kosmickrisp_icd.json"
	loader=$(brew --prefix vulkan-loader)/lib
	xcrun clang -std=c11 -Wall -Werror -O1 -I"$(brew --prefix vulkan-headers)/include" \
		"$steamac/moltenvk/probe/probe.c" -L"$loader" -lvulkan -Wl,-rpath,"$loader" -o "$work/probe"
	VK_DRIVER_FILES=$stage/kosmickrisp_icd.json "$work/probe" > "$stage/probe.txt" 2>&1 || { cat "$stage/probe.txt"; exit 1; }
	{
		echo "KosmicKrisp for Squark (squark tools/kk-build/build-kk.sh)"
		echo "mesa:     $MESA_COMMIT + fxgl/steamac $STEAMAC_TAG host/kosmickrisp/patches (rev $(cat "$steamac"/kosmickrisp/patches/*.patch | shasum -a 256 | cut -c1-8))"
		echo "extra:    $(git -C "$src" status --porcelain | wc -l | tr -d ' ') changed paths vs MESA_COMMIT"
		echo "driver:   $(sed -n 's/^driver: *//p' "$stage/probe.txt")"
		echo "cache:    shader-cache-max-size $CACHE_MAX"
		echo "Xcode:    $(xcodebuild -version | tr '\n' ' ')"
		echo "built:    $(date -u +%Y-%m-%dT%H:%M:%SZ)"
		echo "sha256:   $(shasum -a 256 "$staged" | cut -d' ' -f1)"
	} > "$stage/KOSMICKRISP.txt"
	cat "$stage/KOSMICKRISP.txt"
}

# steamac's run.sh finds the Vulkan headers and its work folder relative to the repository root, so it gets
# a root of its own: its repro folder there holds a link to each of steamac's files. The run uses the driver's
# defaults, as the simulator does, except metal-diagnostics.sh: that case expects the encoder and counter
# resolve logs our 0005 and 0016 turn off by default (and run.sh stops at the first failure), so the root holds
# a copy of it that sets MESA_KK_ENCODER_LOG=1 first. The copy lives in the same folder as the links, so the
# paths it works out from its own location are the same as the original's.
repro() {
	dylib=${1:-$KK/stage-$NAME/libvulkan_kosmickrisp.dylib}
	case $dylib in /*) ;; *) dylib=$PWD/$dylib ;; esac
	[ -f "$dylib" ] || { echo "no driver at $dylib (a release build is staged in stage-rel: KK_NAME=rel $0 repro)" >&2; exit 1; }
	[ -f "$steamac/moltenvk/repro/run.sh" ] || { echo "no repro in $steamac: run $0 fetch" >&2; exit 1; }
	echo "repro: $dylib, sha256 $(shasum -a 256 "$dylib" | cut -c1-12)"
	root=$steamac-repro
	inc=$root/work/build/host-moltenvk/src/Package/Release/MoltenVK
	rdir=$root/host/moltenvk/repro
	rm -rf "$rdir"
	mkdir -p "$rdir" "$inc"
	for f in "$steamac"/moltenvk/repro/*; do ln -s "$f" "$rdir/"; done
	rm "$rdir/metal-diagnostics.sh"
	{ sed -n 1p "$steamac/moltenvk/repro/metal-diagnostics.sh"; echo 'MESA_KK_ENCODER_LOG=1; export MESA_KK_ENCODER_LOG'
		sed 1d "$steamac/moltenvk/repro/metal-diagnostics.sh"; } > "$rdir/metal-diagnostics.sh"
	chmod +x "$rdir/metal-diagnostics.sh"
	ln -sfn "$(brew --prefix vulkan-headers)/include" "$inc/include"
	if (cd "$root" && unset MESA_KK_ENCODER_LOG MESA_KK_DEBUG && REPRO_DRIVER=kosmickrisp sh host/moltenvk/repro/run.sh "$dylib") > "$work/repro.log" 2>&1; then
		echo "repro: $(grep -c '^OK' "$work/repro.log") OK, $(grep -c '^FAIL' "$work/repro.log") FAIL, $(grep -c -i '^skip' "$work/repro.log") skipped"
	else
		grep -v '^	' "$work/repro.log" | grep -v -e 'Metal API Validation Enabled' -e '^kk: ' | tail -5; exit 1
	fi
}

cmd=${1:-build}; [ $# -gt 0 ] && shift
case $cmd in
	fetch) fetch ;;
	prepare) prepare "$@" ;;
	build) venv; build_clc; setup_driver; build_driver; util_test; stage ;;
	repro) repro "$@" ;;
	driver) if [ -f "$work/build/build.ninja" ]; then sync_driver_options; else setup_driver; fi; build_driver; stage ;;
	*) echo "usage: $0 fetch | prepare [patches…] | build | driver | repro [dylib]" >&2; exit 2 ;;
esac
