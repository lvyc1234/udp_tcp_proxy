#!/usr/bin/env bash
# Build against the Android NDK, not the host or Termux's C++ runtime.
set -euo pipefail
unset CDPATH
root=$(cd -P -- "$(dirname -- "$0")/.." && pwd)
case "$(uname -s)" in
    Linux) host=linux-x86_64 ;;
    Darwin) host=darwin-x86_64 ;;
    *) echo "Run on Linux, WSL or macOS with a matching Android NDK." >&2; exit 1 ;;
esac
ndk=${ANDROID_NDK_HOME:?Set ANDROID_NDK_HOME to the Android NDK root}
ndk=$(cd -P -- "$ndk" && pwd)
toolchain="$ndk/build/cmake/android.toolchain.cmake"
tools="$ndk/toolchains/llvm/prebuilt/$host/bin"
api=24
jobs=${JOBS:-4}
[[ -f "$toolchain" && -x "$tools/llvm-ar" ]] || {
    echo "Missing NDK toolchain for $host in $ndk" >&2
    exit 1
}
for tool in cmake ninja unzip make; do
    command -v "$tool" >/dev/null || { echo "Missing $tool" >&2; exit 1; }
done

build_abi() (
    local abi="$1" arch triplet
    case "$abi" in
        arm64-v8a) arch=arm64; triplet=aarch64-linux-android ;;
        armeabi-v7a) arch=arm32; triplet=armv7a-linux-androideabi ;;
        x86_64) arch=amd64; triplet=x86_64-linux-android ;;
        *) echo "Expected arm64-v8a, armeabi-v7a or x86_64, got $abi" >&2; exit 1 ;;
    esac
    out="$root/third_party/lib/android_${arch}_release"
    cache="$root/cache/android/$abi"
    mkdir -p "$cache" "$out/include/log4cplus/config"
    for src in libsodium-1.0.20 libuv-1.51.0 log4cplus-2.1.2 poco-1.14.2-all; do
        unzip -qo "$root/3rd/$src.zip" -d "$cache"
    done
    export PATH="$tools:$PATH"
    (
        cd "$cache/libsodium-1.0.20"
        CC="${triplet}${api}-clang" AR=llvm-ar RANLIB=llvm-ranlib \
        CFLAGS="-fPIC -O2" sh ./configure --host="$triplet" \
            --disable-shared --enable-static --with-pic --disable-pie
        make -j"$jobs"
        cp src/libsodium/.libs/libsodium.a "$out/"
    )
    args=(
        -G Ninja -DCMAKE_TOOLCHAIN_FILE="$toolchain"
        -DANDROID_ABI="$abi" -DANDROID_PLATFORM="android-$api" -DANDROID_STL=c++_static
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_POSITION_INDEPENDENT_CODE=ON
        -DBUILD_SHARED_LIBS=OFF
    )
    cmake -S "$cache/libuv-1.51.0" -B "$cache/uv" "${args[@]}" \
        -DLIBUV_BUILD_SHARED=OFF -DBUILD_TESTING=OFF
    cmake --build "$cache/uv" --parallel "$jobs" --target uv_a
    cp "$cache/uv/libuv.a" "$out/"

    cmake -S "$cache/log4cplus-2.1.2" -B "$cache/log" "${args[@]}" \
        -DWITH_UNIT_TESTS=OFF -DWITH_ICONV=OFF -DUNICODE=OFF
    cmake --build "$cache/log" --parallel "$jobs" --target log4cplusS
    cp "$cache/log/src/liblog4cplusS.a" "$out/"
    cp "$cache/log/include/log4cplus/config/defines.hxx" "$out/include/log4cplus/config/"

    # Only Foundation, JSON and Net are linked. Do not probe for host
    # databases or server modules when configuring the Android sysroot.
    cmake -S "$cache/poco-1.14.2-all" -B "$cache/poco" "${args[@]}" \
        -DCMAKE_DISABLE_FIND_PACKAGE_OpenSSL=ON -DCMAKE_DISABLE_FIND_PACKAGE_APR=ON \
        -DCMAKE_DISABLE_FIND_PACKAGE_APRUTIL=ON -DCMAKE_DISABLE_FIND_PACKAGE_Apache2=ON \
        -DCMAKE_DISABLE_FIND_PACKAGE_MySQL=ON -DCMAKE_DISABLE_FIND_PACKAGE_PostgreSQL=ON \
        -DCMAKE_DISABLE_FIND_PACKAGE_ODBC=ON \
        -DENABLE_TESTS=OFF -DENABLE_SAMPLES=OFF -DENABLE_CRYPTO=OFF \
        -DENABLE_NETSSL=OFF -DENABLE_JWT=OFF -DENABLE_ACTIVERECORD=OFF \
        -DENABLE_ACTIVERECORD_COMPILER=OFF -DENABLE_PAGECOMPILER=OFF \
        -DENABLE_PAGECOMPILER_FILE2PAGE=OFF -DENABLE_DATA_SQLITE=OFF \
        -DENABLE_DATA=OFF -DENABLE_MONGODB=OFF -DENABLE_REDIS=OFF \
        -DENABLE_PROMETHEUS=OFF -DENABLE_ZIP=OFF -DENABLE_UTIL=OFF \
        -DENABLE_ENCODINGS=OFF -DENABLE_XML=OFF
    cmake --build "$cache/poco" --parallel "$jobs" --target Foundation JSON Net
    cp "$cache/poco/lib/"libPoco{Foundation,JSON,Net}.a "$out/"

    # Link the same CMake target as Gradle, then check the exported API.
    cmake -S "$root/client/android/app" -B "$cache/bridge" "${args[@]}" \
        -DUTP_BUILD_BRIDGE=ON -DCMAKE_LIBRARY_OUTPUT_DIRECTORY="$cache/bridge/lib"
    cmake --build "$cache/bridge" --parallel "$jobs" --target udp_proxy_bridge
    llvm-nm -D --defined-only "$cache/bridge/lib/libudp_proxy_bridge.so" > "$cache/exports"
    for symbol in create pair connect poll stop destroy default_ipv4; do
        grep -Eq "[[:space:]]utp_${symbol}$" "$cache/exports" || {
            echo "Missing export utp_$symbol for $abi" >&2
            exit 1
        }
    done
    echo "Verified $abi bridge. Static dependencies: $out"
)
if [[ "$#" == 0 ]]; then set -- arm64-v8a armeabi-v7a x86_64; fi
for abi in "$@"; do
    build_abi "$abi"
done
