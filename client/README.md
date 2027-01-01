# udp tcp proxy

在两台设备之间建立 UDP 通道。Flutter 通过本地动态库或静态链接的 C 接口使用仓库里的 C++ 代理，运行时不需要另启命令行程序。当前只提供 UDP 转发。TCP 和 KCP 尚未接入客户端。

## 从本机自测开始

在桌面「连接概览」或手机「设置」中选择「本机自测」。客户端会启动两个临时代理和一个回显服务，使用本机回环与动态端口收发数据，逐字节校验回包后关闭它们。自测不访问 STUN，也不能用于判断公网 NAT 是否能打通。

## 两台设备如何连接

1. 在已有 UDP 服务的设备上选择「新建连接 → 服务端」。填写运行服务的地址和端口，例如 `127.0.0.1:8081`。
2. 在另一台设备上选择「访问端」。设置本机监听入口，例如 `127.0.0.1:4567`。这也是同机应用使用的 UDP 目标。
3. 两端选择相同的网络协议。IPv4 默认由系统选路。桌面在「网络设置」中选择网卡，手机从「网络参数」进入。同一局域网中的设备可以在两端选择「局域网直连」，直接交换本机地址，无需 STUN。跨网时选择「公网打洞」，新建连接默认使用 [Cloudflare 公共 STUN 服务](https://developers.cloudflare.com/realtime/sfu/get-started/connection-patterns/) `stun.cloudflare.com:3478`，可以自行更换。已保存的配置保留原地址。点击「下一步」后才会向该服务器探测映射。STUN 失败时可以修改网络设置，或在确定两端局域网互通后手动切换模式。
4. 选「交换配对码」时，设置同一口令。开启数据加密时还需要两项种子，两端交叉填写。口令和种子由双方事先约定，单独保管，不要随配对码一起发送。手动模式只交换打洞地址，也可以启用数据加密。
5. 在两端分别复制并粘贴配对码，或在支持摄像头的 Android、iOS、macOS 上扫码。手动模式使用 `IPv4:端口` 或 `[IPv6]:端口`。核对信息后双方都点「确认连接」。
6. 等本机代理启动，再向访问端入口发送真正的业务请求。收到服务响应后，状态从「等待响应」变为「已连接」。如果目标 UDP 服务本身只接收、不回包，状态会一直等待响应。

每次可运行一条常规连接。断开时保留配置，重新连接需再次交换当次的打洞信息。应用在前台运行，手机系统有可能在转入后台后暂停或终止代理。

## 网络和隐私

- IPv4 保存的是系统自动选择或所选接口的本机 IPv4 地址。自动模式下，操作系统按实际目的地址选择路由。指定模式将 `ipv4_addr_my` 绑定到实际执行 STUN、打洞和转发的 UDP 套接字。更换网络或 DHCP 地址变化后，可能需要重新选择。选择网卡不会改动本机的监听地址或服务地址。
- IPv6 可选本机网卡、手填本机地址或通过 HTTP 查询获取，支持跨互联网打洞。IPv4 与 IPv6 的选择独立保留。打洞是否成功取决于两端 NAT 与防火墙，本程序没有中继回退。
- 无需填写对方的业务地址。配对码可显示对方声明的业务地址，手动模式只知道打洞地址。旧配置的 `remote_proxy_ip`、`remote_proxy_port` 不参与实际转发。
- 「导入配置」接受 UTF-8 文本和不超过 64 KiB 的配置文件。保存连接时，配置及其中的口令、种子由系统安全存储组件保存。安全存储不可用时会提示，未保存的变更只存在于本次运行中。配置预览会遮盖口令和种子。点击复制会写入系统剪贴板。
- 客户端仅在内存中保留最近 300 条事件，关闭后清空。速率图记录最近 1 分钟或 5 分钟的实际业务流量，排除握手和协议开销。命令行程序另有自己的文件日志。

## 工作流构建

仓库的 [.github/workflows/flutter.yml](../.github/workflows/flutter.yml) 在推送到 `main` 或 `flutter-ci/**` 时运行。Windows 和 Linux 桌面版会执行界面及原生回环测试。Android 输出可安装的 ARM64 调试 APK。Apple 端构建 macOS ARM64 应用和未签名的 iOS 设备归档。构建成功后在对应运行页面的 Artifacts 下载，保留 7 天。工作流不会自动发布版本。

## 从源码构建

开发时使用 Flutter 3.50.4 和 Dart 3.14.4。源码包含 `pubspec.lock`。桌面工程和 Android 工程使用仓库根 CMake 的 `UTP_BUILD_BRIDGE=ON`，默认的命令行构建路径保持不变。除特别说明外，以下命令从仓库根目录执行。

### Windows x64

安装 Visual Studio 2022 的 C++ 桌面开发组件、CMake 工具和 Windows SDK。使用本机允许执行的 PowerShell 脚本环境。Flutter 插件需要创建符号链接。建议选择较短的工作目录。

```powershell
.\scripts\build-windows-deps.ps1
Set-Location client
flutter pub get
flutter build windows --release
```

启动 `client/build/windows/x64/runner/Release/udp_tcp_proxy.exe`。移动应用时保留同目录的 DLL、`data` 和其他文件。目标系统需支持相应的 x64 Visual C++ 运行库。Flutter 生成的插件注册文件可能在编译产物中留下构建路径。分发前可在不含个人信息的短路径下进行干净构建，并检查成品。

### Linux x64

需要 Flutter Linux 桌面工具链、CMake、Ninja、Clang、GTK 3、libsecret 的开发文件，以及能使用的密钥环。已有的旧静态库如果未启用 PIC，请重新构建。

```bash
(cd 3rd && bash build_3rd4.sh Release)
mkdir -p third_party/lib
cp -R 3rd/linux_amd64_release third_party/lib/
cd client
flutter pub get
flutter build linux --release
```

部署整个 `build/linux/x64/release/bundle` 目录。Linux ARM64 构建需使用目标架构的依赖。

### 其他平台

- [Android SDK、NDK、各 ABI 的构建和检查](android/BUILD.md)
- [macOS 和 iOS 的 Xcode 编译、签名和静态链接检查](APPLE.md)

## 测试

在 `client` 目录运行 `flutter analyze` 和 `flutter test`。设置环境变量 `UDP_PROXY_BRIDGE` 为刚构建的原生库绝对路径后，测试还会运行 IPv4 指定网卡、本地 STUN 和跨 Flutter 与 C++ 的加密回环。未设置时只跳过需要该库的用例。该变量只用于开发测试，发行版始终加载随应用构建的库。

```powershell
$env:UDP_PROXY_BRIDGE = (Resolve-Path .\build\windows\x64\runner\Release\udp_proxy_bridge.dll).Path
dart tool\check_native.dart 5
flutter test
Remove-Item Env:UDP_PROXY_BRIDGE
flutter test -d windows integration_test\application_test.dart
```

另有 [IPv4 选卡测试](../tests/ipv4_interface.py) 和 [C 接口回环测试](../tests/bridge_loopback.py)。后者通过 `--cli` 参数可与传统命令行端互联。真实双端 NAT、移动数据和相机扫码需在对应的网络及设备上额外验证。
