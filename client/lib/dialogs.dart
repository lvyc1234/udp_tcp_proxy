import 'dart:async';
import 'dart:convert';

import 'package:file_selector/file_selector.dart';
import 'package:material_ui/material_ui.dart';
import 'package:mobile_scanner/mobile_scanner.dart';

import 'art.dart';
import 'model.dart';
import 'tunnel.dart';

void notice(BuildContext context, String text) {
  ScaffoldMessenger.of(context)
    ..hideCurrentSnackBar()
    ..showSnackBar(SnackBar(content: Text(text)));
}

Future<bool> confirm(BuildContext context, String title, String message, String action) async =>
    await showDialog<bool>(
      context: context,
      builder: (ctx) => AlertDialog(
        title: Text(title),
        content: Text(message),
        actions: [
          TextButton(onPressed: () => Navigator.pop(ctx), child: const Text('取消')),
          FilledButton(onPressed: () => Navigator.pop(ctx, true), child: Text(action)),
        ],
      ),
    ) ??
    false;

Future<T?> panel<T>(BuildContext context, String title, Widget body) => showDialog<T>(
  context: context,
  builder: (ctx) => Dialog(
    insetPadding: const EdgeInsets.symmetric(horizontal: 14, vertical: 22),
    shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(22)),
    child: ConstrainedBox(
      constraints: const BoxConstraints(maxWidth: 530),
      child: Column(
        mainAxisSize: MainAxisSize.min,
        children: [
          Padding(
            padding: const EdgeInsets.fromLTRB(22, 12, 10, 10),
            child: Row(
              children: [
                Expanded(
                  child: Text(
                    title,
                    style: const TextStyle(fontSize: 19, fontWeight: FontWeight.w700),
                  ),
                ),
                IconButton(
                  onPressed: () => Navigator.pop(ctx),
                  tooltip: '关闭',
                  icon: const Icon(Icons.close_rounded),
                ),
              ],
            ),
          ),
          const Divider(height: 1),
          Flexible(
            child: SingleChildScrollView(padding: const EdgeInsets.all(21), child: body),
          ),
        ],
      ),
    ),
  ),
);

class Rows extends StatelessWidget {
  const Rows(this.values, {super.key});
  final Map<String, String> values;
  @override
  Widget build(BuildContext context) => Column(
    children: values.entries
        .map(
          (e) => Container(
            padding: const EdgeInsets.symmetric(vertical: 10),
            decoration: BoxDecoration(
              border: Border(bottom: BorderSide(color: Theme.of(context).dividerColor)),
            ),
            child: Row(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                SizedBox(
                  width: 100,
                  child: Text(
                    e.key,
                    style: TextStyle(color: Theme.of(context).colorScheme.onSurfaceVariant),
                  ),
                ),
                Expanded(
                  child: SelectableText(
                    e.value,
                    textAlign: TextAlign.end,
                    style: const TextStyle(fontWeight: FontWeight.w600),
                  ),
                ),
              ],
            ),
          ),
        )
        .toList(),
  );
}

class ImportForm extends StatefulWidget {
  const ImportForm({super.key});
  @override
  State<ImportForm> createState() => _ImportState();
}

class _ImportState extends State<ImportForm> {
  final text = TextEditingController();
  String? error;
  @override
  void dispose() {
    text.dispose();
    super.dispose();
  }

  Future<void> pick() async {
    try {
      final file = await openFile();
      if (file == null) return;
      if (await file.length() > 65536) throw const FormatException('配置文件请控制在 64 KiB 以内');
      final data = utf8.decode(await file.readAsBytes());
      if (mounted) {
        setState(() {
          text.text = data;
          error = null;
        });
      }
    } catch (_) {
      if (mounted) setState(() => error = '无法读取文件，请选择 64 KiB 以内的 UTF-8 配置文件');
    }
  }

  void parse() {
    try {
      final p = Profile.parse(text.text);
      Navigator.pop(context, p);
    } on FormatException catch (e) {
      setState(() => error = e.message);
    }
  }

  @override
  Widget build(BuildContext context) => Column(
    crossAxisAlignment: CrossAxisAlignment.stretch,
    children: [
      const Text('选择 UTF-8 配置文件或粘贴配置文本。导入后可以先检查再保存。'),
      Align(
        alignment: Alignment.centerLeft,
        child: TextButton.icon(
          onPressed: pick,
          label: const Text('选择文件'),
          icon: const Icon(Icons.folder_open_outlined),
        ),
      ),
      TextField(
        controller: text,
        minLines: 6,
        maxLines: 10,
        maxLength: 65536,
        enableSuggestions: false,
        autocorrect: false,
        decoration: InputDecoration(
          hintText: 'is_producer=0\nuse_ipv6=0\n…',
          errorText: error,
          errorMaxLines: 3,
          border: const OutlineInputBorder(),
        ),
      ),
      const SizedBox(height: 8),
      FilledButton(onPressed: parse, child: const Text('导入到表单')),
    ],
  );
}

class ScanScreen extends StatefulWidget {
  const ScanScreen({super.key});
  @override
  State<ScanScreen> createState() => _ScanScreenState();
}

class _ScanScreenState extends State<ScanScreen> {
  bool done = false;
  final scanner = MobileScannerController(formats: const [BarcodeFormat.qrCode]);
  @override
  void dispose() {
    unawaited(scanner.dispose());
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => Scaffold(
    appBar: AppBar(title: const Text('扫码配对')),
    body: SafeArea(
      child: Column(
        children: [
          Expanded(
            child: MobileScanner(
              controller: scanner,
              errorBuilder: (ctx, err) => const Center(
                child: Padding(padding: EdgeInsets.all(22), child: Text('摄像头不可用，请检查权限，或返回粘贴配对码。')),
              ),
              onDetect: (capture) {
                final text = capture.barcodes.firstOrNull?.rawValue;
                if (!done && text != null && text.isNotEmpty && mounted) {
                  done = true;
                  Navigator.pop(context, text);
                }
              },
            ),
          ),
          const Padding(padding: EdgeInsets.all(22), child: Text('请将另一台设备显示的配对二维码放入取景框')),
        ],
      ),
    ),
  );
}

class SelfTestPanel extends StatefulWidget {
  const SelfTestPanel({super.key});
  @override
  State<SelfTestPanel> createState() => _SelfTestState();
}

class _SelfTestState extends State<SelfTestPanel> {
  bool testing = false;
  String? result;
  Future<void> run() async {
    setState(() {
      testing = true;
      result = null;
    });
    String status;
    try {
      status = '往返验证成功\n${await loopbackCheck()}';
    } on TimeoutException {
      status = '等待本机响应超时，请检查本机网络和防火墙。';
    } on StateError catch (e) {
      status = e.message;
    } catch (_) {
      status = '自测未完成，请检查原生库和本机回环网络。';
    }
    if (mounted) {
      setState(() {
        testing = false;
        result = status;
      });
    }
  }

  @override
  Widget build(BuildContext context) => Column(
    crossAxisAlignment: CrossAxisAlignment.stretch,
    children: [
      SizedBox(
        height: 112,
        child: LinkArt(
          connected: result?.startsWith('往返验证成功') ?? false,
          dark: Theme.of(context).brightness == Brightness.dark,
        ),
      ),
      const Text('启动访问端、服务端和 UDP 回显服务，使用本机临时端口验证一次真实往返。全程使用 IPv4 回环，无需 STUN 或对端设备。'),
      const SizedBox(height: 16),
      if (testing) const LinearProgressIndicator(),
      if (result != null)
        SelectableText(result!, style: const TextStyle(fontWeight: FontWeight.w600)),
      const SizedBox(height: 15),
      FilledButton.icon(
        onPressed: testing ? null : run,
        icon: const Icon(Icons.play_arrow_rounded),
        label: Text(
          testing
              ? '正在自测…'
              : result == null
              ? '开始自测'
              : '重新测试',
        ),
      ),
    ],
  );
}

void guide(BuildContext context) => panel<void>(
  context,
  '两台设备如何配对',
  const Column(
    crossAxisAlignment: CrossAxisAlignment.start,
    children: [
      Text('01　分享本机服务', style: TextStyle(fontWeight: FontWeight.bold)),
      Text('在运行 UDP 服务的设备上选择「服务端」，填写已有服务的地址和端口。'),
      SizedBox(height: 16),
      Text('02　设置访问端', style: TextStyle(fontWeight: FontWeight.bold)),
      Text('另一端选择「访问端」，填写本机监听地址和端口。两端选择相同的网络协议和加密方式。'),
      SizedBox(height: 16),
      Text('03　交换配对信息', style: TextStyle(fontWeight: FontWeight.bold)),
      Text('在同一局域网内，两端可选择 IPv4 的「局域网直连」，无需 STUN。跨网访问请使用公网打洞。'),
      SizedBox(height: 10),
      Text('用相同口令生成配对码，再互相扫码或粘贴。手动配对时只交换打洞地址。开启加密时，两端交叉填写种子。'),
      SizedBox(height: 16),
      Text('04　验证往返', style: TextStyle(fontWeight: FontWeight.bold)),
      Text('双方确认连接后，让应用向访问端的本机入口发送 UDP 请求。收到服务响应后，详情页显示已连接。'),
    ],
  ),
);

void showInfo(BuildContext context, Profile p, SessionView? s, NetworkSnapshot net) {
  final paired = s?.state == 'waiting' || s?.state == 'live';
  panel<void>(
    context,
    '连接信息',
    Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Rows({
          '连接名称': p.title,
          '本机角色': p.role,
          p.server ? '服务地址' : '监听地址': p.endpoint,
          if (paired && p.manual) '对端打洞地址': s!.peerHole,
          if (paired && !p.manual && s!.peerService.isNotEmpty)
            p.server ? '对端监听' : '对端服务': s.peerService,
          '代理通道': p.v6
              ? 'IPv6 · UDP'
              : p.lan
              ? 'IPv4 · 局域网直连'
              : 'IPv4 · 公网打洞',
          p.v6 ? '本机 IPv6' : 'IPv4 网卡': net.describe(p, actual: s?.localIp ?? ''),
          '打洞端口': p.hole == 0 ? '自动分配' : '${p.hole}',
          '配对方式': p.manual ? '手动配对' : '交换配对码',
          '数据加密': p.secure ? 'XChaCha20-Poly1305' : '关闭',
          if (!p.server) '空闲超时': '${p.idle} 毫秒',
        }),
        if (paired)
          Padding(
            padding: const EdgeInsets.only(top: 12),
            child: Text(p.manual ? '手动配对只交换打洞地址，无法推断对方的业务端口。' : '对端业务地址由对方在配对码中声明。'),
          ),
        const SizedBox(height: 15),
        OutlinedButton.icon(
          onPressed: () => panel<void>(
            context,
            '配置预览',
            Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                const Text('已遮盖配对口令和种子。'),
                const SizedBox(height: 12),
                SelectableText(p.preview, style: const TextStyle(fontFamily: 'monospace')),
              ],
            ),
          ),
          icon: const Icon(Icons.description_outlined),
          label: const Text('配置预览'),
        ),
      ],
    ),
  );
}

class Diagnostics extends StatefulWidget {
  const Diagnostics({super.key, required this.p, required this.read});
  final Profile p;
  final SessionView? Function() read;
  @override
  State<Diagnostics> createState() => _DiagnosticsState();
}

class _DiagnosticsState extends State<Diagnostics> {
  NetworkSnapshot n = const NetworkSnapshot();
  Timer? timer;
  Tunnel? probe;
  SessionView? standalone;
  bool busy = false;
  @override
  void initState() {
    super.initState();
    refresh();
    timer = Timer.periodic(const Duration(milliseconds: 500), (_) {
      if (mounted) setState(() {});
    });
  }

  Future<void> refresh() async {
    final net = await NetworkSnapshot.read(defaultIpv4);
    if (mounted) setState(() => n = net);
  }

  @override
  void dispose() {
    timer?.cancel();
    unawaited(probe?.close());
    super.dispose();
  }

  Future<void> detect() async {
    if (busy) return;
    setState(() => busy = true);
    Tunnel? t;
    try {
      await refresh();
      if (!mounted) return;
      t = Tunnel(widget.p);
      probe = t;
      standalone = const SessionView();
      while (mounted) {
        final value = t.poll();
        standalone = value;
        if (value.state != 'starting') break;
        await Future<void>.delayed(const Duration(milliseconds: 250));
      }
    } catch (_) {
      standalone = const SessionView(state: 'error', error: '无法启动探测，请检查原生库');
    } finally {
      await t?.close();
      probe = null;
      busy = false;
      if (mounted) setState(() {});
    }
  }

  @override
  Widget build(BuildContext context) {
    final p = widget.p, live = widget.read();
    final attached = live != null && !['stopped', 'error'].contains(live.state);
    final s = attached ? live : standalone ?? live;
    String value(String? v) => v == null || v.isEmpty ? '未取得' : v;
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Rows({
          '代理通道': p.v6
              ? 'IPv6 · UDP'
              : p.lan
              ? 'IPv4 · 局域网直连'
              : 'IPv4 · 公网打洞',
          p.v6 ? '本机 IPv6' : 'IPv4 网卡': n.describe(p, actual: s?.localIp ?? ''),
          '打洞端口': p.hole == 0 ? '自动分配' : '${p.hole}',
          if (!p.v6 && !p.lan) ...{
            'STUN 服务器': p.stun,
            '探测轮次': '${s?.attempt ?? 0} / 3',
            'NAT 类型': value(s?.nat),
          },
          '本机打洞地址': value(s?.localHole),
          '对端打洞地址': value(s?.peerHole),
        }),
        const SizedBox(height: 12),
        if (s?.error.isNotEmpty ?? false)
          Text(s!.error, style: TextStyle(color: Theme.of(context).colorScheme.error)),
        if (s?.state == 'starting') const LinearProgressIndicator(),
        Text(attached ? '当前会话的实时探测信息。' : '单独探测会在完成后释放套接字。连接时将重新获取地址。'),
        const SizedBox(height: 14),
        FilledButton.icon(
          onPressed: busy
              ? null
              : attached
              ? refresh
              : detect,
          icon: const Icon(Icons.refresh_rounded),
          label: Text(attached ? '刷新网卡' : '开始探测'),
        ),
      ],
    );
  }
}
