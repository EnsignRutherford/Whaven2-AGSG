#!/usr/bin/env bash
# Build and stage the Linux/armhf JFWitchaven2 package for Atari GameStation Go.
# Software-rendered (no Polymost/OpenGL). Uses the same legacy Stretch sysroot
# + GCC 13 cross compiler recipe as the other GameStation Go Build ports.

set -euo pipefail

die() { printf 'gamestation-go-build: %s\n' "$*" >&2; exit 1; }

: "${SYSROOT:?Set SYSROOT to the GameStation Go SDK sysroot.}"
[[ -d "$SYSROOT" ]] || die "sysroot does not exist: $SYSROOT"

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
LEGACY_SYSROOT="${LEGACY_SYSROOT:-/home/lebla/armhf-stretch-sysroot}"
CROSS="${CROSS:-arm-linux-gnueabihf-}"
OUTPUT_DIR="${OUTPUT_DIR:-$root/output/gamestation-go-armv7hf}"
WORK_DIR="${WORK_DIR:-/tmp/whaven2-gsg-work}"
TARGET_CFLAGS="${TARGET_CFLAGS:-}"
TARGET_LDFLAGS="${TARGET_LDFLAGS:-}"
READELF="${READELF:-${CROSS}readelf}"

[[ -d "$LEGACY_SYSROOT" ]] || die "legacy sysroot does not exist: $LEGACY_SYSROOT"
command -v "${CROSS}gcc" >/dev/null || die "missing compiler: ${CROSS}gcc"

legacy_start_dir="$LEGACY_SYSROOT/usr/lib/arm-linux-gnueabihf"
for f in Scrt1.o crti.o crtn.o libc_nonshared.a; do
    [[ -f "$legacy_start_dir/$f" ]] || die "missing legacy startup file: $legacy_start_dir/$f"
done
crtbegin="$("${CROSS}gcc" -print-file-name=crtbeginS.o)"
crtend="$("${CROSS}gcc" -print-file-name=crtendS.o)"

mkdir -p "$WORK_DIR"
linker_overlay="$WORK_DIR/linker"
rm -rf "$linker_overlay"; mkdir -p "$linker_overlay"
for library in libc libdl libm libpthread librt; do
    script="$legacy_start_dir/$library.so"
    [[ -f "$script" ]] || die "missing legacy linker script: $script"
    if grep -q 'GNU ld script' "$script"; then
        sed -E \
            -e "s#(^|[[:space:](])/lib/arm-linux-gnueabihf/#\\1$LEGACY_SYSROOT/lib/arm-linux-gnueabihf/#g" \
            -e "s#(^|[[:space:](])/usr/lib/arm-linux-gnueabihf/#\\1$LEGACY_SYSROOT/usr/lib/arm-linux-gnueabihf/#g" \
            "$script" >"$linker_overlay/$library.so"
    else
        ln -s "$script" "$linker_overlay/$library.so"
    fi
done

# Link driver wrapper: adds the legacy PIE start/end files when linking.
cat >"$WORK_DIR/gsg-cc" <<EOF
#!/bin/sh
for a in "\$@"; do
    case "\$a" in -c|-E|-S) exec ${CROSS}gcc "\$@";; esac
done
exec ${CROSS}gcc -nostartfiles "$legacy_start_dir/Scrt1.o" "$legacy_start_dir/crti.o" "$crtbegin" "\$@" "$legacy_start_dir/libc_nonshared.a" "$crtend" "$legacy_start_dir/crtn.o"
EOF
chmod +x "$WORK_DIR/gsg-cc"

# sdl2-config shim pointing at the SDK's SDL 2.28.5
cat >"$WORK_DIR/sdl2-config" <<EOF
#!/bin/sh
case "\${1:-}" in
  --version) echo 2.28.5-gamestation-go-sdk ;;
  --cflags) echo "-I$SYSROOT/usr/include/SDL2 -D_REENTRANT" ;;
  --libs) echo "-L$SYSROOT/runtime -Wl,-rpath-link,$SYSROOT/runtime -l:libSDL2-2.0.so.0" ;;
  *) exit 64 ;;
esac
EOF
chmod +x "$WORK_DIR/sdl2-config"

target_flags=(
    "--sysroot=$LEGACY_SYSROOT" -march=armv7-a -mfloat-abi=hard -mfpu=neon -fPIE -O2 -fsigned-char
    "-isystem$LEGACY_SYSROOT/usr/include" "-isystem$LEGACY_SYSROOT/usr/include/arm-linux-gnueabihf"
    "-isystem$SYSROOT/usr/include" "-I$SYSROOT/usr/include/SDL2"
    -DWHAVEN_GAMESTATION_GO
)
target_ldflags=(
    "--sysroot=$LEGACY_SYSROOT" -pie -nodefaultlibs
    -Wl,--dynamic-linker=/lib/ld-linux-armhf.so.3 -Wl,-z,max-page-size=65536
    "-L$linker_overlay" "-L$SYSROOT/runtime" "-L$SYSROOT/usr/lib/arm-linux-gnueabihf"
    "-L$LEGACY_SYSROOT/lib/arm-linux-gnueabihf"
    "-Wl,-rpath-link,$SYSROOT/runtime" "-Wl,-rpath-link,$SYSROOT/usr/lib/arm-linux-gnueabihf"
    -Wl,--no-as-needed -Wl,-l:libgcc_s.so.1 -Wl,-l:libatomic.so.1
    -Wl,-l:libdl.so.2 -Wl,-l:libpthread.so.0 -Wl,-l:librt.so.1 -Wl,-l:libm.so.6
    -Wl,-l:libc.so.6 -Wl,-l:ld-linux-armhf.so.3
)

# Native build-time helper (must not inherit the target flags).
make -C "$root/jfbuild" bin2c CC=gcc CXX=g++ HOSTCC=gcc HOSTCXX=g++ CFLAGS=-O1 CXXFLAGS=-O1 \
    PLATFORM=LINUX ARCHITECTURE=X86_64 PKGCONFIG=false SDL2CONFIG=true

make -C "$root" \
    PLATFORM=LINUX ARCHITECTURE=ARM TARGETMACHINE=arm-linux-gnueabihf \
    "CC=$WORK_DIR/gsg-cc" "CXX=$WORK_DIR/gsg-cc" "AR=${CROSS}ar" "RANLIB=${CROSS}ranlib" \
    HOSTCC=gcc HOSTCXX=g++ \
    "SDL2CONFIG=$WORK_DIR/sdl2-config" PKGCONFIG=false WITHOUT_GTK=1 \
    USE_POLYMOST=0 USE_OPENGL=0 USE_ASM=0 RELEASE=1 \
    "CFLAGS=${target_flags[*]} $TARGET_CFLAGS" \
    "CXXFLAGS=${target_flags[*]} $TARGET_CFLAGS" \
    "LDFLAGS=${target_ldflags[*]} $TARGET_LDFLAGS" \
    whaven

"$READELF" -h "$root/whaven" | grep -Eq 'Machine:[[:space:]]+ARM' || die "whaven is not ARM"

mkdir -p "$OUTPUT_DIR/lib"
cp "$root/whaven" "$OUTPUT_DIR/whaven2"
chmod 755 "$OUTPUT_DIR/whaven2"

# Stage the non-baseline dependency closure from the SDK runtime.
queue=("$OUTPUT_DIR/whaven2"); declare -A seen=()
while [[ ${#queue[@]} -gt 0 ]]; do
    art=${queue[0]}; queue=("${queue[@]:1}")
    [[ -n "${seen[$art]:-}" ]] && continue; seen[$art]=1
    while IFS= read -r lib; do
        case $lib in ld-linux-armhf.so.3|libc.so.6|libdl.so.2|libm.so.6|libpthread.so.0|librt.so.1) continue;; esac
        dest="$OUTPUT_DIR/lib/$lib"
        if [[ ! -e "$dest" ]]; then
            src=
            for d in "$SYSROOT/runtime" "$SYSROOT/usr/lib/arm-linux-gnueabihf" "$LEGACY_SYSROOT/lib/arm-linux-gnueabihf" "$LEGACY_SYSROOT/usr/lib/arm-linux-gnueabihf"; do
                [[ -e "$d/$lib" ]] && { src=$(readlink -f "$d/$lib"); break; }
            done
            [[ -n "$src" ]] || die "cannot resolve dependency $lib"
            cp -L "$src" "$dest"
        fi
        queue+=("$dest")
    done < <("$READELF" -d "$art" | awk '/\(NEEDED\)/ { gsub(/\[|\]/, "", $NF); print $NF }')
done

printf 'Built %s\n' "$OUTPUT_DIR/whaven2"
"$READELF" -d "$OUTPUT_DIR/whaven2" | grep NEEDED
