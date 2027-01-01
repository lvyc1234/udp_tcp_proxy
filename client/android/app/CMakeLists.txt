cmake_minimum_required(VERSION 3.22.1)
project(udp_tcp_proxy_android LANGUAGES C CXX)

if(NOT ANDROID OR NOT UTP_BUILD_BRIDGE)
    message(FATAL_ERROR "Use the Android NDK toolchain and -DUTP_BUILD_BRIDGE=ON")
endif()

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(arch_arm64-v8a arm64)
set(arch_armeabi-v7a arm32)
set(arch_x86_64 amd64)
set(deps "${REPO}/third_party/lib/android_${arch_${ANDROID_ABI}}_release")
foreach(archive PocoNet PocoJSON PocoFoundation log4cplusS uv sodium)
    if(NOT EXISTS "${deps}/lib${archive}.a")
        message(FATAL_ERROR "Run bash scripts/build-android-bridge.sh ${ANDROID_ABI} from the repository root first. Missing lib${archive}.a")
    endif()
endforeach()

add_subdirectory("${REPO}" proxy-native)
# Use the feature checks for this NDK and ABI ahead of host-specific headers.
target_include_directories(udp_proxy_bridge BEFORE PRIVATE "${deps}/include")
