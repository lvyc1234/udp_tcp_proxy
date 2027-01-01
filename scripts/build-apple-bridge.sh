#!/usr/bin/env bash
# Called by the iOS and macOS Runner targets, before linking. Keep device,
# simulator and macOS slices separate even when they share the same CPU.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
src="$root/udp_tcp_proxy4"
kcp="$root/third_party/kcp"
export PATH="$PATH:/opt/homebrew/bin:/usr/local/bin"
if ! command -v cmake >/dev/null; then
    echo "error: Install CMake (3.22 or newer) to build the UDP bridge." >&2
    exit 1
fi
sdk=${PLATFORM_NAME:?Set PLATFORM_NAME to macosx, iphoneos or iphonesimulator}
case "$sdk" in
    macosx)
        system=Darwin
        minimum=${MACOSX_DEPLOYMENT_TARGET:-12.0}
        platform="macos$minimum"
        ;;
    iphoneos|iphonesimulator)
        system=iOS
        minimum=${IPHONEOS_DEPLOYMENT_TARGET:-15.0}
        platform="ios$minimum"
        if [[ "$sdk" == iphonesimulator ]]; then platform+="-simulator"; fi
        ;;
    *) echo "error: Unsupported Apple SDK $sdk" >&2; exit 1 ;;
esac
dest=${TARGET_TEMP_DIR:?Set TARGET_TEMP_DIR to an absolute build directory}
[[ "$dest" == /* ]] || { echo "error: TARGET_TEMP_DIR must be absolute" >&2; exit 1; }
read -ra architectures <<< "${ARCHS:?Missing Xcode architecture list}"
unset CC CXX CFLAGS CXXFLAGS LDFLAGS CPPFLAGS LD AR AS STRIP NM
SDKROOT=$(xcrun --sdk "$sdk" --show-sdk-path)
export SDKROOT
cc=$(xcrun --sdk "$sdk" --find clang)
cxx=$(xcrun --sdk "$sdk" --find clang++)
jobs=${UTP_JOBS:-$(sysctl -n hw.logicalcpu)}
export CMAKE_BUILD_PARALLEL_LEVEL="$jobs"

archives=("$root"/3rd/{libuv-1.51.0,libsodium-1.0.20,log4cplus-2.1.2,poco-1.14.2-all}.zip)
version=$(
    { shasum -a 256 "$0" "${archives[@]}"; "$cc" --version; echo "$SDKROOT"; } |
        shasum -a 256 | cut -c1-16
)
sources=$(
    find "$src/bridge" "$src/src" "$src/utils" "$src/include" "$kcp" "$root/third_party/include" \
        -type f -print0 | xargs -0 shasum -a 256 | LC_ALL=C sort | shasum -a 256 | cut -c1-16
)

configure() {
    local name=$1
    shift
    cmake -G 'Unix Makefiles' -S "$name" -B "$name-build" \
        -DCMAKE_SYSTEM_NAME="$system" -DCMAKE_OSX_DEPLOYMENT_TARGET="$minimum" \
        -DCMAKE_OSX_SYSROOT="$SDKROOT" -DCMAKE_OSX_ARCHITECTURES="$arch" \
        -DCMAKE_C_COMPILER="$cc" -DCMAKE_CXX_COMPILER="$cxx" \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.10 -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_SHARED_LIBS=OFF -DBUILD_TESTING=OFF "$@"
}

dependencies() {
    local archive
    for archive in "${archives[@]}"; do unzip -oq "$archive"; done
    (
        cd libsodium-1.0.20
        chmod +x configure build-aux/{compile,config.guess,config.sub,depcomp,install-sh,missing}
        CC="$cc" CFLAGS="-O2 -target $target -isysroot $SDKROOT" \
            LDFLAGS="-target $target -isysroot $SDKROOT" \
            bash configure --host="$host" --disable-shared --enable-static --disable-dependency-tracking
        make -j"$jobs"
    )
    configure libuv-1.51.0 -DLIBUV_BUILD_SHARED=OFF
    cmake --build libuv-1.51.0-build --target uv_a
    configure log4cplus-2.1.2 -DLOG4CPLUS_BUILD_TESTING=OFF \
        -DLOG4CPLUS_BUILD_LOGGINGSERVER=OFF -DWITH_UNIT_TESTS=OFF -DUNICODE=OFF
    cmake --build log4cplus-2.1.2-build
    configure poco-1.14.2-all -DPOCO_NO_FORK_EXEC=ON \
        -DENABLE_NETSSL=OFF -DENABLE_CRYPTO=OFF -DENABLE_JWT=OFF -DENABLE_DATA=OFF \
        -DENABLE_DATA_MYSQL=OFF -DENABLE_DATA_POSTGRESQL=OFF -DENABLE_DATA_ODBC=OFF \
        -DENABLE_DATA_SQLITE=OFF -DENABLE_MONGODB=OFF -DENABLE_REDIS=OFF \
        -DENABLE_PROMETHEUS=OFF -DENABLE_ACTIVERECORD=OFF -DENABLE_ACTIVERECORD_COMPILER=OFF \
        -DENABLE_ZIP=OFF -DENABLE_TESTS=OFF -DENABLE_SAMPLES=OFF
    cmake --build poco-1.14.2-all-build --target Net JSON
    touch deps.ready
}

build_slice() {
    local target="$arch-apple-$platform"
    local host="${arch/arm64/aarch64}-apple-darwin"
    if [[ ! -e deps.ready ]]; then dependencies; fi
    local flags=(-target "$target" -isysroot "$SDKROOT" -O2 -DNDEBUG)
    local includes=(-I"$src/include" -I"$src/utils" -I"$kcp"
        -Ilog4cplus-2.1.2-build/include -Ilog4cplus-2.1.2/include
        -I"$root/third_party/include/sodium" -I"$root/third_party/include/libuv"
        -I"$root/third_party/include")
    if [[ "$system" == iOS ]]; then
        includes+=(-DPOCO_NO_FPENVIRONMENT -DPOCO_NO_SHAREDLIBS -DPOCO_NO_NET_IFTYPES)
    fi
    local units=("$src"/bridge/udp_proxy_bridge.cpp "$src"/src/*.cpp "$src"/utils/*.cpp)
    local objects=(ikcp.o)
    local unit
    for unit in "${units[@]}"; do objects+=("$(basename "$unit" .cpp).o"); done
    "$cc" "${flags[@]}" -c "$kcp/ikcp.c" -o ikcp.o
    "$cxx" "${flags[@]}" "${includes[@]}" -std=c++17 -DPOCO_STATIC -DPOCO_HAVE_IPv6 \
        -DPOCO_NO_STAT64 -DPOCO_NO_FORK_EXEC -Wno-invalid-source-encoding \
        -include fcntl.h -include limits.h -include cstdint -include cstring \
        -include algorithm -include vector -include array -include thread -include mutex \
        -include sys/time.h -include unistd.h -c "${units[@]}"
    xcrun libtool -static -o bridge.tmp.a "${objects[@]}" \
        poco-1.14.2-all-build/lib/libPoco{Net,JSON,Foundation}.a \
        log4cplus-2.1.2-build/src/liblog4cplus*.a libuv-1.51.0-build/libuv.a \
        libsodium-1.0.20/src/libsodium/.libs/libsodium.a
    mv -f bridge.tmp.a "$slice"
}

slices=()
for arch in "${architectures[@]}"; do
    case "$arch" in
        x86_64|arm64) ;;
        *) echo "error: Unsupported Apple architecture $arch" >&2; exit 1 ;;
    esac
    build="$dest/udp-proxy/$sdk-$arch-$minimum-$version"
    mkdir -p "$build"
    slice="$build/bridge-$sources.a"
    if [[ ! -f "$slice" ]]; then (cd "$build" && build_slice); fi
    slices+=("$slice")
done
output="$dest/libudp_proxy_bridge.a"
if [[ ! -e "$output" || ! -e "$output.inputs" || "$(cat "$output.inputs")" != "${slices[*]}" ]]; then
    xcrun lipo -create "${slices[@]}" -output "$output"
    xcrun lipo "$output" -verify_arch "${architectures[@]}"
    printf '%s\n' "${slices[*]}" > "$output.inputs"
fi
