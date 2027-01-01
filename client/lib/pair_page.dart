import 'dart:io';

import 'package:material_ui/material_ui.dart';
import 'package:flutter/services.dart';
import 'package:qr_flutter/qr_flutter.dart';

import 'art.dart';
import 'model.dart';

part 'pair_payload.dart';

class PairPage extends StatefulWidget {
  const PairPage({
    super.key,
    required this.profile,
    required this.session,
    this.network = const NetworkSnapshot(),
    this.onUseLan,
    this.onUseDefaultStun,
    required this.onBack,
    required this.onCancel,
    required this.onDiagnose,
    required this.onRetry,
    required this.onPair,
    required this.onConnect,
    required this.onReset,
    required this.onScan,
  });

  final Profile profile;
  final SessionView session;
  final NetworkSnapshot network;
  final VoidCallback? onUseLan, onUseDefaultStun;
  final VoidCallback onBack, onCancel, onDiagnose, onRetry, onConnect, onReset;
  final ValueChanged<String> onPair;
  final Future<String?> Function()? onScan;

  @override
  State<PairPage> createState() => _PairPageState();
}

class _PairPageState extends State<PairPage> {
  final _peer = TextEditingController();
  String? _inputError;
  bool _acquiring = false;
  _ShareQr? _qr;

  Profile get profile => widget.profile;
  SessionView get session => widget.session;
  ColorScheme get colors => Theme.of(context).colorScheme;
  bool get lan => !profile.v6 && profile.lan;
  bool get failed => session.state == 'error' || session.state == 'stopped';
  bool get stunFailed =>
      !profile.v6 &&
      !lan &&
      session.state == 'error' &&
      session.error.toUpperCase().contains('STUN');
  String get network => profile.v6
      ? 'IPv6'
      : lan
      ? 'IPv4 · 局域网'
      : 'IPv4';
  String get addressLabel => lan ? '直连地址' : '打洞地址';
  String get local => profile.manual ? session.localHole : session.code;
  String get prompt => profile.manual ? addressLabel : '配对码';

  @override
  void dispose() {
    _peer.dispose();
    super.dispose();
  }

  @override
  void didUpdateWidget(covariant PairPage oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (oldWidget.profile.id != profile.id ||
        oldWidget.session.localHole != session.localHole ||
        oldWidget.session.code != session.code) {
      _peer.clear();
      _inputError = null;
      _qr = null;
    }
  }

  void _back() {
    if (session.state == 'ready') {
      widget.onReset();
    } else {
      widget.onBack();
    }
  }

  Future<void> _copy() async {
    final value = local;
    if (value.isEmpty) return;
    try {
      await Clipboard.setData(ClipboardData(text: value));
      if (mounted) {
        ScaffoldMessenger.of(context)
          ..hideCurrentSnackBar()
          ..showSnackBar(SnackBar(content: Text('已复制$prompt')));
      }
    } on PlatformException {
      if (!mounted) return;
      await showDialog<void>(
        context: context,
        builder: (context) => AlertDialog(
          title: const Text('请手动复制'),
          content: SingleChildScrollView(child: SelectableText(value)),
          actions: [TextButton(onPressed: () => Navigator.pop(context), child: const Text('关闭'))],
        ),
      );
    }
  }

  void _submitAddress() {
    final endpoint = _endpoint(_peer.text, profile.v6);
    String? error;
    if (endpoint == null) {
      final format = profile.v6 ? '[IPv6]:端口' : 'IPv4:端口';
      error = '请按 $format 填写。端口范围为 1 到 65535。';
    } else if (endpoint == _endpoint(session.localHole, profile.v6)) {
      error = '这是本机的$addressLabel，请输入另一台设备的地址。';
    }
    setState(() => _inputError = error);
    if (endpoint != null && error == null) {
      FocusManager.instance.primaryFocus?.unfocus();
      widget.onPair(endpoint);
    }
  }

  Future<void> _readCode({required bool scan}) async {
    if (_acquiring || session.state != 'pair') return;
    final current = local;
    setState(() {
      _acquiring = true;
      _inputError = null;
    });
    try {
      String? value;
      if (scan) {
        value = await widget.onScan?.call();
      } else {
        String? text;
        try {
          text = (await Clipboard.getData(Clipboard.kTextPlain))?.text;
        } on PlatformException {
          // A denied clipboard read must not block manual entry.
        }
        if (!mounted || current != local) return;
        value = await showDialog<String>(
          context: context,
          builder: (_) => _PasteDialog(initial: _hexCode(text ?? '') ?? ''),
        );
      }
      if (!mounted || current != local || session.state != 'pair' || value == null) {
        return;
      }
      final code = _hexCode(value);
      if (code == null) {
        _inputError = '没有识别出配对码，请扫描另一台设备上的二维码。';
      } else if (code == current.toUpperCase()) {
        _inputError = '这是本机的配对码，请使用对方的配对码。';
      } else {
        widget.onPair(code);
      }
    } on Exception {
      _inputError = scan ? '扫码失败，请检查相机权限或改用粘贴。' : '请重试或手动输入配对码。';
    } finally {
      if (mounted) setState(() => _acquiring = false);
    }
  }

  Color get _line =>
      colors.brightness == Brightness.light ? const Color(0xffe1e8f8) : const Color(0xff35405c);
  Color get _fill => Color.alphaBlend(colors.primary.withValues(alpha: .05), colors.surface);

  Widget _symbol(IconData icon, {Color? tint}) {
    final color = tint ?? colors.primary;
    return Container(
      decoration: BoxDecoration(
        color: color.withValues(alpha: .09),
        borderRadius: BorderRadius.circular(14),
      ),
      padding: const EdgeInsets.all(10),
      child: Icon(icon, color: color, size: 24),
    );
  }

  Widget _button(String text, IconData icon, VoidCallback? onPressed, {bool secondary = false}) {
    final style = FilledButton.styleFrom(
      minimumSize: const Size(0, 48),
      padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 12),
      textStyle: const TextStyle(fontSize: 15, fontWeight: FontWeight.w600),
      backgroundColor: secondary ? colors.surface : colors.primary,
      foregroundColor: secondary ? colors.primary : colors.onPrimary,
      shape: RoundedRectangleBorder(
        borderRadius: BorderRadius.circular(14),
        side: secondary ? BorderSide(color: _line) : BorderSide.none,
      ),
    );
    return FilledButton(
      style: style,
      onPressed: onPressed,
      child: Wrap(
        crossAxisAlignment: WrapCrossAlignment.center,
        alignment: WrapAlignment.center,
        spacing: 7,
        children: [
          Icon(icon, size: 19),
          Text(text, style: const TextStyle(fontWeight: FontWeight.w600)),
        ],
      ),
    );
  }

  Widget _scan({bool desktop = false}) => _button(
    '扫码配对',
    Icons.qr_code_scanner_rounded,
    _acquiring ? null : () => _readCode(scan: true),
    secondary: desktop,
  );

  Widget _paste({required bool desktop}) => _button(
    desktop ? '粘贴对方的配对码' : '粘贴配对码',
    Icons.content_paste_rounded,
    _acquiring ? null : () => _readCode(scan: false),
    secondary: !desktop && widget.onScan != null,
  );

  Widget _diagnose() => TextButton.icon(
    onPressed: widget.onDiagnose,
    icon: const Icon(Icons.wifi_rounded, size: 18),
    label: const Text('网络诊断'),
  );

  Widget _header(bool desktop, double width) {
    final title = profile.manual ? (desktop ? '交换$addressLabel' : '手动配对') : '设备配对';
    return Row(
      children: [
        IconButton.filled(
          onPressed: _back,
          tooltip: '返回',
          style: IconButton.styleFrom(
            foregroundColor: colors.onSurface,
            backgroundColor: colors.surface,
          ),
          icon: Icon(desktop ? Icons.arrow_back : Icons.chevron_left_rounded),
        ),
        const SizedBox(width: 12),
        Expanded(
          child: Text(
            title,
            maxLines: 1,
            overflow: TextOverflow.ellipsis,
            textAlign: desktop ? TextAlign.start : TextAlign.center,
            style: TextStyle(fontWeight: FontWeight.w700, fontSize: desktop ? 25 : 18),
          ),
        ),
        if (!desktop)
          TextButton(onPressed: widget.onCancel, child: const Text('取消'))
        else if (width > 560 && MediaQuery.textScalerOf(context).scale(14) < 19)
          Row(
            children: [
              Container(
                width: 22,
                height: 22,
                alignment: Alignment.center,
                decoration: BoxDecoration(
                  shape: BoxShape.circle,
                  border: Border.all(color: colors.onSurfaceVariant),
                ),
                child: Text(
                  '1',
                  style: TextStyle(
                    color: colors.onSurfaceVariant,
                    fontSize: 13,
                    fontWeight: FontWeight.w600,
                  ),
                ),
              ),
              const SizedBox(width: 6),
              Text('连接设置', style: TextStyle(color: colors.onSurfaceVariant, fontSize: 14)),
              Container(
                width: 26,
                height: 1,
                color: Theme.of(context).dividerColor,
                margin: const EdgeInsets.symmetric(horizontal: 12),
              ),
              CircleAvatar(
                radius: 11,
                backgroundColor: colors.primary,
                child: Text(
                  '2',
                  style: TextStyle(
                    color: colors.onPrimary,
                    fontSize: 13,
                    fontWeight: FontWeight.w700,
                  ),
                ),
              ),
              const SizedBox(width: 7),
              Text(
                '交换配对信息',
                style: TextStyle(color: colors.primary, fontWeight: FontWeight.w600),
              ),
            ],
          ),
      ],
    );
  }

  Widget _identity({bool desktop = false}) => Row(
    children: [
      Icon(
        profile.server ? Icons.desktop_windows_outlined : Icons.laptop_mac_outlined,
        size: 19,
        color: colors.primary,
      ),
      const SizedBox(width: 9),
      Flexible(
        fit: desktop ? FlexFit.loose : FlexFit.tight,
        child: Text(
          profile.title,
          overflow: TextOverflow.ellipsis,
          style: const TextStyle(fontSize: 16, fontWeight: FontWeight.w700),
          maxLines: 1,
        ),
      ),
      const SizedBox(width: 8),
      DecoratedBox(
        decoration: BoxDecoration(
          color: colors.primary.withValues(alpha: .08),
          borderRadius: BorderRadius.circular(9),
        ),
        child: Padding(
          padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 4),
          child: Text(
            network,
            style: TextStyle(color: colors.primary, fontWeight: FontWeight.w600),
          ),
        ),
      ),
    ],
  );

  Widget _card(Widget child) => Container(
    width: double.infinity,
    decoration: BoxDecoration(
      color: colors.surface,
      borderRadius: BorderRadius.circular(24),
      boxShadow: const [BoxShadow(color: Color(0x0b183b87), blurRadius: 26, offset: Offset(0, 8))],
    ),
    clipBehavior: Clip.antiAlias,
    child: child,
  );

  Widget _share({required bool desktop, required double width}) {
    // The native status can update several times a second. Re-encoding the
    // same dense code for every update is expensive on mobile devices.
    final size = (width - 40).clamp(120.0, desktop ? 254.0 : 230.0).toDouble();
    if (!profile.manual && (_qr?.text != local || _qr?.size != size)) {
      _qr = _ShareQr(text: local, size: size);
    }
    return Padding(
      padding: EdgeInsets.only(
        left: desktop && profile.manual ? width * .10 : 18,
        right: desktop && profile.manual ? width * .10 : 18,
        top: desktop ? 32 : 16,
        bottom: desktop ? 24 : 6,
      ),
      child: Column(
        mainAxisSize: MainAxisSize.min,
        children: [
          if (desktop)
            Text('我的$prompt', style: const TextStyle(fontSize: 18, fontWeight: FontWeight.w700))
          else
            _identity(),
          SizedBox(height: desktop ? 18 : 10),
          if (profile.manual) ...[
            if (desktop) _symbol(Icons.route_rounded),
            Container(
              width: double.infinity,
              alignment: Alignment.center,
              margin: EdgeInsets.only(top: desktop ? 17 : 0),
              padding: EdgeInsets.symmetric(horizontal: 7, vertical: desktop ? 12 : 20),
              decoration: desktop
                  ? BoxDecoration(
                      color: _fill,
                      border: Border.all(color: _line),
                      borderRadius: BorderRadius.circular(12),
                    )
                  : null,
              child: SelectableText(
                local,
                textAlign: TextAlign.center,
                style: TextStyle(
                  fontSize: width < 320 ? 17 : 20,
                  fontWeight: FontWeight.w600,
                  fontFamily: Platform.isWindows ? 'Consolas' : 'monospace',
                ),
              ),
            ),
          ] else
            DecoratedBox(
              decoration: BoxDecoration(
                color: colors.surface,
                borderRadius: BorderRadius.circular(18),
                boxShadow: desktop
                    ? const [
                        BoxShadow(color: Color(0x14384fc5), blurRadius: 40, offset: Offset(0, 12)),
                      ]
                    : null,
              ),
              child: _qr!,
            ),
          const SizedBox(height: 14),
          if (!desktop) Divider(height: 1, color: colors.outlineVariant),
          TextButton.icon(
            onPressed: _copy,
            icon: const Icon(Icons.copy_rounded, size: 17),
            label: Text(profile.manual ? '复制$addressLabel' : '复制我的配对码'),
          ),
        ],
      ),
    );
  }

  Widget _exchange({required bool desktop}) {
    final manual = profile.manual;
    final error = _inputError ?? session.error;
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      mainAxisSize: MainAxisSize.min,
      children: [
        if (desktop) ...[
          Align(alignment: Alignment.centerLeft, child: _symbol(Icons.swap_horiz_rounded)),
          const SizedBox(height: 18),
          Text(
            manual ? '对方的$addressLabel' : '交换配对码',
            style: const TextStyle(fontSize: 20, fontWeight: FontWeight.w700),
          ),
          const SizedBox(height: 12),
          Text(
            manual ? '交换两端的$addressLabel，并核对角色和加密设置。' : '将本机配对码发给对方，再导入对方的码。两端使用相同的配对口令。',
            style: TextStyle(color: colors.onSurfaceVariant, height: 1.65),
          ),
          const SizedBox(height: 20),
        ],
        if (manual) ...[
          if (!desktop) Text('对方的$addressLabel', style: TextStyle(fontWeight: FontWeight.w600)),
          const SizedBox(height: 8),
          TextField(
            controller: _peer,
            onChanged: (_) {
              if (_inputError != null) setState(() => _inputError = null);
            },
            onSubmitted: (_) => _submitAddress(),
            autocorrect: false,
            enableSuggestions: false,
            textInputAction: TextInputAction.done,
            decoration: InputDecoration(
              filled: true,
              fillColor: desktop ? _fill : colors.surface,
              contentPadding: const EdgeInsets.symmetric(horizontal: 14, vertical: 14),
              enabledBorder: OutlineInputBorder(
                borderSide: BorderSide(color: _line),
                borderRadius: BorderRadius.circular(12),
              ),
              focusedBorder: OutlineInputBorder(
                borderSide: BorderSide(color: colors.primary, width: 1.4),
                borderRadius: BorderRadius.circular(12),
              ),
              hintText: profile.v6 ? '[IPv6]:端口' : 'IPv4:端口',
              border: OutlineInputBorder(
                borderSide: BorderSide.none,
                borderRadius: BorderRadius.circular(12),
              ),
            ),
          ),
          const SizedBox(height: 15),
        ],
        if (error.isNotEmpty)
          Padding(
            padding: const EdgeInsets.only(bottom: 12),
            child: Text(
              error,
              style: TextStyle(color: colors.error),
              semanticsLabel: '配对失败，$error',
            ),
          ),
        if (manual)
          _button('核对地址', Icons.arrow_forward_rounded, _submitAddress)
        else if (desktop) ...[
          _paste(desktop: true),
          if (widget.onScan != null) ...[const SizedBox(height: 12), _scan(desktop: true)],
        ] else
          Row(
            children: [
              if (widget.onScan != null) ...[Expanded(child: _scan()), const SizedBox(width: 10)],
              Expanded(child: _paste(desktop: false)),
            ],
          ),
      ],
    );
  }

  Widget _sideBySide(double width, Widget left, Widget right) {
    return _card(
      Stack(
        children: [
          Positioned.fill(
            right: width / 2,
            child: DecoratedBox(
              decoration: BoxDecoration(
                gradient: LinearGradient(
                  begin: Alignment.topLeft,
                  end: Alignment.bottomRight,
                  colors: [
                    colors.primary.withValues(alpha: .015),
                    colors.primary.withValues(alpha: .09),
                  ],
                ),
              ),
            ),
          ),
          ConstrainedBox(
            constraints: const BoxConstraints(minHeight: 428),
            child: Row(
              children: [
                Expanded(child: left),
                Expanded(child: right),
              ],
            ),
          ),
        ],
      ),
    );
  }

  Widget _pairCard(bool desktop, double width) {
    if (desktop) {
      return _sideBySide(
        width,
        _share(desktop: true, width: width / 2),
        Padding(
          padding: EdgeInsets.symmetric(
            horizontal: (width * .052).clamp(18.0, 53.0).toDouble(),
            vertical: 32,
          ),
          child: _exchange(desktop: true),
        ),
      );
    }
    final size = width.clamp(0.0, 315.0).toDouble();
    return Column(
      children: [
        Text('交换$prompt', style: const TextStyle(fontSize: 24, fontWeight: FontWeight.w700)),
        const SizedBox(height: 10),
        Text(
          profile.manual ? '请在两台设备上分别填入对方的$addressLabel' : '向对方出示下方配对码，再导入对方的码',
          textAlign: TextAlign.center,
          style: TextStyle(color: colors.onSurfaceVariant),
        ),
        const SizedBox(height: 22),
        SizedBox(
          width: size,
          child: _card(_share(desktop: false, width: size)),
        ),
        if (!profile.manual)
          Padding(
            padding: const EdgeInsets.only(top: 16),
            child: Text(
              '请勿同时分享配对口令',
              style: TextStyle(color: colors.onSurfaceVariant, fontSize: 13),
            ),
          ),
        const SizedBox(height: 25),
        _exchange(desktop: false),
      ],
    );
  }

  Widget _confirm(bool desktop, double width) {
    final rows = <String, String>{
      '本机角色': profile.role,
      if (!profile.manual) '对端角色': profile.server ? '访问端' : '服务端',
      '网络': network,
      profile.server ? '本机服务地址' : '本机监听地址': profile.endpoint,
      '对端$addressLabel': session.peerHole,
      '数据加密': profile.secure ? '开启' : '关闭',
    };
    final details = Padding(
      padding: EdgeInsets.all(desktop && width > 750 ? 32 : 20),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          const Text('确认对端信息', style: TextStyle(fontSize: 20, fontWeight: FontWeight.w700)),
          const SizedBox(height: 12),
          for (final row in rows.entries)
            Padding(
              padding: const EdgeInsets.symmetric(vertical: 9),
              child: Row(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  Flexible(
                    flex: 2,
                    fit: FlexFit.tight,
                    child: Text(row.key, style: TextStyle(color: colors.onSurfaceVariant)),
                  ),
                  const SizedBox(width: 12),
                  Expanded(flex: 3, child: Text(row.value, textAlign: TextAlign.end)),
                ],
              ),
            ),
          const Divider(height: 28),
          Text(
            profile.manual ? '手动配对只交换$addressLabel，请确认双方角色互补、加密设置一致。' : '配对码已通过校验，请两端都确认连接。',
            style: TextStyle(color: colors.onSurfaceVariant, height: 1.5),
          ),
          const SizedBox(height: 22),
          Row(
            children: [
              Expanded(
                child: _button('重新输入', Icons.edit_outlined, widget.onReset, secondary: true),
              ),
              const SizedBox(width: 10),
              Expanded(child: _button('确认连接', Icons.check_rounded, widget.onConnect)),
            ],
          ),
        ],
      ),
    );
    // Keep our own code available until both devices have exchanged it.
    if (desktop && local.isNotEmpty) {
      return _sideBySide(width, _share(desktop: true, width: width / 2), details);
    }
    return Center(
      child: ConstrainedBox(
        constraints: const BoxConstraints(maxWidth: 520),
        child: _card(details),
      ),
    );
  }

  Widget _networkInfo({required bool desktop}) {
    final nic = widget.network.describe(profile, actual: session.localIp);
    final details = <String, String>{
      if (!profile.v6 && !lan) 'STUN 服务器': profile.stun,
      profile.v6 ? 'IPv6 地址' : 'IPv4 网卡': nic.isEmpty ? '待确认' : nic,
      '打洞端口': profile.hole == 0 ? '自动分配' : profile.hole.toString(),
    };
    final divider = Divider(height: 1, color: _line);
    return DecoratedBox(
      decoration: BoxDecoration(
        color: desktop ? colors.surface.withValues(alpha: .8) : _fill,
        borderRadius: BorderRadius.circular(16),
        border: Border.all(color: _line),
      ),
      child: Padding(
        padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 2),
        child: Column(
          children: [
            for (final info in details.entries) ...[
              if (info.key != details.keys.first) divider,
              Padding(
                padding: const EdgeInsets.symmetric(vertical: 12),
                child: Row(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    Flexible(
                      flex: 4,
                      fit: FlexFit.tight,
                      child: Text(
                        info.key,
                        style: TextStyle(fontSize: 13, color: colors.onSurfaceVariant, height: 1.5),
                      ),
                    ),
                    const SizedBox(width: 8),
                    Expanded(
                      flex: 7,
                      child: Text(
                        info.value,
                        textAlign: TextAlign.end,
                        style: const TextStyle(
                          fontSize: 14,
                          height: 1.45,
                          fontWeight: FontWeight.w600,
                        ),
                      ),
                    ),
                  ],
                ),
              ),
            ],
          ],
        ),
      ),
    );
  }

  String get _progressTitle {
    if (failed) {
      if (stunFailed) return 'STUN 探测失败';
      if (session.state == 'stopped') return '连接已停止';
      return '连接准备失败';
    }
    if (session.state == 'opening') return '正在建立连接';
    if (profile.v6) return '正在核对本机 IPv6 地址';
    if (lan) return '正在准备局域网直连';
    return '正在探测 IPv4 映射';
  }

  String get _progressNote {
    if (failed) {
      if (!stunFailed) return session.error.isEmpty ? '请检查网络设置后重试。' : session.error;
      final reason = session.error.split('。').first;
      return '$reason。请核对服务器地址和端口，确认所选网卡能访问该服务器并允许 UDP 通信。';
    }
    if (session.state == 'opening') return '请在另一台设备上也确认连接，等待双方完成 UDP 握手。';
    if (profile.v6) return '确认本机 IPv6 地址后，即可与对方交换$prompt。';
    if (lan) return '请确保另一台设备也选择了局域网直连，两台设备可以相互访问。';
    final round = session.attempt > 0 ? '正在进行第 ${session.attempt} 轮探测。' : '';
    return '$round取得映射后，就可以与对方交换$prompt。';
  }

  Widget _actions() {
    final retry = _button('重试', Icons.refresh_rounded, widget.onRetry);
    final settings = _button('修改网络设置', Icons.tune_rounded, widget.onBack, secondary: true);
    return LayoutBuilder(
      builder: (context, size) {
        if (size.maxWidth < 260 || MediaQuery.textScalerOf(context).scale(14) > 17) {
          return Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            spacing: 10,
            children: [retry, settings],
          );
        }
        return Row(
          children: [
            Expanded(flex: 4, child: retry),
            const SizedBox(width: 10),
            Expanded(flex: 6, child: settings),
          ],
        );
      },
    );
  }

  Widget _progressDetails({required bool desktop}) {
    final muted = TextStyle(color: colors.onSurfaceVariant, height: 1.65);
    return Column(
      mainAxisSize: MainAxisSize.min,
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Align(
          alignment: Alignment.centerLeft,
          child: failed
              ? _symbol(Icons.error_outline_rounded, tint: colors.error)
              : Container(
                  padding: const EdgeInsets.all(12),
                  decoration: BoxDecoration(
                    color: colors.primary.withValues(alpha: .09),
                    borderRadius: BorderRadius.circular(14),
                  ),
                  child: const SizedBox.square(
                    dimension: 22,
                    child: CircularProgressIndicator(strokeWidth: 2.5),
                  ),
                ),
        ),
        const SizedBox(height: 16),
        Semantics(
          liveRegion: true,
          child: Text(
            _progressTitle,
            style: const TextStyle(fontSize: 21, fontWeight: FontWeight.w700),
          ),
        ),
        const SizedBox(height: 10),
        Text(_progressNote, style: muted),
        if (!desktop) ...[const SizedBox(height: 18), _networkInfo(desktop: false)],
        if (failed) ...[
          const SizedBox(height: 20),
          _actions(),
          if (stunFailed && profile.stun != defaultStun && widget.onUseDefaultStun != null)
            Padding(
              padding: const EdgeInsets.only(top: 6),
              child: TextButton(
                onPressed: widget.onUseDefaultStun,
                child: const Text('改用 $defaultStun 重试', textAlign: TextAlign.center),
              ),
            ),
          if (stunFailed && widget.onUseLan != null) ...[
            Divider(height: 36, color: _line),
            Text('如果两台设备在同一局域网内且可以互访，双方都可跳过 STUN 探测。', style: muted),
            const SizedBox(height: 12),
            _button('使用局域网直连', Icons.lan_outlined, widget.onUseLan, secondary: true),
          ],
        ],
      ],
    );
  }

  Widget _progress(bool desktop, double width) {
    if (!desktop || width < 565) {
      return _card(
        Padding(padding: const EdgeInsets.all(20), child: _progressDetails(desktop: false)),
      );
    }
    final padding = EdgeInsets.symmetric(
      horizontal: (width * .045).clamp(20.0, 46.0).toDouble(),
      vertical: 25,
    );
    return _sideBySide(
      width,
      Padding(
        padding: padding,
        child: Column(
          mainAxisSize: MainAxisSize.min,
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            SizedBox(
              height: (width * .18).clamp(110.0, 174.0).toDouble(),
              child: LinkArt(
                failed: failed,
                waiting: !failed,
                dark: colors.brightness == Brightness.dark,
                server: profile.server,
              ),
            ),
            const SizedBox(height: 20),
            _networkInfo(desktop: true),
          ],
        ),
      ),
      Padding(padding: padding, child: _progressDetails(desktop: true)),
    );
  }

  Widget _body(bool desktop, double width) {
    final pairing = session.state == 'pair' && local.isNotEmpty;
    final ready = session.state == 'ready';
    final message = failed
        ? '返回连接设置可保留本次填写的内容。'
        : !pairing && !ready
        ? ''
        : profile.manual
        ? '每次连接请交换最新的$addressLabel。'
        : '请勿将配对口令和配对码一同发送。';
    return Column(
      mainAxisSize: MainAxisSize.min,
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        if (desktop) ...[
          Row(
            children: [
              Expanded(child: _identity(desktop: true)),
              _diagnose(),
            ],
          ),
          const SizedBox(height: 12),
        ],
        if (pairing)
          _pairCard(desktop, width)
        else if (ready)
          _confirm(desktop, width)
        else
          _progress(desktop, width),
        const SizedBox(height: 14),
        if (desktop)
          Row(
            children: [
              Expanded(
                child: Text(message, style: TextStyle(color: colors.onSurfaceVariant)),
              ),
              TextButton(onPressed: widget.onCancel, child: const Text('取消配对')),
            ],
          )
        else
          _diagnose(),
      ],
    );
  }

  @override
  Widget build(BuildContext context) {
    final desktop = MediaQuery.sizeOf(context).width >= 760;
    return PopScope<Object?>(
      canPop: false,
      onPopInvokedWithResult: (popped, result) {
        if (!popped) _back();
      },
      child: CallbackShortcuts(
        bindings: {const SingleActivator(LogicalKeyboardKey.escape): _back},
        child: LayoutBuilder(
          builder: (context, viewport) {
            final padding = desktop ? (viewport.maxWidth >= 850 ? 32.0 : 20.0) : 18.0;
            final wideHeader = desktop && viewport.maxHeight > 720;
            // The outer Row centers children that shrink-wrap their content.
            // Pin the title in the full-height pane and scroll only the body.
            return Padding(
              padding: EdgeInsets.symmetric(horizontal: padding),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.stretch,
                children: [
                  SizedBox(height: wideHeader ? 9 : 7),
                  _header(desktop, viewport.maxWidth - 2 * padding),
                  SizedBox(height: desktop ? 9 : 22),
                  Expanded(
                    child: SingleChildScrollView(
                      keyboardDismissBehavior: ScrollViewKeyboardDismissBehavior.onDrag,
                      padding: const EdgeInsets.only(bottom: 24),
                      child: Align(
                        alignment: Alignment.topCenter,
                        child: ConstrainedBox(
                          constraints: BoxConstraints(maxWidth: desktop ? viewport.maxWidth : 450),
                          child: LayoutBuilder(
                            builder: (context, content) => _body(desktop, content.maxWidth),
                          ),
                        ),
                      ),
                    ),
                  ),
                ],
              ),
            );
          },
        ),
      ),
    );
  }
}
