# udp_tcp_proxy

用 C++17 编写的点对点 UDP 代理。两台机器各运行一个 `udp_tcp_proxy4` 进程，客户端向本地端口发送数据，另一端将数据交给已有的 UDP 服务，再把响应送回客户端。

使用图形界面请看 [udp tcp proxy · Flutter 客户端](client/README.md)。下文介绍命令行程序的构建、配置和运行。

```text
机器 A · 消费者                                        机器 B · 生产者

UDP 客户端 ⇄ 127.0.0.1:4567 ⇄ 代理 A  ←── UDP ──→  代理 B ⇄ 127.0.0.1:5201
                              :50000                 :50001      UDP 服务
```

图中 `4567` 是客户端访问的端口，`5201` 是目标服务的端口。`50000` 和 `50001` 用于两个代理之间的通信。IPv4 默认使用 STUN 探测外部映射并尝试 UDP 打洞。在两台设备能互通的局域网内，可启用 IPv4 直连，跳过 STUN。IPv6 也支持跨互联网打洞。

> **本文对应 `main`。** [v0.1.0 的安装包](https://github.com/lvyc1234/udp_tcp_proxy/releases/tag/v0.1.0) 保留首版行为。要使用最新的握手、转发和资源回收改进，请从 `main` 构建。当前[程序入口](udp_tcp_proxy4/examples/main.cpp)只启用 UDP 双向转发，仓库中的 TCP/KCP 入口尚未启用。

## 主要功能

| 功能 | 当前行为 |
| --- | --- |
| UDP 双向转发 | 访问端监听本地 UDP 端口，服务端把数据交给已有的 UDP 服务，响应沿原路返回。明文和加密模式都保留数据报边界，包括零字节数据报。 |
| IPv4 NAT 探测与打洞 | 默认由系统选路，也可用 `ipv4_addr_my` 绑定指定网卡的本机 IPv4。STUN 支持普通映射和 XOR 映射，取得映射即可配对，NAT 分类仅供参考。STUN 服务器不转发应用流量，打洞失败时没有中继回退。 |
| IPv4 局域网直连 | 两端设为 `ipv4_lan=1` 时直接交换网卡地址和 UDP 端口，无需 STUN 或互联网。支持配对码和手动配对，两种方式均可启用数据加密。 |
| IPv6 UDP 打洞与直连 | 两端可跨互联网连接。在网络测试显示为 NAT2、NAT3 或 NAT4 的环境中，双方可互发 UDP 握手包，尝试建立点对点直连。应用侧仍可使用 IPv4 回环地址。 |
| 两种配对方式 | 两端使用相同的 `pair_key` 交换配对密文，或设为 `not` 后只交换打洞地址和端口。两种方式都无需填写对方的业务地址。 |
| 可选的数据加密 | `encrypt_type=-1` 表示明文，`0` 使用 libsodium 的 XChaCha20-Poly1305。启用加密时须设置 `custom_agreed_key_gen=1` 和两端约定的种子。 |
| 运行日志 | 两端分别记录地址探测、握手和会话状态。日志文件为 `udp2udp_proxy_0.log` 和 `udp2udp_proxy_1.log`，重启会清理同名旧日志。 |

**每个消费者同时服务一个客户端**，由来源 IP 和端口共同标识。首个成功转发的请求建立映射，后续请求和代理发回的响应都会刷新空闲时间。其他来源在此期间会被忽略。连续空闲 60 秒后，下一个客户端可接入，双方无需重新配对。

消费者可设置 `udp_client_idle_ms`，单位为毫秒，必须是正整数，默认 `60000`。它只控制客户端映射，不关闭代理通道。数据报中没有客户端编号，切换后才到达的旧响应可能送到新客户端。请把超时设得比服务可能的最长响应时间更长。详见 [readme.txt](readme.txt)。

## 获取程序

在 [Releases](https://github.com/lvyc1234/udp_tcp_proxy/releases) 中选择与操作系统和 CPU 架构匹配的附件，解压后使用随包的 `config/`。预编译程序位于解压目录，执行下文命令时将程序路径 `./build/udp_tcp_proxy4` 换为 `./udp_tcp_proxy4`，Windows 使用 `.\udp_tcp_proxy4.exe`。

以下构建命令适用于 `main`。使用 [v0.1.0 的原始源码包](https://github.com/lvyc1234/udp_tcp_proxy/blob/v0.1.0/README.md) 时，CMake 工程仍在首版的子目录中。

## 构建

### Linux x86-64

需要 Bash、unzip、Make、C 和 C++17 编译器，以及 CMake 3.16 或更高版本。Debian 或 Ubuntu 可先安装 `build-essential cmake unzip`。转发程序只链接 POCO 的 Foundation、Net 和 JSON 组件，编译这些组件无需 OpenSSL。

在仓库根目录执行以下命令。第一次构建会从 [3rd](3rd) 解压并编译 libsodium、libuv、log4cplus 和 POCO，KCP 随主工程编译。

```bash
(cd 3rd && bash build_3rd4.sh Debug)
mkdir -p third_party/lib
cp -R 3rd/linux_amd64_debug third_party/lib/

cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel
```

生成的程序为 `build/udp_tcp_proxy4`。依赖脚本默认构建 Debug，主工程默认构建 Release，建议像上面一样显式指定。切换到 Release 时，两条构建命令中的 `Debug` 和复制路径中的 `_debug` 要一并替换为 `Release` 和 `_release`。Linux ARM64 对应目录为 `linux_arm64_debug`。

### 其他环境

- **Windows** 可用 Visual Studio 2022 打开 [udp_tcp_proxy4.sln](udp_tcp_proxy4.sln)。准备与配置匹配的静态库，x64 Debug 使用 `third_party/lib/windows_amd64_debug`，x64 Release 使用 `third_party/lib/windows_amd64_release`，也兼容 `third_party/lib/x64/Win/Release`。
- **Termux** 的依赖目录通常使用 `android_arm64_debug`。如果找不到 `__cxa_init_primary_exception` 等符号，请检查 libc++ 版本。编译笔记见 [readme.txt](readme.txt)。
- **macOS** 可保留脚本生成的 `darwin_*` 目录名。CMake 优先查找 `macos_*`，找不到时使用 `darwin_*`。

## 使用 IPv4 和选择网卡

访问端复制 [40-config.txt](config/40-config.txt)，服务端复制 [41-config.txt](config/41-config.txt)。保留 `use_ipv6=0`，更换示例配对口令和种子。示例中访问端监听 UDP 端口 `4567`，服务端将请求转发到本机的 `127.0.0.1:8081`。启动和配对步骤同下文。

| 连接场景 | 两端的设置 | 交换的地址 |
| --- | --- | --- |
| 跨网络打洞（默认） | 省略 `ipv4_lan` 或设为 `0`，填写可用的 `stun_addr`。即使使用 `pair_key=not` 也会探测映射，最多尝试三轮。 | STUN 返回的外部映射地址和端口 |
| 局域网内的两台设备可以直接互发 UDP | 两端都设置 `ipv4_lan=1`。程序忽略 `stun_addr`，不会查询或连接 STUN 服务。 | 本机网卡的 IPv4 和实际绑定的 UDP 端口 |

局域网直连仍需双方交换配对码或手动输入对方的地址，再完成 UDP 握手。两种配对方式均可启用数据加密。直连仅适用于 `use_ipv6=0`。如果两台机器之间启用了访客网络隔离或防火墙拦截了 UDP，握手仍可能失败。

- 省略 `ipv4_addr_my`、留空或设为 `0.0.0.0` 时，程序由系统选路。STUN 模式绑定通配地址。局域网直连模式会绑定默认路由对应的具体地址。没有默认路由时，仅在本机有唯一可用的非回环 IPv4 地址时自动选用它。
- 要**指定网卡**，将 `ipv4_addr_my` 设为该网卡当前分配的本机 IPv4 地址，无需端口。指定的地址不可用时程序会报错退出。仅在同机测试时使用 `127.0.0.1`。
- `local_hole_port` 指定两端代理各自使用的 UDP 端口，设为 `0` 或省略时由系统分配。地址探测、握手和隧道转发共用同一个 UDP 套接字。

**业务地址与网卡选择互相独立。** `proxy_local_ip` 和 `proxy_local_port` 在访问端决定应用的本机入口，在服务端决定实际转发目标。只供本机应用访问时，建议将访问端的 `proxy_local_ip` 设为 `127.0.0.1`。当前 UDP 模式忽略旧配置中的 `remote_proxy_ip` 和 `remote_proxy_port`，IPv4 和 IPv6 均可省略这两项。

## 通过 IPv6 测试双端转发

即使两台机器都有公网 IPv6 地址，路由器或防火墙也可能拦截对方主动发来的第一个 UDP 包。打洞时，两端都从各自绑定的 UDP 端口向对方发包，让后续报文有机会作为返回流量通过。能否直连取决于双方的地址映射、端口映射和防火墙规则。

下面使用 [60-config.txt](config/60-config.txt) 和 [61-config.txt](config/61-config.txt)。先在机器 B 上启动能响应请求的 UDP 服务，再根据网络环境填写两端的 `ipv6_addr_my`。

- **跨互联网连接**时，两端分别填写各自网卡上的公网 IPv6 地址。表中的 `fd42:…` 地址仅作示例，不能直接用于互联网通信。
- **局域网测试**时，可使用两端之间有路由的本地 IPv6 地址。

### 1. 准备各自的配置

在两台机器上分别进入仓库根目录，复制对应的配置文件。文件名以 `.local.txt` 结尾的副本已加入 Git 忽略列表。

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
| `local_hole_port` | `50000` | `50001` |
| `proxy_local_ip` / `proxy_local_port` | `127.0.0.1` / `4567` | `127.0.0.1` / `5201` |
| `udp_client_idle_ms` | `60000` | 无需设置 |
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

可以指定任意扩展名的配置文件。省略参数时先读取当前工作目录的 `./config.txt`。没有该文件时，程序进入本机明文自测，分别输入 `0` 和 `1` 选择消费者和生产者。自测使用 `127.0.0.1:4567` 访问 `127.0.0.1:8081`，需要自行运行目标 UDP 服务。

- 使用配对密文时，通过可信渠道交换 `begin` 和 `end` 之间的一行十六进制文本，将对端的文本粘贴到本机提示处并回车。启动成功后，访问端的 `peer-declared service` 和服务端的 `peer-declared listener` 分别显示对方在配对码中声明的业务地址，仅供核对。
- 使用 `pair_key=not` 时，只交换 `Share this address with the peer` 后的打洞地址，按提示输入对方的 `[IPv6]:端口` 或 `IPv4:端口`。手动配对不会获取对方的业务地址。

两端出现 `hole success!` 后，等待 `AddProxyNode success`。

### 3. 验证服务

在 A 上用目标服务的 UDP 客户端访问 `127.0.0.1:4567`。例如，若 B 上的 `127.0.0.1:5201` 是 UDP 回显服务，A 应收到原样返回的数据。打洞成功只说明两个代理建立了通道，收到目标服务的响应才能确认往返转发成功。

握手成功后，可以按 Ctrl+C 退出。Linux 上也可发送 `SIGTERM`，程序会停止收发、释放套接字并等待后台线程退出。

### 4. 运行本机回归测试

准备好从 `main` 编译的程序和 Python 3，在仓库根目录执行以下命令。

```bash
python3 tests/udp_loopback.py ./build/udp_tcp_proxy4 --rounds 3 --packets 1000
python3 tests/udp_handshake.py ./build/udp_tcp_proxy4
python3 tests/stun_loopback.py ./build/udp_tcp_proxy4
python3 tests/ipv4_interface.py ./build/udp_tcp_proxy4
python3 tests/config_loopback.py ./build/udp_tcp_proxy4
```

这些测试只使用本机回环地址，Windows 下将程序路径替换为实际的 `.exe` 文件。

- [双向转发](tests/udp_loopback.py)使用 `::1` 建立通道，分别用 IPv4 和 IPv6 模拟客户端及服务，覆盖明文、加密、空数据报、连续变长报文、空闲后更换客户端和端口占用。`--packets` 指定每轮 IPv4 业务测试中每种模式追加的 1200 字节报文数量。
- [握手](tests/udp_handshake.py)模拟丢包、乱序、旧端确认和握手后立即发送首包。建立通道后的前三秒内，程序会过滤与本次握手完全相同的控制报文。明文应用应避免在此期间发送完全相同的十字节内容。
- [STUN](tests/stun_loopback.py)在本机模拟六种服务响应，检查映射、超时重试和 NAT 分类。
- [IPv4 网卡选择与局域网直连](tests/ipv4_interface.py)检查系统选路、指定来源地址和无效地址报错，并在跳过 STUN 的情况下分别验证配对码、手动地址、明文和加密的双向转发。
- [配置与配对](tests/config_loopback.py)检查 UTF-8 BOM、手工地址、配对文本和错误端口。

## 其他模式与排查

| 现象或需求 | 处理方式 |
| --- | --- |
| `ipv4_addr_my is unavailable` | 检查指定网卡是否启用、地址是否变化。更新为该网卡当前的本机 IPv4，或清空 `ipv4_addr_my` 恢复系统选路。 |
| `Cannot select an IPv4 LAN address` | 系统没有可用的默认路由，且无法确定唯一的本机地址。将 `ipv4_addr_my` 设为能与对方互通的本机网卡 IPv4 地址。 |
| `ipv6_addr_my not in local ipv6 list` | 为两端分别填写实际网卡地址。单机测试也可将两端都设为 `[::1]` 并使用不同的打洞端口。手动设置时不会访问地址查询服务。实际对端地址由配对信息或手动输入决定。 |
| `AddProxyNode failed` | 检查消费者的本地监听地址和端口是否被占用。只有本机的业务端口和隧道端口都开始接收后，本机才会报告代理创建成功。 |
| 更换客户端后没有响应 | 停止原客户端的请求，等待双向通信空闲超过 `udp_client_idle_ms`，再由新客户端发送。 |
| `pair fail` | 检查两端角色是否相反，配对值和传输模式是否一致。开启数据加密时，确认两个种子交叉对应。 |
| `hole fail` | 确认两端都已开始打洞，并检查对端地址、UDP 端口和防火墙规则。IPv6 模式不通过 STUN 探测外部映射，若经过 NAT 后的实际地址或端口与配对信息不一致，打洞可能失败。 |
| 找不到静态库 | 检查 CMake 输出的 `LIB_DIR`，确认目录中的库与目标架构、Debug 或 Release 配置一致。 |

反馈问题时，请附上操作系统、程序版本、两端角色、复现步骤和断开前后的资源变化。请先从日志中删除真实地址、密钥、种子和配对信息。

## 分支与许可

- [main](https://github.com/lvyc1234/udp_tcp_proxy/tree/main) 用于后续开发。[init](https://github.com/lvyc1234/udp_tcp_proxy/tree/init) 保留 [v0.1.0](https://github.com/lvyc1234/udp_tcp_proxy/releases/tag/v0.1.0) 的初始源码快照。
- 原创部分采用 [MIT + NO CLAUDE License（MITNC-1.0）](LICENSE)，标识符为 `LicenseRef-MITNC-1.0`。第三方代码和依赖沿用各自许可，详见[第三方声明](THIRD_PARTY_NOTICES.md)。
