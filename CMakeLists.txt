cmake_minimum_required(VERSION 3.16)

# 单配置生成器在 project() 初始化工具链时可能默认选中 Debug。
get_property(multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(NOT multi_config AND NOT CMAKE_BUILD_TYPE AND NOT DEFINED ENV{CMAKE_BUILD_TYPE})
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type" FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release RelWithDebInfo MinSizeRel)
endif()

project(udp_tcp_proxy4 LANGUAGES C CXX)

set(target "udp_tcp_proxy4")
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set(THIRD_PARTY_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
if(WIN32)
    set(MY_PLATFORM windows)
elseif(ANDROID)
    set(MY_PLATFORM android)
elseif(APPLE)
    set(MY_PLATFORM macos)
elseif(UNIX)
    set(MY_PLATFORM linux)
else()
    message(FATAL_ERROR "Unsupported platform: ${CMAKE_SYSTEM_NAME}")
endif()

# 使用目标架构。Visual Studio 的宿主和目标处理器可能不同。
set(processor "${CMAKE_SYSTEM_PROCESSOR}")
if(MSVC AND CMAKE_CXX_COMPILER_ARCHITECTURE_ID)
    set(processor "${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}")
elseif(APPLE AND CMAKE_OSX_ARCHITECTURES MATCHES "^(arm64|x86_64)$")
    set(processor "${CMAKE_OSX_ARCHITECTURES}")
endif()
string(TOLOWER "${processor}" processor)
math(EXPR CPU_BITS "${CMAKE_SIZEOF_VOID_P} * 8")
if(processor MATCHES "^(aarch64|arm)")
    set(CPU_TYPE arm)
elseif(processor MATCHES "^(x86|amd64|x64|i[3-6]86)")
    set(CPU_TYPE amd)
else()
    message(FATAL_ERROR "Unknown CPU arch: ${processor}")
endif()

# 只链接程序直接使用的静态库，避免误选同目录中的其他版本和可选 POCO 组件。
set(lib_root "${THIRD_PARTY_DIR}/lib")
foreach(config IN ITEMS debug release)
    set(lib_dir "${lib_root}/${MY_PLATFORM}_${CPU_TYPE}${CPU_BITS}_${config}")
    if(NOT IS_DIRECTORY "${lib_dir}")
        if(MSVC AND CPU_TYPE STREQUAL "amd" AND CPU_BITS EQUAL 64 AND config STREQUAL "release"
                AND IS_DIRECTORY "${lib_root}/x64/Win/Release")
            set(lib_dir "${lib_root}/x64/Win/Release")
        elseif(APPLE AND IS_DIRECTORY "${lib_root}/darwin_${CPU_TYPE}${CPU_BITS}_${config}")
            set(lib_dir "${lib_root}/darwin_${CPU_TYPE}${CPU_BITS}_${config}")
        endif()
    endif()
    set(${config}_dir "${lib_dir}")
    set(poco_suffix "")
    set(log_suffix "S")
    if(MSVC)
        set(poco_suffix "mt")
    endif()
    if(config STREQUAL "debug")
        string(APPEND poco_suffix "d")
        string(APPEND log_suffix "D")
    endif()

    set(prefix "${lib_dir}/${CMAKE_STATIC_LIBRARY_PREFIX}")
    set(ext "${CMAKE_STATIC_LIBRARY_SUFFIX}")
    set(log_lib "${prefix}log4cplus${log_suffix}${ext}")
    if(NOT MSVC AND NOT EXISTS "${log_lib}" AND EXISTS "${prefix}log4cplus${ext}")
        set(log_lib "${prefix}log4cplus${ext}")
    endif()
    set(${config}_libs
        "${prefix}PocoNet${poco_suffix}${ext}"
        "${prefix}PocoJSON${poco_suffix}${ext}"
        "${prefix}PocoFoundation${poco_suffix}${ext}"
        "${log_lib}"
        "${lib_dir}/libuv${ext}"
        "${lib_dir}/libsodium${ext}")
endforeach()

if(NOT multi_config)
    string(TOLOWER "${CMAKE_BUILD_TYPE}" config)
    if(config STREQUAL "debug")
        set(LIB_DIR "${debug_dir}")
    else()
        set(LIB_DIR "${release_dir}")
    endif()
    if(NOT IS_DIRECTORY "${LIB_DIR}")
        message(FATAL_ERROR "Missing dependency directory: ${LIB_DIR}")
    endif()
    message(STATUS "LIB_DIR = ${LIB_DIR}")
endif()

# ------------------------------------------------------------
# 项目源码
# ------------------------------------------------------------
file(GLOB_RECURSE PROJECT_SOURCES CONFIGURE_DEPENDS     # 递归收集项目源码文件
    udp_tcp_proxy4/src/*.cpp
    udp_tcp_proxy4/utils/*.cpp
)
# ------------------------------------------------------------
# 可执行文件
# ------------------------------------------------------------
add_executable(${target}                                 # 定义可执行程序 udp_tcp_proxy4
    udp_tcp_proxy4/examples/main.cpp                     # 主入口文件 main.cpp
    ${PROJECT_SOURCES}                                   # 加入项目所有源文件
)

# ------------------------------------------------------------
# 添加三方库
# ------------------------------------------------------------
# kcp（静态库）
add_library(kcp STATIC                                 # 定义一个静态库 kcp
    ${THIRD_PARTY_DIR}/kcp/ikcp.c                      # 指定源文件 ikcp.c
)
target_include_directories(kcp                         # 给目标 kcp 添加 include 路径
    PUBLIC
        ${THIRD_PARTY_DIR}/kcp                         # 使外部可引用 KCP 头文件
)

# 设置头文件目录
target_include_directories(${target}
    PRIVATE
        udp_tcp_proxy4/include
        udp_tcp_proxy4/utils
        ${THIRD_PARTY_DIR}/kcp
        ${THIRD_PARTY_DIR}/include/sodium
        ${THIRD_PARTY_DIR}/include/libuv
        # ${THIRD_PARTY_DIR}/include/log4cplus
        ${THIRD_PARTY_DIR}/include
)

target_compile_definitions(${target} PRIVATE POCO_STATIC POCO_NO_AUTOMATIC_LIBS)
target_link_libraries(${target} PRIVATE
    "$<$<CONFIG:Debug>:${debug_libs}>"
    "$<$<NOT:$<CONFIG:Debug>>:${release_libs}>"
    kcp)

if(WIN32)
    target_link_libraries(${target} PRIVATE ws2_32 iphlpapi userenv psapi shell32 dbghelp)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(${target} PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_link_libraries(${target} PRIVATE rt)
    endif()
endif()

# other
# cmake -DCMAKE_BUILD_TYPE=debug ..
# cmake -DCMAKE_BUILD_TYPE=debug -DBUILD_SHARED_LIBS=OFF ..
# make -j$(nproc)


# termux
# sodium
# ./configure --enable-debug --disable-shared CFLAGS="-O0 -g -Dmemset_explicit=memset"
# make -j$(nproc)
# ll src/libsodium/.libs/libsodium.a
# log4cplus
# ./configure  CXXFLAGS="-g -O0" --disable-shared --enable-static LDFLAGS=""
# make -j$(nproc)
# cp .libs/liblog4cplus.a ./third_party/lib/linux_arm64_debug
# libuv
# cmake -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=OFF ..
# make -j$(nproc)
# cp ./libuv.a ./third_party/lib/linux_arm64_debug


