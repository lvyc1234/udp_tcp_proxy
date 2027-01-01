# udp_tcp_proxy

用 C++17 编写的点对点 UDP 代理。两台机器各运行一个 `udp_tcp_proxy4` 进程，客户端向本地端口发送数据，另一端将数据交给已有的 UDP 服务，再把响应送回客户端。

```text
机器 A · 消费者                                        机器 B · 生产者

UDP 客户端 ⇄ 127.0.0.1:4567 ⇄ 代理 A  ←── UDP ──→  代理 B ⇄ 127.0.0.1:5201
                              :50000                 :50001      UDP 服务
```

图中 `4567` 是客户端访问的端口，`5201` 是目标服务的端口。`50000` 和 `50001` 用于两个代理之间的通信。IPv4 模式使用 STUN 探测外部映射地址并尝试 UDP 打洞。IPv6 模式可以在同一局域网内使用两端互通的本地地址。

> **v0.1.0 是实验性源码版本。** [程序入口](udp_tcp_proxy4-cmake/udp_tcp_proxy4/examples/main.cpp) 当前调用 `start_udp2udp`。仓库包含 TCP/KCP 代码，尚未启用对应入口，单独更换配置文件无法切换模式。连接结束后可能有资源未及时释放，尚未复现或定位。

## 构建

### Linux x86-64

需要 Bash、unzip、Make、C/C++17 编译器、CMake 3.16 或更高版本，以及 OpenSSL 开发文件。Debian 或 Ubuntu 可先安装 `build-essential cmake unzip libssl-dev`。

在仓库根目录执行以下命令。第一次构建会从 [3rd](3rd) 解压并编译 libsodium、libuv、log4cplus 和 POCO，KCP 随主工程编译。

```bash
(cd 3rd && bash build_3rd4.sh Debug)
mkdir -p udp_tcp_proxy4-cmake/third_party/lib
cp -R 3rd/linux_amd64_debug udp_tcp_proxy4-cmake/third_party/lib/

cd udp_tcp_proxy4-cmake
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel
```

生成的程序为 `build/udp_tcp_proxy4`。依赖脚本默认构建 Debug，主工程默认构建 Release，建议像上面一样显式指定。切换到 Release 时，两条构建命令中的 `Debug` 和复制路径中的 `_debug` 要一并替换为 `Release` 和 `_release`。Linux ARM64 对应目录为 `linux_arm64_debug`。

### 其他环境

- **Windows** 可用 Visual Studio 2022 打开 [udp_tcp_proxy4.sln](udp_tcp_proxy4-cmake/udp_tcp_proxy4.sln)。设置 `OPENSSL_ROOT_DIR`，准备与所选配置匹配的静态库。x64 Debug 默认从 `third_party/lib/windows_amd64_debug` 读取，x64 Release 从 `third_party/lib/x64/Win/Release` 读取。
- **Termux** 的依赖目录通常使用 `android_arm64_debug`。如果找不到 `__cxa_init_primary_exception` 等符号，请检查 libc++ 版本。原始编译笔记见 [readme.txt](readme.txt)。
- **macOS** 的依赖脚本生成 `darwin_*` 目录，而 CMake 查找 `macos_*`。复制时请按 CMake 显示的 `LIB_DIR` 命名。

## 在局域网测试双端转发

下面使用 [60-config.txt](udp_tcp_proxy4-cmake/config/60-config.txt) 和 [61-config.txt](udp_tcp_proxy4-cmake/config/61-config.txt)。先确认两台机器的网卡都有可互通的本地 IPv6 地址，且机器 B 上已有一个可响应请求的 UDP 服务。示例使用 `fd42:1234:5678::1` 和 `fd42:1234:5678::2` 作为占位地址，程序会检查本机网卡，请按实际地址填写。

### 1. 准备各自的配置

在两台机器的 `udp_tcp_proxy4-cmake` 目录中，分别复制对应的配置文件。文件名以 `.local.txt` 结尾的副本已加入 Git 忽略列表。

```bash
# 机器 A
cp config/60-config.txt config/consumer.local.txt

# 机器 B
cp config/61-config.txt config/producer.local.txt
```

编辑副本。下表把 A 的代理限制在本机回环地址，原示例中的 `0.0.0.0` 会监听所有 IPv4 接口。

| 配置项 | 机器 A · 消费者 | 机器 B · 生产者 |
| --- | --- | --- |
| `is_producer` | `0` | `1` |
| `use_ipv6` | `1` | `1` |
| `ipv6_addr_my` | `[fd42:1234:5678::1]` | `[fd42:1234:5678::2]` |
| `ipv6_addr_peer` | `[fd42:1234:5678::2]` | `[fd42:1234:5678::1]` |
| `local_hole_port` | `50000` | `50001` |
| `proxy_local_ip` / `proxy_local_port` | `127.0.0.1` / `4567` | `127.0.0.1` / `5201` |
| `remote_proxy_ip` / `remote_proxy_port` | `127.0.0.1` / `5201` | `127.0.0.1` / `4567` |
| `reliable_type` | `-1` | `-1` |
| `encrypt_type` / `custom_agreed_key_gen` | `0` / `1` | `0` / `1` |

两端将 `pair_key` 改成同一个私有值，用于交换配对信息。再分别为 A 和 B 选择两个不同的私有种子。A 的 `cryptor_seed_my` 填入 B 的 `cryptor_seed_peer`，B 的 `cryptor_seed_my` 同样填入 A 的 `cryptor_seed_peer`。示例值均为公开占位符。

### 2. 启动并配对

```bash
# 机器 A
./build/udp_tcp_proxy4 ./config/consumer.local.txt

# 机器 B
./build/udp_tcp_proxy4 ./config/producer.local.txt
```

请显式传入文件名包含 `.txt` 的配置路径。省略参数时，程序可能进入内部测试模式，或读取 `./config.txt` 后直接返回。

两端各自打印一段由 `begin` 和 `end` 包围的文本。通过可信渠道交换中间那一行，将对端的文本粘贴到本机提示处并回车。两端出现 `hole success!` 后，等待 `AddProxyNode success`。

### 3. 验证服务

在 A 上用目标服务的 UDP 客户端访问 `127.0.0.1:4567`。例如，若 B 上的 `127.0.0.1:5201` 是 UDP 回显服务，A 应收到原样返回的数据。打洞成功只说明两个代理建立了通道，收到目标服务的响应才能确认往返转发成功。

## 其他模式与排查

| 现象或需求 | 处理方式 |
| --- | --- |
| 使用 IPv4 | 从 `config/40-config.txt` 和 `41-config.txt` 复制配置，选择可用的 `stun_addr`。两端都将 `reliable_type` 改为 `-1`，并按上文设置成对的私有种子和 `custom_agreed_key_gen=1`。原值 `reliable_type=0` 会进入尚未完成的 UDP/KCP 分支。 |
| `ipv6_addr_my not in local ipv6 list` | 手动填写已分配给启用的非回环网卡的本地 IPv6 地址。首版请勿依赖自动地址探测。 |
| `pair fail` | 检查两端角色是否相反，配对值和传输模式是否一致，两个种子是否交叉对应。 |
| `hole fail` | 检查对端地址和 UDP 端口的可达性。IPv4 下还要考虑 NAT 类型，并非所有网络都能打洞成功。 |
| 找不到 `PocoNetSSL`、`PocoJWT` 或 `PocoCrypto` | 确认安装了 OpenSSL 开发文件，重新构建 POCO，检查静态库目录及 Debug 后缀。 |

首版的 UDP 加密路径仍有占位实现，日志可能包含密钥或地址。请仅在受控环境测试，避免发送敏感数据。反馈连接释放问题时，请附操作系统、两端角色、复现步骤和断开前后的资源变化，先从日志中删除密钥、种子、配对信息及真实地址。

## 分支与许可

- [main](https://github.com/lvyc1234/udp_tcp_proxy/tree/main) 用于后续开发。[init](https://github.com/lvyc1234/udp_tcp_proxy/tree/init) 保留 [v0.1.0](https://github.com/lvyc1234/udp_tcp_proxy/releases/tag/v0.1.0) 的初始源码快照。
- 原创部分采用 [MIT + NO CLAUDE License（MITNC-1.0）](LICENSE)，标识符为 `LicenseRef-MITNC-1.0`。第三方代码和依赖沿用各自许可，详见[第三方声明](THIRD_PARTY_NOTICES.md)。
