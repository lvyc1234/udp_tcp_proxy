# 在 Apple 平台构建 udp tcp proxy

在 macOS 上安装 Xcode、Flutter 和 CMake。首次构建前运行 `flutter doctor -v`，根据报告补全 iOS 或 macOS 工具链。项目的最低系统版本为 iOS 15 和 macOS 12。

从仓库的 `client` 目录执行需要的构建命令。

```sh
flutter pub get
flutter build macos --release
flutter build ios --simulator --debug
flutter build ios --release --no-codesign
```

最后一条命令只检查设备版编译。要在 iPhone 上安装或发布，请在 `ios/Runner.xcworkspace` 中设置开发团队、签名和可用的应用标识。签名时保留 Runner 的钥匙串权限。macOS 构建会生成 `udp tcp proxy.app`。

## 原生库

两个 Runner 的 `Build UDP proxy bridge` 阶段执行 [构建脚本](../scripts/build-apple-bridge.sh)。脚本从仓库 `3rd` 中的四份源码压缩包构建静态依赖，再编译同一份 C++ 桥。每个 SDK 和架构单独构建，macOS 与模拟器的多架构构建由 `lipo` 合并。首次构建耗时较长，可设置环境变量 `UTP_JOBS=4` 限制依赖编译并行度。

`Native.xcconfig` 将桥静态链接到 Runner，保留 Dart 经 `DynamicLibrary.process()` 查找的七个 `utp_*` 符号。可用下列命令核对导出，同时检查各端的真实 UDP 回环收发。

```sh
xcrun nm -gU 'build/macos/Build/Products/Release/udp tcp proxy.app/Contents/MacOS/udp tcp proxy' | grep ' _utp_'
xcrun nm -gU build/ios/iphoneos/Runner.app/Runner | grep ' _utp_'
```

## 验证

在 Xcode 的 Runner 方案中执行测试（⌘U）。`RunnerTests` 会从正在运行的应用进程逐一查找七个原生入口，检查静态库在链接后能否供 Dart 使用。

1. 使用客户端的本机自测，完成一次请求与回包，断开后再次运行。
2. 选择真实网卡后检查网络诊断，确认本地 IPv4 与网卡一致。切换为系统默认后重新连接。
3. 在有摄像头的设备上选择扫码配对。拒绝权限时仍可粘贴配对码。访问局域网设备时需允许本地网络通信。
4. 导入自己选择的配置文件，保存后重启，检查钥匙串中的连接配置是否能恢复。

iOS 当前按前台应用运行，切到后台后系统可能挂起转发。模拟器不能替代摄像头、蜂窝网络及真实 NAT 环境测试。
