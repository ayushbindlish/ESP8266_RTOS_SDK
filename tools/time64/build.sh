#!/usr/bin/env bash
# Make a copy of the ESP8266 compiler with a 64-bit time_t, for dates after 2038. See README.md.
#
#     ./build.sh COMPILER_FOLDER NEW_FOLDER [WORK_FOLDER]
set -euo pipefail

if [ $# -lt 2 ]; then
    sed -n '2,4s/^# \{0,1\}//p' "$0"
    exit 1
fi
OLD=$(realpath "$1")
NEW=$(realpath -m "$2")
WORK=$(realpath -m "${3:-$NEW-build}")
T=xtensa-lx106-elf
JOBS=${JOBS:-$(nproc)}
PIECES=(. no-rtti esp32-psram esp32-psram/no-rtti) # the variants of the libraries in this compiler

# The sources that Espressif built esp-2020r3-49-gd5524c1 from
NEWLIB=0e4b0f0c505868df6afe84fdc9277f936e303ad6
GCC=d437985f6c8556a96ebb1eecb423bfd997f64b0c

"$OLD/bin/$T-gcc" --version | grep -q esp-2020r3-49-gd5524c1 || { echo "$OLD is not the compiler esp-2020r3-49-gd5524c1"; exit 1; }
[ ! -e "$NEW" ] || { echo "$NEW exists already"; exit 1; }
mkdir -p "$WORK"
cd "$WORK"

step() { echo "== $1 (log: $WORK/$2.log)"; }

step "Download the sources" download
{
    if [ ! -d newlib ]; then
        git init -q newlib
        git -C newlib fetch -q --depth 1 https://github.com/espressif/newlib-esp32.git $NEWLIB
        git -C newlib checkout -q FETCH_HEAD
        cp "$OLD/$T/include/xtensa/config/core-isa.h" newlib/newlib/libc/sys/xtensa/include/xtensa/config/
    fi
    if [ ! -d gcc ]; then
        git init -q gcc
        git -C gcc sparse-checkout init --cone
        git -C gcc sparse-checkout set libstdc++-v3 config include libiberty libgcc gcc/config contrib
        git -C gcc fetch -q --depth 1 --filter=blob:none https://github.com/espressif/gcc.git $GCC
        git -C gcc -c remote.origin.url=https://github.com/espressif/gcc.git -c remote.origin.promisor=true checkout -q FETCH_HEAD
    fi
    # git sets the times in no particular order, and make would generate files again that look older than their source
    find newlib gcc -path '*/.git' -prune -o -type f -exec touch -d '2020-09-21' {} +
} > download.log 2>&1

cp -r "$OLD" "$NEW.tmp"
export PATH="$NEW.tmp/bin:$PATH"

# Espressif used the same options and --enable-newlib-long-time_t
build_newlib() {
    local name=$1
    shift
    rm -rf "$name"
    mkdir "$name"
    (
        cd "$name"
        export CFLAGS_FOR_TARGET="-g -Os -mlongcalls -fdata-sections -ffunction-sections"
        ../newlib/configure --target=$T --prefix="$WORK/$name-out" --with-newlib --enable-multilib \
            --disable-newlib-supplied-syscalls --enable-newlib-reent-small --enable-target-optspace \
            --enable-newlib-nano-malloc "$@"
        make -j"$JOBS" MAKEINFO=true all-target-newlib
        make MAKEINFO=true
        make MAKEINFO=true install
    ) > "$name.log" 2>&1
}

step "Build the C library" libc
build_newlib libc --enable-newlib-io-c99-formats --enable-newlib-io-long-long --enable-newlib-io-pos-args --enable-newlib-multithread
step "Build the small C library" libc_nano
build_newlib libc_nano --disable-newlib-io-c99-formats --enable-newlib-nano-formatted-io

cp -r "libc-out/$T/." "$NEW.tmp/$T/"
if [ -d "$NEW.tmp/$T/sys-include" ]; then
    cp -r "libc-out/$T/include/." "$NEW.tmp/$T/sys-include/"
fi
for piece in "${PIECES[@]}"; do
    for lib in c g; do
        if [ -f "$NEW.tmp/$T/lib/$piece/lib${lib}_nano.a" ]; then
            cp "libc_nano-out/$T/lib/$piece/lib$lib.a" "$NEW.tmp/$T/lib/$piece/lib${lib}_nano.a"
        fi
    done
done

step "Build the C++ library" libstdcxx
rm -rf libstdcxx
for piece in "${PIECES[@]}"; do # the build of gcc makes these files
    mkdir -p "libstdcxx/$T/$piece/libgcc"
    cp gcc/libgcc/gthr-posix.h "libstdcxx/$T/$piece/libgcc/gthr-default.h"
done
mkdir -p "libstdcxx/$T/libstdc++-v3"
(
    cd "libstdcxx/$T/libstdc++-v3"
    export CC=$T-gcc CXX="$T-g++ -nostdinc++" AR=$T-ar AS=$T-as LD=$T-ld NM=$T-nm RANLIB=$T-ranlib STRIP=$T-strip
    export CFLAGS="-g -Os -mlongcalls" CXXFLAGS="-g -Os -mlongcalls"
    BUILD=x86_64-build_pc-linux-gnu
    "$WORK/gcc/libstdc++-v3/configure" --srcdir="$WORK/gcc/libstdc++-v3" --build=$BUILD --host=$T --target=$T \
        --prefix="$WORK/libstdcxx-out" --with-target-subdir=$T --with-cross-host=$BUILD --with-newlib --enable-multilib \
        --enable-threads=posix --enable-libstdcxx-time=yes --disable-libstdcxx-verbose --disable-shared --disable-nls \
        --disable-libstdcxx-pch --disable-__cxa_atexit --enable-cxx-flags=-ffunction-sections --enable-target-optspace \
        --without-long-double-128 --with-gxx-include-dir="$WORK/libstdcxx-out/include"
    make -j"$JOBS"
    make install
) > libstdcxx.log 2>&1
cp -r libstdcxx-out/include/. "$NEW.tmp/$T/include/c++/8.4.0/"
cp -r "libstdcxx-out/$T/lib/." "$NEW.tmp/$T/lib/"
find "$NEW.tmp/$T/lib" -name '*.la' -delete

echo '#include <time.h>
_Static_assert(sizeof(time_t) == 8, "time_t is not 64 bits");' | $T-gcc -x c -c - -o /dev/null
mv "$NEW.tmp" "$NEW"
echo "Done: $NEW. $WORK is not needed any more."
