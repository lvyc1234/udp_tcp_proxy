udp_tcp_proxy  |  点对点 UDP 端口转发
=====================================

Flutter 图形客户端 udp tcp proxy 的使用与构建说明见 client/README.md。
以下介绍 main 分支的命令行程序。

假设机器 B 上有一个只监听 127.0.0.1:5201 的 UDP 服务，机器 A 上有一个
需要访问它的客户端。两台机器分别运行 udp_tcp_proxy4，建立通道后，
A 上的客户端只需访问本机的 127.0.0.1:4567，就能与 B 上的服务交换数据。
服务端无需更改监听地址，客户端也无需实现打洞协议。

    机器 A（消费者）                            机器 B（生产者）
    UDP 客户端                                   已有 UDP 服务
        ↕ 本机 4567                                  ↕ 本机 5201
    udp_tcp_proxy4    ←── 点对点 UDP 通道 ──→    udp_tcp_proxy4
        端口 50000                                  端口 50001

4567、5201 是应用使用的端口。50000、50001 供两端代理通信，四个端口都能
通过配置修改。图中使用的 5201 只是示例端口，需要另行启动目标 UDP 服务。


一、当前能做什么
----------------

1. 双向转发 UDP 数据报
   消费者在本机监听，生产者把收到的数据发给指定的 UDP 服务。服务的回复
   沿原路返回客户端。每个进程读取一份配置，按数据报边界转发。
   明文和加密模式均可转发零字节数据报，客户端和服务可使用 IPv4 或 IPv6。

2. 通过 IPv4 打洞或在局域网内直连
   默认情况下，两端用 STUN 获取各自的外部映射地址和端口，再相互发送
   UDP 握手包。STUN 支持普通映射及 XOR 映射。即使服务器不支持额外的
   NAT 类型探测，程序也能用已取得的地址继续配对。应用流量直接在两端
   之间传输。程序没有中继回退机制，UDP 被阻断或映射不稳定时可能无法
   建立通道。NAT 分类仅供参考。默认由系统选路，也可以用 ipv4_addr_my
   指定网卡的本机 IPv4 地址。局域网内两台机器能直接互发 UDP 时，
   可在两端设置 ipv4_lan=1，跳过 STUN 探测，无需互联网。

3. 通过 IPv6 打洞建立跨网络的 UDP 直连
   两台机器可以位于不同网络。即使两端都有 IPv6 地址，NAT 或防火墙仍可能
   限制入站 UDP 流量。在一些网络测试工具标为 NAT2、NAT3 或 NAT4 的环境中，
   两端会主动向对方发送握手包，尝试打洞。IPv6 模式不通过 STUN 探测外部
   映射，能否直连取决于实际的地址和端口映射以及防火墙规则。
   代理之间走 IPv6 时，本机的客户端和目标服务仍可以使用 IPv4 回环地址。

4. 交换配对码或手动交换打洞地址
   使用相同的 pair_key 时，每端都会输出一行配对密文。双方交换密文后，
   程序核对角色和传输选项。启用数据加密时还会核对种子。代理启动后，
   访问端显示 peer-declared service，服务端显示 peer-declared listener。
   这些地址由对方在配对码中声明，仅供核对。
   手动模式下，将 pair_key 设为 not，只交换 Share this address with the
   peer 显示的打洞地址，例如 [fd42:1234:5678::2]:50001。手动模式无法
   从握手或回包中得知对方的业务地址。

5. 独立设置数据加密
   pair_key 用于交换配对信息。应用数据是否加密由 encrypt_type 决定。
   -1 表示明文，0 使用 libsodium 的密钥协商和 XChaCha20-Poly1305。
   选择 0 时必须设置 custom_agreed_key_gen=1，填写交叉对应的私有种子。

6. 查看两端运行状态
   控制台会显示地址探测、配对、打洞和代理创建情况。消费者和生产者的
   日志分别为 udp2udp_proxy_0.log 和 udp2udp_proxy_1.log。程序依次在
   ../log、../../log 中寻找日志目录，如两者都不存在则创建 ./log。
   启动时会清理同名旧日志。需要排查时先备份，并删除地址、密钥和种子。


二、用两台机器做一次 UDP 回显测试
---------------------------------

在 B 的 127.0.0.1:5201 启动 UDP 回显服务。将 config/60-config.txt
复制为 A 的 config/consumer.local.txt，将 config/61-config.txt 复制为
B 的 config/producer.local.txt。每台机器只需要自己的那份配置。

参数                         A（消费者）                 B（生产者）
is_producer                  0                           1
use_ipv6                     1                           1
ipv6_addr_my                 [fd42:1234:5678::1]         [fd42:1234:5678::2]
local_hole_port              50000                       50001
proxy_local_ip               127.0.0.1                   127.0.0.1
proxy_local_port             4567                        5201
udp_client_idle_ms           60000                       无需设置
reliable_type                -1                          -1
encrypt_type                 0                           0
custom_agreed_key_gen        1                           1

跨互联网连接时，两端分别填写各自网卡上的公网 IPv6 地址。表中的 fd42 地址
仅作示例，不能直接用于互联网通信。局域网测试可使用两端互通的本地 IPv6 地址。
同机测试可将两边的 ipv6_addr_my 都设为 [::1]，打洞端口需不同。
对端打洞地址取自配对码或手动输入，ipv6_addr_peer 不决定实际目的地址。

两端只填写各自的 proxy_local_ip 和 proxy_local_port。在 A 上，它们指定
本机供应用访问的监听地址和端口。在 B 上，它们决定实际的 UDP 转发目标。
A 的原样例使用 0.0.0.0，会监听所有 IPv4 接口。只供本机访问时按表中
所示填写 127.0.0.1。IPv4 和 IPv6 的 UDP 直通模式均忽略旧配置中的
remote_proxy_ip 和 remote_proxy_port，这两项都可以省略。

两端使用相同的私有 pair_key，另为两端分别准备不同的私有种子。
A 的 cryptor_seed_my 必须与 B 的 cryptor_seed_peer 相同，B 的
cryptor_seed_my 必须与 A 的 cryptor_seed_peer 相同。不要沿用示例值或程序中的测试默认值。

在解压后的程序目录分别执行以下命令，Windows 下程序名加 .exe。
从源码构建时，若当前位于工程根目录，程序路径应写作 ./build/udp_tcp_proxy4。

    A    ./udp_tcp_proxy4 ./config/consumer.local.txt
    B    ./udp_tcp_proxy4 ./config/producer.local.txt

使用密文配对时，通过可信渠道交换 begin 和 end 之间的一行，将对端文本粘贴到
本机提示处。看到 hole success! 以及 AddProxyNode success 后，在 A 上
向 127.0.0.1:4567 发送一条 UDP 消息。收到 B 回显的相同内容才表示转发
往返成功。单独出现 hole success! 只能确认代理间的握手成功。

如果使用 IPv4，请复制 config/40-config.txt 和 config/41-config.txt，
保留 use_ipv6=0，替换示例口令和种子。示例中的目标服务使用
127.0.0.1:8081。根据两端所在网络选择下面一种方式。

- 跨网络打洞时，省略 ipv4_lan 或设置 ipv4_lan=0，填写可用的 stun_addr。
  即使设置 pair_key=not，也会向 STUN 服务探测映射，最多尝试三轮。
- 仅在两端能直接互发 UDP 的局域网内使用 ipv4_lan=1。两端启用后，
  程序忽略 stun_addr，直接使用本机 IPv4 和实际绑定的 UDP 端口配对。
  仍需交换配对码或手动输入对方的地址和端口，再完成 UDP 握手。
  两种配对方式都能启用数据加密。ipv4_lan=1 不能与 use_ipv6=1 同时使用。

两端可以分别选择用于隧道通信的网卡。

- 省略 ipv4_addr_my、留空或设为 0.0.0.0 时，系统按路由选择出口。
  局域网直连会绑定默认路由对应的具体地址。没有默认路由时，程序只在
  有唯一可用的非回环 IPv4 地址时自动选择，否则会提示手动指定。
- 要指定网卡，将 ipv4_addr_my 设为该网卡当前分配的本机 IPv4 地址，
  无需附加端口。地址不可用时程序会报错退出，可更新地址或留空重试。
  仅在同机测试时使用 127.0.0.1。
- 探测、打洞和转发共用一个 UDP 套接字，本地端口由 local_hole_port
  指定，设为 0 或省略时自动分配。选择网卡不会修改 proxy_local_ip。

三、main 分支的运行和排查
--------------------------

- 当前只启用 start_udp2udp。UDP 模式要求 reliable_type=-1。TCP/KCP
  代码仍为实验性实现，更换配置不能切换到该模式。
- 可直接指定配置文件路径。省略参数时读取当前工作目录下的 config.txt。
  找不到该文件时进入本机明文自测。两个进程分别选择 0 和 1，由消费者
  监听 127.0.0.1:4567，生产者转发到 127.0.0.1:8081。
- 每个消费者同时服务一个来源 IP 和端口，其他客户端不能抢占。连续空闲
  udp_client_idle_ms 毫秒后，下一个客户端可以直接接入，无需重新配对。
  该值由消费者设置，必须为正整数，默认 60000。双向转发都会刷新计时。
  旧响应若迟于新客户端接入才到达，可能被送至新客户端，请按服务最长
  响应时间留足余量。空闲到期只清除映射，代理进程仍然监听。
- 看到 AddProxyNode failed 时检查本地地址和端口是否已被占用。握手成功后
  可按 Ctrl+C 退出，Linux 也可发 SIGTERM。程序会等待后台线程结束。
- v0.1.0 安装包仍保留首版行为。使用 main 的收发和资源释放修复需重新编译。
  在仓库根目录可用 Python 3 运行下列测试，无需外部 STUN 服务。各脚本
  分别检查双向转发与客户端切换、握手丢包与乱序、STUN 响应、IPv4 网卡
  选择与局域网直连，以及配置与配对。

    python3 tests/udp_loopback.py ./build/udp_tcp_proxy4 --rounds 3 --packets 1000
    python3 tests/udp_handshake.py ./build/udp_tcp_proxy4
    python3 tests/stun_loopback.py ./build/udp_tcp_proxy4
    python3 tests/ipv4_interface.py ./build/udp_tcp_proxy4
    python3 tests/config_loopback.py ./build/udp_tcp_proxy4

四、目录与构建
--------------

3rd/                         第三方依赖源码包和构建脚本
client/                      Flutter 图形客户端，详见 client/README.md
config/                      IPv4、IPv6 和实验性配置样例
third_party/                 依赖头文件、KCP 源码和静态库放置位置
udp_tcp_proxy4/examples/      程序入口、配置读取和配对过程
udp_tcp_proxy4/src/           STUN、打洞、代理节点、会话、异步收发和加密
udp_tcp_proxy4/utils/         IP 地址、套接字、线程及加密工具
CMakeLists.txt                CMake 构建入口
udp_tcp_proxy4.sln            Visual Studio 2022 解决方案

main 分支可直接在仓库根目录配置 CMake。init 分支和 v0.1.0 标签保留
首版目录结构，使用首版源码压缩包时请按该版本 README.md 中的路径构建。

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

2. 当前主程序只需 POCO 的 Foundation、Net 和 JSON 静态库。编译这些组件
   无需 OpenSSL。若另行编译 Crypto、NetSSL 或 JWT，再准备 OpenSSL 开发库。

3. Windows x64 请准备与 Debug 或 Release 对应的静态库，分别放到
   third_party/lib/windows_amd64_debug 和 third_party/lib/windows_amd64_release。
   Release 也兼容旧目录 third_party/lib/x64/Win/Release。

