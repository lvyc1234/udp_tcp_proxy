#!/usr/bin/env bash
set -euo pipefail

BUILD_TYPE_RAW="${1:-}"

if [[ -z "$BUILD_TYPE_RAW" ]]; then
    BUILD_TYPE="Debug"
elif [[ "$BUILD_TYPE_RAW" =~ ^([Dd][Ee][Bb][Uu][Gg])$ ]]; then
    BUILD_TYPE="Debug"
elif [[ "$BUILD_TYPE_RAW" =~ ^([Rr][Ee][Ll][Ee][Aa][Ss][Ee])$ ]]; then
    BUILD_TYPE="Release"
else
    echo "Invalid argument: $BUILD_TYPE_RAW"
    echo "Usage: $0 [Debug|Release]"
    exit 1
fi

unset CDPATH
cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")"
ROOT_DIR="$PWD"
os=$(uname -s)
case "$os" in
    MINGW*|MSYS*|CYGWIN*)
        MY_PLATFORM="windows"
        ;;
    Android)
        MY_PLATFORM="Android"
        ;;
    Darwin)
        MY_PLATFORM="Darwin"
        ;;
    Linux)
        MY_PLATFORM="Linux"
        ;;
    *)
        echo "Unsupported platform: $os"
        exit 1
        ;;
esac

CPU_ARCH=$(uname -m)
case "$CPU_ARCH" in
    aarch64|arm64)
        CPU_TYPE="arm"
        CPU_BITS="64"
        ;;
    arm*|armv7*)
        CPU_TYPE="arm"
        CPU_BITS="32"
        ;;
    x86_64|amd64)
        CPU_TYPE="amd"
        CPU_BITS="64"
        ;;
    i386|i686|x86)
        CPU_TYPE="amd"
        CPU_BITS="32"
        ;;
    *)
        echo "Unknown CPU arch: $CPU_ARCH"
        exit 1
        ;;
esac

if [[ "$MY_PLATFORM" == "Linux" ]]; then
    if uname -a | grep -q "Android$"; then
        MY_PLATFORM="Termux"
    fi
fi

# 转换为小写用于目录名（兼容 bash 3.2）
platform_lower=$(echo "$MY_PLATFORM" | tr '[:upper:]' '[:lower:]')
# Termux 内部构建产物目录名沿用 android 前缀，与已有逻辑解耦
if [[ "$MY_PLATFORM" == "Termux" ]]; then
    platform_lower="android"
fi
buildtype_lower=$(echo "$BUILD_TYPE" | tr '[:upper:]' '[:lower:]')

CACHE_DIR="${ROOT_DIR}/cache_${platform_lower}_${CPU_TYPE}${CPU_BITS}_${buildtype_lower}_build_3rd"
OUT_DIR="${ROOT_DIR}/${platform_lower}_${CPU_TYPE}${CPU_BITS}_${buildtype_lower}"

if [[ "$os" == "Darwin" ]]; then
    core_num=$(sysctl -n hw.ncpu)
else
    core_num=$(nproc)
fi
if [[ ! "$core_num" =~ ^[1-9][0-9]*$ ]]; then
    core_num=1
fi

global_start=$(date +%s)

get_avail_mem_mb() {
    case "$os" in
        Linux)
            free -m | awk '/Mem:/ {print $7}'
            ;;
        Darwin)
            page_size=$(vm_stat | head -1 | awk '{print $8}' | tr -d '().')
            free_pages=$(vm_stat | awk '/Pages free/ {print $3}' | tr -d '.')
            inactive_pages=$(vm_stat | awk '/Pages inactive/ {print $3}' | tr -d '.')
            echo $(( (free_pages + inactive_pages) * page_size / 1024 / 1024 ))
            ;;
        *)
            echo 0
            ;;
    esac
}

build_libsodium() {
    local t0
    t0=$(date +%s)
    unzip -o libsodium-1.0.20.zip -d "$CACHE_DIR"
    cd "$CACHE_DIR"/libsodium-1.0.20 || exit
    mkdir -p tmp || exit
    export TMPDIR="$(pwd)/tmp"

    chmod u+x ./configure
    local configure_param=(
        --enable-static
        --disable-shared
        --with-pic
    )
    local m_cflags
    if [[ "$BUILD_TYPE" == "Release" ]]; then
        m_cflags="-O2 -g -DNDEBUG"
    else
        m_cflags="-O0 -g -DDEBUG"
    fi
    
    if [[ "$MY_PLATFORM" == "Termux" ]]; then
        m_cflags+=" -Dmemset_explicit=memset"
    fi
    configure_param+=("CFLAGS=$m_cflags -fPIC")

    ./configure "${configure_param[@]}"
    make -j"$core_num"
    cp src/libsodium/.libs/libsodium.a "$OUT_DIR"
    cd "$ROOT_DIR" || exit
    libsodium_cost=$(( $(date +%s) - t0 ))
}

build_libuv() {
    local t0
    t0=$(date +%s)
    unzip -o libuv-1.51.0.zip -d "$CACHE_DIR"
    cd "$CACHE_DIR"/libuv-1.51.0 || exit
    mkdir -p build-cmake || exit
    cd build-cmake || exit

    cmake -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
        -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
        -DLIBUV_BUILD_SHARED=OFF \
        -DBUILD_TESTING=OFF \
        -DCMAKE_C_FLAGS=-g \
        ..

    make -j"$core_num"
    cp libuv.a "$OUT_DIR"
    cd "$ROOT_DIR" || exit
    libuv_cost=$(( $(date +%s) - t0 ))
}

build_log4cplus() {
    local t0
    t0=$(date +%s)
    unzip -o log4cplus-2.1.2.zip -d "$CACHE_DIR"
    cd "$CACHE_DIR"/log4cplus-2.1.2 || exit
    local target="src/liblog4cplusS.a"
    if [[ "${MY_PLATFORM}" == "Termux" ]]; then
        mkdir -p tmp || exit
        export TMPDIR="$(pwd)/tmp"
        local configure_param=(
            --enable-static
            --disable-shared
            --with-pic
        )
        local m_cflags
        if [[ "$BUILD_TYPE" == "Release" ]]; then
            m_cflags="-O2 -g"
        else
            m_cflags="-O0 -g"
        fi
        configure_param+=("CFLAGS=$m_cflags")
        chmod u+x ./configure
        ./configure "${configure_param[@]}"
        target=".libs/liblog4cplus.a"
    else
        mkdir -p build-cmake || exit
        cd build-cmake || exit

        cmake -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
            -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
            -DBUILD_SHARED_LIBS=OFF \
            -DWITH_UNIT_TESTS=OFF \
            -DCMAKE_CXX_FLAGS="-g" \
            ..
    fi
    make -j"$core_num"
    if [[ "$BUILD_TYPE" == "Release" ]]; then
        cp "$target" "$OUT_DIR"/liblog4cplusS.a
    else
        cp "$target" "$OUT_DIR"/liblog4cplusSD.a
    fi
    cd "$ROOT_DIR" || exit
    log4cplus_cost=$(( $(date +%s) - t0 ))
}

build_poco() {
    local use_core_num=$((core_num > 1 ? core_num - 1 : 1))
    local t0
    t0=$(date +%s)
    unzip -o poco-1.14.2-all.zip -d "$CACHE_DIR"
    cd "$CACHE_DIR"/poco-1.14.2-all || exit
    mkdir -p build-cmake || exit
    cd build-cmake || exit

    cmake -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
        -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
        -DBUILD_SHARED_LIBS=OFF \
        -DCMAKE_CXX_FLAGS="-g" \
        ..

    make -j"$use_core_num"
    cp lib/* "$OUT_DIR"
    cd "$ROOT_DIR" || exit
    poco_cost=$(( $(date +%s) - t0 ))
}

mkdir -p "$OUT_DIR" || exit
mkdir -p "$CACHE_DIR" || exit

build_libsodium
build_libuv
build_log4cplus
build_poco

global_end=$(date +%s)
global_cost=$((global_end - global_start))

echo
echo "Platform: $MY_PLATFORM"
echo "===> Build Type: $BUILD_TYPE"
echo "Cache dir: $CACHE_DIR"
echo "Out dir: $OUT_DIR"
echo "================ use time ================"
printf "%-15s : %4ss\n" "libsodium"   "$libsodium_cost"
printf "%-15s : %4ss\n" "libuv"       "$libuv_cost"
printf "%-15s : %4ss\n" "log4cplus"   "$log4cplus_cost"
printf "%-15s : %4ss\n" "poco"        "$poco_cost"
echo "-------------------------------------------"
printf "%-15s : %4ss\n" "sum"         "$global_cost"
echo "=========================================="

