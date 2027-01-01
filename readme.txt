udp_tcp_proxy  |  点对点 UDP 端口转发
=====================================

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
   沿原路返回客户端。每个进程从一个 .txt 文件读取一组转发参数。

2. 使用 IPv4 探测 NAT 并尝试打洞
   两端用 STUN 获取各自的外部映射地址和端口，判断 NAT 类型，再相互发送
   UDP 握手包。STUN 只参与探测，应用流量直接在两端之间传输。程序没有
   中继回退机制，UDP 被阻断或映射不稳定时可能无法建立通道。

3. 通过本地 IPv6 地址连接两台机器
   两端可以使用同一局域网内互通的 IPv6 地址，直接绑定各自网卡上的地址。
   代理之间走 IPv6 时，本机的客户端和目标服务仍可以使用 IPv4 回环地址。

4. 交换配对信息，或手动指定对端
   使用相同的 pair_key 时，每端都会输出一行配对密文。双方交换密文后，
   程序核对角色、传输选项及约定的种子。若设置 pair_key=not，需要按提示
   输入对方的通信地址和端口，例如 [fd42:1234:5678::2]:50001。

5. 独立设置数据加密
   pair_key 用于交换配对信息。应用数据是否加密由 encrypt_type 决定。
   -1 表示明文，0 使用 libsodium 的密钥协商和 XChaCha20-Poly1305。
   首版的自动密钥交换仍有占位实现。若测试加密，请按下文配置私有种子，
   并仅使用非敏感测试数据。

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
ipv6_addr_peer               [fd42:1234:5678::2]         [fd42:1234:5678::1]
local_hole_port              50000                       50001
proxy_local_ip               127.0.0.1                   127.0.0.1
proxy_local_port             4567                        5201
remote_proxy_ip              127.0.0.1                   127.0.0.1
remote_proxy_port            5201                        4567
reliable_type                -1                          -1
encrypt_type                 0                           0
custom_agreed_key_gen        1                           1

请将表中的本地 IPv6 示例地址替换为各自非回环网卡上实际配置的地址。
消费者原样例使用 0.0.0.0，会监听所有 IPv4 接口。只供本机访问时按表中
所示填写 127.0.0.1。

两端使用相同的私有 pair_key，另为两端分别准备不同的私有种子。
A 的 cryptor_seed_my 必须与 B 的 cryptor_seed_peer 相同，B 的
cryptor_seed_my 必须与 A 的 cryptor_seed_peer 相同。不要沿用示例值或程序中的测试默认值。

在解压后的程序目录分别执行以下命令，Windows 下程序名加 .exe。
从源码构建时，若当前位于工程根目录，程序路径应写作 ./build/udp_tcp_proxy4。

    A    ./udp_tcp_proxy4 ./config/consumer.local.txt
    B    ./udp_tcp_proxy4 ./config/producer.local.txt

通过可信渠道交换两端 begin 和 end 之间的那一行，将对端的文本粘贴到
本机提示处。看到 hole success! 以及 AddProxyNode success 后，在 A 上
向 127.0.0.1:4567 发送一条 UDP 消息。收到 B 回显的相同内容才表示转发
往返成功。单独出现 hole success! 只能确认代理间的握手成功。

测试结果
Linux x86-64 版和 QEMU 下的 Linux ARM64 版均在隔离的本地 IPv6 网络中
完成过双端回显，8、64、512、1024 和 1200 字节的消息均能原样返回。
重复建立 x86-64 会话时，偶尔出现目标服务收到请求、客户端却未收到响应的
情况。若重发无效，可尝试重启两端并重新配对。此现象的原因尚未确定。

如果使用 IPv4，请从 config/40-config.txt 和 config/41-config.txt 复制
配置，设置可用的 stun_addr。两端都要改为 reliable_type=-1。若开启数据
加密，请同时设置 custom_agreed_key_gen=1 和交叉对应的私有种子。


三、首版限制与排查
------------

- v0.1.0 的 main() 只调用 start_udp2udp。已有 TCP 接入、KCP 可靠传输和
  信令代码，但 start_tcp2kcp2udp 入口未启用。更换 config/tcp2kcp2udp
  中的配置不会切换模式。当前 UDP 路径中 reliable_type=0 会进入未完成分支。
- 消费者收到首个数据报后会把 UDP 套接字关联到该发送端。一次测试请保持
  同一个客户端和源端口。若更换客户端后无响应，可重新启动两端再配对。
- 尚有连接结束后资源可能未及时释放的反馈，触发条件和影响范围未确认。
- 启动时请显式传入 .txt 文件路径。省略参数可能进入测试模式或读取默认
  配置后直接退出。非 Windows 平台退出时还可能出现 pause: not found。


四、目录与构建
--------------

3rd/                         第三方依赖源码包和构建脚本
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

2. 编译前必须先安装 OpenSSL 开发库，否则 Poco 的 Crypto、
   NetSSL、JWT 组件不会被编译（Termux 已自带无需安装），导致链接时报错：
     /usr/bin/ld: cannot find -lPocoNetSSLd
     /usr/bin/ld: cannot find -lPocoJWTd
     /usr/bin/ld: cannot find -lPocoCryptod

   安装命令：
     apt install libssl-dev -y

