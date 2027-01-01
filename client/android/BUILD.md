# Android 构建和自测

Android 端通过 Gradle 的 externalNativeBuild 编译仓库根 CMake 的 `udp_proxy_bridge` 目标。Dart 通过 `libudp_proxy_bridge.so` 调用本地 UDP 代理，不需要启动外部命令行进程。离线依赖脚本只使用仓库 `3rd/` 内的四份源码包，Flutter 包与 Gradle 依赖仍需预先缓存或联网获取。

## 准备

使用 Flutter、JDK 17、Android SDK、Android NDK 与 CMake 3.22.1。本项目生成时对应 Flutter 3.50.4、NDK 28.2.13676358，最低 Android API 为 24。NDK 版本由 `flutter.ndkVersion` 指定。更换 NDK 时应同步重建第三方静态库。

在 Linux、WSL 或 macOS 上运行依赖脚本，需要 Bash、CMake、Ninja、Make 和 unzip。WSL 应使用 Linux 版 NDK。将 `ANDROID_NDK_HOME` 指向 NDK 根目录。若常用安装路径包含空格，建议将用于交叉编译的 NDK 和仓库放在无空格路径，方便运行第三方的 configure 脚本。

## 构建

从仓库根目录开始。只为 ARM64 手机构建时执行以下命令。

```bash
export ANDROID_NDK_HOME="$ANDROID_SDK_ROOT/ndk/28.2.13676358"
bash scripts/build-android-bridge.sh arm64-v8a
cd client
flutter pub get
flutter build apk --debug --target-platform android-arm64
```

脚本使用 NDK 生成 PIC 静态库，试链接共享库并核对七个 `utp_*` 导出函数。生成的静态库和配置头文件放在 `third_party/lib/android_*_release` 下，Flutter 的 Debug 和 Release 构建都读取这些库。Gradle 自行重新链接并打包共享库，无需手工向 `jniLibs` 复制文件。不要混用 Termux 环境的依赖。

| 目标设备 | 依赖脚本参数 | Flutter 目标 |
| --- | --- | --- |
| ARM64 | `arm64-v8a` | `android-arm64` |
| 32 位 ARM | `armeabi-v7a` | `android-arm` |
| x86-64 模拟器 | `x86_64` | `android-x64` |

不传脚本参数时构建全部三种 ABI，之后可运行 `flutter build apk --debug`。调试版使用开发签名。发行版不会回退到调试签名。需要签名时，请在已忽略的 `client/android/key.properties` 中设置 `storeFile`、`storePassword`、`keyAlias` 和 `keyPassword`。密钥库使用绝对路径或相对于 `client/android` 的路径。妥善保管文件和密钥，勿将它们提交到仓库。

## 检查安装包

在 `client` 目录执行以下命令，确认 ARM64 安装包内包含桥接库。

```bash
unzip -l build/app/outputs/flutter-apk/app-debug.apk | grep 'lib/arm64-v8a/libudp_proxy_bridge.so'
adb install -r build/app/outputs/flutter-apk/app-debug.apk
```

打开应用，先在前台运行本机自测。再分别选择系统默认和可用的 IPv4 网卡，从网络诊断确认绑定地址和打洞地址。扫码配对需要相机权限，拒绝权限后仍可粘贴配对码。当前没有后台常驻服务，后台运行受系统电源管理和进程生命周期影响。
