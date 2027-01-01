#!/usr/bin/env bash
# Usage: bash scripts/build-macos.sh <tagged source root> <output directory>
set -euo pipefail
root=$(cd "${1:-.}" && pwd)
mkdir -p "${2:-dist}"
out=$(cd "${2:-dist}" && pwd)
project=$root
if [[ -d "$root/udp_tcp_proxy4-cmake" ]]; then
    project="$root/udp_tcp_proxy4-cmake"
fi
src="$project/udp_tcp_proxy4"
inc="$project/third_party/include"
kcp="$project/third_party/kcp"
temp=$(mktemp -d)
cd "$temp"
jobs=$(sysctl -n hw.logicalcpu)
export MACOSX_DEPLOYMENT_TARGET=13.0
export CC=clang CXX=clang++
export CMAKE_BUILD_PARALLEL_LEVEL=$jobs
for archive in "$root"/3rd/*.zip; do
    unzip -q "$archive"
done

configure() {
    local name=$1
    shift
    cmake -S "$name" -B "$name-build" -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.10 -DBUILD_SHARED_LIBS=OFF \
        -DBUILD_TESTING=OFF -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG" "$@"
}

(
    cd libsodium-1.0.20
    chmod +x configure build-aux/{compile,config.guess,config.sub,depcomp,install-sh,missing}
    bash configure --disable-shared --enable-static --disable-dependency-tracking
    make -j"$jobs"
)
configure libuv-1.51.0 -DLIBUV_BUILD_SHARED=OFF
cmake --build libuv-1.51.0-build --target uv_a
configure log4cplus-2.1.2 -DLOG4CPLUS_BUILD_TESTING=OFF \
    -DLOG4CPLUS_BUILD_LOGGINGSERVER=OFF -DWITH_UNIT_TESTS=OFF -DUNICODE=OFF
cmake --build log4cplus-2.1.2-build
configure poco-1.14.2-all -DENABLE_NETSSL=OFF -DENABLE_CRYPTO=OFF -DENABLE_JWT=OFF \
    -DENABLE_DATA=OFF -DENABLE_DATA_MYSQL=OFF -DENABLE_DATA_POSTGRESQL=OFF \
    -DENABLE_DATA_ODBC=OFF -DENABLE_DATA_SQLITE=OFF -DENABLE_MONGODB=OFF \
    -DENABLE_REDIS=OFF -DENABLE_PROMETHEUS=OFF -DENABLE_ACTIVERECORD=OFF \
    -DENABLE_ZIP=OFF -DENABLE_TESTS=OFF -DENABLE_SAMPLES=OFF
cmake --build poco-1.14.2-all-build --target Net JSON

clang -O2 -DNDEBUG -c "$kcp/ikcp.c" -o ikcp.o
flags=(-std=c++17 -O2 -DNDEBUG -DPOCO_STATIC -DPOCO_HAVE_IPv6 -DPOCO_NO_STAT64
    -include fcntl.h -include limits.h -include cstdint -include cstring
    -include algorithm -include vector -include array -include thread -include mutex
    -include sys/time.h -include unistd.h -Wno-invalid-source-encoding
    -I"$src/include" -I"$src/utils" -I"$kcp"
    -Ilog4cplus-2.1.2-build/include -Ilog4cplus-2.1.2/include
    -I"$inc/sodium" -I"$inc/libuv" -I"$inc")
clang++ "${flags[@]}" -c "$src/examples/main.cpp" "$src"/src/*.cpp "$src"/utils/*.cpp
app="$out/udp_tcp_proxy4"
clang++ -o "$app" ./*.o \
    poco-1.14.2-all-build/lib/libPoco{Net,JSON,Foundation}.a \
    log4cplus-2.1.2-build/src/liblog4cplus*.a libuv-1.51.0-build/libuv.a \
    libsodium-1.0.20/src/libsodium/.libs/libsodium.a \
    -framework CoreFoundation -framework CoreServices -framework Security -liconv -lresolv
strip -x "$app"
codesign --force --sign - "$app"
codesign --verify "$app"
file "$app"
otool -L "$app"
if otool -L "$app" | grep -Eq '(/opt/homebrew|/usr/local|@rpath)'; then
    echo "Unexpected external dynamic library dependency" >&2
    exit 1
fi
status=0
"$app" ./missing-config.txt </dev/null >check.txt 2>&1 || status=$?
test "$status" -eq 1
grep -F 'open config file failed' check.txt
shasum -a 256 "$app"
