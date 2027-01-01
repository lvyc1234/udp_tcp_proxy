编译方法（以 Linux x86-64 Debug 为例，在仓库根目录执行）
1. 编译依赖
   (cd 3rd && bash build_3rd4.sh Debug)
2. 把生成的库目录复制到 third_party/lib。其他平台请替换为实际生成的目录名。
   mkdir -p third_party/lib
   cp -R 3rd/linux_amd64_debug third_party/lib/
3. 配置并编译主工程
   cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
   cmake --build build --parallel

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

