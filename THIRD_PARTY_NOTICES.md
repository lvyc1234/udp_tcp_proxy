# 第三方许可与来源

根目录的 [MITNC-1.0](LICENSE) 适用于本项目原创部分。下列代码、头文件、压缩包及其中的其他上游内容保留各自的版权声明和许可。根许可中的限制不追加到这些上游内容。

## 直接包含的代码

| 组件 | 在工程中的位置 | 许可 |
| --- | --- | --- |
| [KCP](https://github.com/skywind3000/kcp) | `udp_tcp_proxy4-cmake/third_party/kcp/ikcp.c` 和 `ikcp.h` | [MIT](LICENSES/KCP-MIT.txt)，Copyright (c) 2017 Lin Wei |
| [POCO Net](https://github.com/pocoproject/poco) | `udp_tcp_proxy4-cmake/udp_tcp_proxy4/include/poco_udp_server.h` 与 `src/poco_udp_server.cpp` 中源于 POCO 的部分 | [Boost Software License 1.0](LICENSES/poco-LICENSE.txt) |

POCO 的相关上游文件为 `Net/testsuite/src/UDPEchoServer.h` 和 `UDPEchoServer.cpp`。原版权声明如下。

> Copyright (c) 2005-2006, Applied Informatics Software Engineering GmbH. and Contributors.

## 随附的依赖

[3rd](3rd) 保存构建脚本读取的四份依赖源码包。[third_party/include](udp_tcp_proxy4-cmake/third_party/include) 包含对应头文件和生成的配置头文件。

| 依赖源码包 | 许可与附加声明 |
| --- | --- |
| [libsodium 1.0.20](https://github.com/jedisct1/libsodium) | [ISC](LICENSES/libsodium-LICENSE.txt) |
| [libuv 1.51.0](https://github.com/libuv/libuv) | [MIT](LICENSES/libuv-LICENSE.txt)、[其他来源](LICENSES/libuv-LICENSE-extra.txt)、[文档许可](LICENSES/libuv-LICENSE-docs.txt) |
| [log4cplus 2.1.2](https://github.com/log4cplus/log4cplus) | [按文件适用 BSD 2-Clause 或 Apache 2.0](LICENSES/log4cplus-LICENSE.txt)，另见 [threadpool](LICENSES/log4cplus-threadpool-COPYING.txt) 和 [Catch](LICENSES/log4cplus-catch-LICENSE.txt) |
| [POCO 1.14.2-all](https://github.com/pocoproject/poco) | [Boost Software License 1.0](LICENSES/poco-LICENSE.txt)，另见 [Data/SQLParser](LICENSES/poco-Data-SQLParser-LICENSE.txt) |

[LICENSES](LICENSES) 中的 KCP 许可取自[上游 LICENSE](https://github.com/skywind3000/kcp/blob/master/LICENSE)，其他声明摘自随附源码包。包内子组件的逐文件声明及许可文件一并保留，重新分发时请同时查阅。OpenSSL 由构建环境提供。

项目许可使用 [The Shop 发布的 MITNC-1.0 固定版本](https://github.com/the-shop/mitnc/blob/main/versions/MITNC-1.0/LICENSE)，按本项目填写版权信息。
