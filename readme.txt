编译方法
1. 在../3rd目录运行脚本build_3rd4.sh
2. 将生成的platform_arch_bits_buildtype(例如：android_arm64_debug、linux_amd64_debug、darwin_arm64_release)文件夹复制到udp_tcp_proxy4-cmake/third_party/lib目录下
3. 在udp_tcp_proxy4-cmake/build目录下使用命令cmake -DCMAKE_BUILD_TYPE=Debug ..
4. 然后make -j$(nproc)


编译注意事项
============

1. Termux 环境中，如果链接报错 undefined symbol: __cxa_init_primary_exception 或
   std::exception_ptr::__from_native_exception_pointer(void*)，说明系统
   libc++ 包版本过旧，需要升级:
     apt install libc++ -y

   原因是 clang 头文件会生成对这两个较新异常处理符号的调用，但旧版
   libc++_shared.so 中没有导出它们。

2. 编译前必须先安装 OpenSSL 开发库，否则 Poco 的 Crypto、
   NetSSL、JWT 组件不会被编译（Termux 已自带无需安装），导致链接时报错：
     /usr/bin/ld: cannot find -lPocoNetSSLd
     /usr/bin/ld: cannot find -lPocoJWTd
     /usr/bin/ld: cannot find -lPocoCryptod

   安装命令：
     apt install libssl-dev -y

