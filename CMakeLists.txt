cmake_minimum_required(VERSION 3.16)

project(udp_tcp_proxy4 LANGUAGES C CXX)

set(target "udp_tcp_proxy4")
set(MY_BUILD_TYPE "release")

# ------------------------------------------------------------
# 基础设置
# ------------------------------------------------------------
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# set(CMAKE_POSITION_INDEPENDENT_CODE OFF) # 禁用 -fPIC
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(NOT CMAKE_BUILD_TYPE)
    set(valid_build_types Debug Release RelWithDebInfo MinSizeRel)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "" FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS ${valid_build_types})
endif()

if(CMAKE_BUILD_TYPE MATCHES "[Dd]ebug")               # 当构建类型是 Debug 时执行以下配置
    set(MY_BUILD_TYPE debug)
    message(STATUS "debug build: enabling -g -O0")   # 打印一条提示消息
    set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} -O0 -g -fno-inline")  # Debug 模式关闭优化并启用调试符号，关闭 inline
    set(CMAKE_C_FLAGS_DEBUG   "${CMAKE_CXX_FLAGS_DEBUG} -g -O0")              # C 同上
else()
    message(STATUS "release build: enabling -g -O2")   # 打印一条提示消息
    set(CMAKE_CXX_FLAGS_RELEASE "-O2 -g")
    set(MY_BUILD_TYPE release)
endif()

# ------------------------------------------------------------
# 定义third_party 路径
# ------------------------------------------------------------
set(THIRD_PARTY_DIR ${CMAKE_SOURCE_DIR}/third_party)    # 设置第三方库路径 third_party

# ------------------------------------------------------------
# 初始化三方库路径
# ------------------------------------------------------------
# 平台判断
set(MY_PLATFORM "")
if (WIN32)
    set(MY_PLATFORM windows)
elseif (ANDROID)
    set(MY_PLATFORM android)
elseif (APPLE)
    set(MY_PLATFORM macos)
elseif (UNIX)
    set(MY_PLATFORM linux)
else()
    message(FATAL_ERROR "Unsupported platform: ${CMAKE_SYSTEM_NAME}")
endif()

# 系统架构判断
if (CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(CPU_BITS "64")
else()
    set(CPU_BITS "32")
endif()
if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
    set(CPU_TYPE arm)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "arm|armv7")
    set(CPU_TYPE arm)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|amd64")
    set(CPU_TYPE amd)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "i386|i686|x86")
    set(CPU_TYPE amd)
else()
    message(FATAL_ERROR "Unknown CPU arch: ${CMAKE_SYSTEM_PROCESSOR}")
endif()

set(LIB_DIR ${THIRD_PARTY_DIR}/lib/${MY_PLATFORM}_${CPU_TYPE}${CPU_BITS}_${MY_BUILD_TYPE})
if (NOT EXISTS "${LIB_DIR}")
    message(FATAL_ERROR "Not supported in the current environment LIB_DIR not exist: ${LIB_DIR}")
endif()
message(STATUS "LIB_DIR = ${LIB_DIR}")


link_directories(${LIB_DIR})

# ------------------------------------------------------------
# 项目源码
# ------------------------------------------------------------
file(GLOB_RECURSE PROJECT_SOURCES                       # 递归收集项目源码文件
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
message(STATUS "include = ${THIRD_PARTY_DIR}/include/libuv")

# 添加三方库
if (WIN32)
    file(GLOB THIRD_LIBS "${LIB_DIR}/*.lib")
else()
    file(GLOB THIRD_LIBS "${LIB_DIR}/*.a")
endif()

if(CMAKE_BUILD_TYPE MATCHES "[Dd]ebug")
    # Poco Debug库后缀是d
    set(POCO_LIB_SUFFIX "d")
else()
    # Poco Release库无后缀
    set(POCO_LIB_SUFFIX "")
endif()

set(POCO_LIBS
    PocoZip${POCO_LIB_SUFFIX}
    PocoXML${POCO_LIB_SUFFIX}
    PocoUtil${POCO_LIB_SUFFIX}
    PocoRedis${POCO_LIB_SUFFIX}
    PocoPrometheus${POCO_LIB_SUFFIX}
    PocoNetSSL${POCO_LIB_SUFFIX}
    PocoNet${POCO_LIB_SUFFIX}
    PocoMongoDB${POCO_LIB_SUFFIX}
    PocoJWT${POCO_LIB_SUFFIX}
    PocoJSON${POCO_LIB_SUFFIX}
    PocoEncodings${POCO_LIB_SUFFIX}
    PocoDataSQLite${POCO_LIB_SUFFIX}
    PocoData${POCO_LIB_SUFFIX}
    PocoCrypto${POCO_LIB_SUFFIX}
    PocoActiveRecord${POCO_LIB_SUFFIX}
    PocoFoundation${POCO_LIB_SUFFIX}  # 核心库，放最后
)
message(STATUS "POCO_LIB_SUFFIX = ${POCO_LIB_SUFFIX}")

target_link_libraries(udp_tcp_proxy4 
    PRIVATE
        ${THIRD_LIBS}
        ${POCO_LIBS}
        kcp
)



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


