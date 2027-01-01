import 'dart:io' show Platform;

import 'package:material_ui/material_ui.dart';

import 'art.dart';
import 'dashboard_traffic.dart';
import 'model.dart';
import 'tools_pages.dart' show copyWithFeedback, showLogEntry;

const _mint = Color(0xff13b49f);
const _blue = Color(0xff4759ff);
const _accent = LinearGradient(
  colors: [Color(0xff4347ed), Color(0xff497cff)],
  begin: Alignment.topLeft,
  end: Alignment.bottomRight,
);

extension on BuildContext {
  bool get desktop => MediaQuery.sizeOf(this).width >= 760;
  bool get night => Theme.of(this).brightness == Brightness.dark;
  ColorScheme get colors => Theme.of(this).colorScheme;
  Color get muted => night ? const Color(0xffafbeda) : const Color(0xff647695);
  Color get tint => night ? const Color(0xff26365e) : const Color(0xffedf1ff);
  Color get line => night ? const Color(0xff324362) : const Color(0xffe5ebf6);
  bool get shortDesktop => desktop && MediaQuery.sizeOf(this).height <= 825;
  double get textFactor => MediaQuery.textScalerOf(this).scale(16) / 16;
}

String _status(String? state) => switch (state) {
  'starting' => '网络探测中',
  'pair' || 'ready' => '配对中',
  'opening' => '正在打洞',
  'waiting' => '等待响应',
  'live' => '已连接',
  'error' => '连接失败',
  'active' => '运行中',
  _ => '未连接',
};

String _network(Profile profile) => profile.v6 ? 'IPv6' : 'IPv4';
IconData _role(Profile profile) =>
    profile.server ? Icons.present_to_all_rounded : Icons.laptop_mac_outlined;
const _heading = TextStyle(fontSize: 17, fontWeight: FontWeight.w600, height: 1.45);

class _Surface extends StatelessWidget {
  const _Surface({
    required this.child,
    this.onTap,
    this.gradient,
    this.padding = const EdgeInsets.all(22),
    this.radius = 21,
    this.flow = false,
  });

  final Widget child;
  final VoidCallback? onTap;
  final Gradient? gradient;
  final EdgeInsetsGeometry padding;
  final double radius;
  final bool flow;

  @override
  Widget build(BuildContext context) {
    final corners = BorderRadius.circular(radius);
    final padded = Padding(padding: padding, child: child);
    final content = flow ? CustomPaint(painter: const _Waves(), child: padded) : padded;
    return DecoratedBox(
      decoration: BoxDecoration(
        borderRadius: corners,
        boxShadow: [
          BoxShadow(
            color: (gradient == _accent ? _blue : const Color(0xff304984)).withValues(
              alpha: gradient == _accent ? .22 : .085,
            ),
            blurRadius: gradient == _accent ? 15 : 23,
            offset: const Offset(0, 7),
            spreadRadius: gradient == _accent ? -4 : -6,
          ),
        ],
      ),
      child: Material(
        color: context.colors.surface,
        borderRadius: corners,
        clipBehavior: Clip.antiAlias,
        child: Ink(
          decoration: BoxDecoration(gradient: gradient, borderRadius: corners),
          child: onTap == null ? content : InkWell(onTap: onTap, child: content),
        ),
      ),
    );
  }
}

class _Tag extends StatelessWidget {
  const _Tag(this.state, {this.onColor = false});
  final String state;
  final bool onColor;
  @override
  Widget build(BuildContext context) {
    final live = state == 'live';
    final color = switch (state) {
      'live' => context.night ? const Color(0xff4be2c0) : const Color(0xff008069),
      'error' => context.colors.error,
      'off' || 'stopped' => context.muted,
      _ => context.colors.primary,
    };
    final bg = Color.alphaBlend(
      color.withValues(alpha: context.night ? .19 : .12),
      context.colors.surface,
    );
    return DecoratedBox(
      decoration: BoxDecoration(
        borderRadius: BorderRadius.circular(onColor ? 20 : 9),
        color: onColor ? Colors.white12 : bg,
        border: onColor ? Border.all(color: Colors.white30) : null,
      ),
      child: Padding(
        padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 5),
        child: Row(
          mainAxisSize: MainAxisSize.min,
          children: [
            Icon(
              Icons.circle,
              size: 8,
              color: live
                  ? const Color(0xff12d7a4)
                  : onColor
                  ? Colors.white70
                  : color,
            ),
            const SizedBox(width: 6),
            Text(
              _status(state),
              style: TextStyle(
                color: onColor ? Colors.white : color,
                fontSize: 12,
                fontWeight: FontWeight.w600,
              ),
            ),
          ],
        ),
      ),
    );
  }
}

class _Tile extends StatelessWidget {
  const _Tile(this.icon, this.title, this.onTap, {this.subtitle, this.color, this.box = false});
  final IconData icon;
  final String title;
  final VoidCallback onTap;
  final String? subtitle;
  final Color? color;
  final bool box;

  @override
  Widget build(BuildContext context) {
    final tint = color ?? context.colors.primary;
    if (box) {
      final compact = MediaQuery.sizeOf(context).width < 1040;
      return InkWell(
        onTap: onTap,
        child: Padding(
          padding: EdgeInsets.all(compact ? 16 : 24),
          child: Row(
            children: [
              Container(
                width: compact ? 42 : 51,
                height: compact ? 42 : 51,
                alignment: Alignment.center,
                decoration: BoxDecoration(
                  color: color == null ? context.tint : tint.withValues(alpha: .10),
                  borderRadius: BorderRadius.circular(16),
                ),
                child: _Outline(icon, color: tint, size: compact ? 21 : 24),
              ),
              SizedBox(width: compact ? 10 : 17),
              Expanded(
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    Text(
                      title,
                      style: TextStyle(
                        fontSize: compact ? 15 : 17,
                        fontWeight: FontWeight.w600,
                        height: 1.4,
                      ),
                    ),
                    const SizedBox(height: 5),
                    Text(
                      subtitle!,
                      style: TextStyle(
                        color: context.muted,
                        fontSize: compact ? 12 : 14,
                        height: 1.5,
                        fontWeight: FontWeight.w400,
                      ),
                    ),
                  ],
                ),
              ),
              const SizedBox(width: 6),
              Icon(Icons.chevron_right_rounded, size: 18, color: context.muted),
            ],
          ),
        ),
      );
    }
    return ListTile(
      shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(15)),
      contentPadding: const EdgeInsets.symmetric(horizontal: 6, vertical: 1),
      onTap: onTap,
      leading: Icon(icon, color: tint, size: 21),
      title: Text(
        title,
        style: TextStyle(
          fontSize: 15,
          fontWeight: context.desktop ? FontWeight.w500 : FontWeight.w600,
        ),
      ),
      subtitle: subtitle == null
          ? null
          : Text(subtitle!, style: TextStyle(color: context.muted, fontSize: 13)),
      trailing: Icon(Icons.chevron_right, color: context.muted, size: 19),
    );
  }
}

class HomePage extends StatelessWidget {
  const HomePage({
    super.key,
    required this.profiles,
    required this.activeId,
    this.activeState,
    required this.onNew,
    required this.onImport,
    required this.onGuide,
    required this.onTest,
    required this.onOpen,
  });

  final List<Profile> profiles;
  final String? activeId;
  final String? activeState;
  final VoidCallback onNew, onImport, onGuide, onTest;
  final ValueChanged<Profile> onOpen;

  @override
  Widget build(BuildContext context) {
    final desktop = context.desktop;
    final first = profiles.isEmpty;
    final list = [
      ...profiles.where((p) => p.id == activeId),
      ...profiles.where((p) => p.id != activeId),
    ];
    return LayoutBuilder(
      builder: (context, box) {
        final pad = desktop ? (box.maxWidth * .0375).clamp(19.0, 42.0).toDouble() : 22.0;
        final wide = desktop && box.maxWidth - 2 * pad > 620 * context.textFactor;
        final top = desktop ? (Platform.isWindows ? 6.0 : 23.0) : 13.0;
        return CustomScrollView(
          key: PageStorageKey('home-$first'),
          slivers: [
            SliverPadding(
              padding: EdgeInsets.fromLTRB(pad, top, pad, 0),
              sliver: SliverToBoxAdapter(
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    if (desktop) ...[
                      Row(
                        children: [
                          const Expanded(
                            child: Text(
                              '连接概览',
                              style: TextStyle(
                                fontSize: 25,
                                letterSpacing: -.5,
                                fontWeight: FontWeight.w600,
                                height: 1.4,
                              ),
                            ),
                          ),
                          if (!first)
                            TextButton.icon(
                              onPressed: onTest,
                              icon: _Outline(
                                Icons.science_outlined,
                                color: context.colors.primary,
                                size: 18,
                              ),
                              label: const Text('本机自测'),
                            ),
                        ],
                      ),
                      const SizedBox(height: 20),
                    ] else ...[
                      const SizedBox(
                        height: 48,
                        child: Row(
                          children: [
                            BrandMark(size: 32),
                            SizedBox(width: 9),
                            Flexible(
                              child: FittedBox(
                                fit: BoxFit.scaleDown,
                                child: Text(
                                  appName,
                                  style: TextStyle(
                                    fontSize: 23,
                                    letterSpacing: -.7,
                                    fontWeight: FontWeight.bold,
                                  ),
                                ),
                              ),
                            ),
                          ],
                        ),
                      ),
                      if (!first) ...[
                        const SizedBox(height: 13),
                        Row(
                          children: [
                            const Expanded(
                              child: Text(
                                '我的连接',
                                style: TextStyle(fontSize: 22, fontWeight: FontWeight.bold),
                              ),
                            ),
                            IconButton.filled(
                              onPressed: onNew,
                              tooltip: '新建连接',
                              icon: const Icon(Icons.add),
                            ),
                          ],
                        ),
                        const SizedBox(height: 12),
                      ],
                    ],
                    if (first && desktop) _desktopIntro(context, wide),
                  ],
                ),
              ),
            ),
            if (first && !desktop)
              SliverFillRemaining(hasScrollBody: false, child: _phoneIntro(context, box.maxHeight))
            else if (!first)
              SliverPadding(
                padding: EdgeInsets.fromLTRB(pad, 0, pad, 24),
                sliver: wide
                    ? SliverGrid.builder(
                        gridDelegate: SliverGridDelegateWithFixedCrossAxisCount(
                          crossAxisCount: 2,
                          mainAxisExtent: 166.0 * context.textFactor.clamp(1, 3),
                          crossAxisSpacing: 18,
                          mainAxisSpacing: 18,
                        ),
                        itemCount: list.length,
                        itemBuilder: (_, i) => _saved(context, list[i]),
                      )
                    : SliverList.separated(
                        itemBuilder: (_, i) => _saved(context, list[i]),
                        separatorBuilder: (_, i) => const SizedBox(height: 12),
                        itemCount: list.length,
                      ),
              ),
          ],
        );
      },
    );
  }

  Widget _create(BuildContext context, {bool full = false}) {
    return _Surface(
      radius: full ? 16 : 13,
      padding: EdgeInsets.zero,
      gradient: _accent,
      onTap: onNew,
      child: SizedBox(
        width: full ? double.infinity : null,
        child: Padding(
          padding: EdgeInsets.symmetric(horizontal: 20, vertical: full ? 15 : 12),
          child: Row(
            mainAxisSize: MainAxisSize.min,
            mainAxisAlignment: MainAxisAlignment.center,
            children: [
              const Icon(Icons.add, size: 21, color: Colors.white),
              const SizedBox(width: 7),
              Flexible(
                child: Text(
                  '新建连接',
                  style: TextStyle(
                    fontSize: full ? 17 : 15,
                    color: Colors.white,
                    fontWeight: FontWeight.w600,
                  ),
                ),
              ),
            ],
          ),
        ),
      ),
    );
  }

  Widget _desktopIntro(BuildContext context, bool wide) {
    final height = (MediaQuery.sizeOf(context).height * .455).clamp(288.0, 402.0).toDouble();
    final compact = MediaQuery.sizeOf(context).width < 1040;
    final art = SizedBox(
      height: wide ? height : 160,
      child: _fadeEdges(LinkArt(dark: context.night)),
    );
    final lead = Column(
      mainAxisSize: MainAxisSize.min,
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        DecoratedBox(
          decoration: BoxDecoration(color: context.tint, borderRadius: BorderRadius.circular(16)),
          child: Padding(
            padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 6),
            child: Row(
              mainAxisSize: MainAxisSize.min,
              children: [
                _Outline(Icons.link_rounded, color: context.colors.primary, size: 17),
                const SizedBox(width: 6),
                Flexible(
                  child: Text(
                    'UDP 点对点直连',
                    style: TextStyle(
                      color: context.colors.primary,
                      fontSize: 13,
                      fontWeight: FontWeight.w500,
                    ),
                  ),
                ),
              ],
            ),
          ),
        ),
        const SizedBox(height: 19),
        const FittedBox(
          fit: BoxFit.scaleDown,
          alignment: Alignment.centerLeft,
          child: Text(
            '创建你的第一条连接',
            style: TextStyle(
              fontSize: 35,
              fontWeight: FontWeight.w600,
              letterSpacing: -.6,
              height: 1.36,
            ),
          ),
        ),
        const SizedBox(height: 15),
        Text(
          '一端分享现有的 UDP 服务，\n另一端通过本地端口访问。',
          style: TextStyle(
            fontSize: compact ? 14 : 16,
            height: 1.86,
            color: context.muted,
            fontWeight: FontWeight.w400,
          ),
        ),
        const SizedBox(height: 28),
        Wrap(
          spacing: 8,
          runSpacing: 8,
          crossAxisAlignment: WrapCrossAlignment.center,
          children: [
            _createDesktop(onNew),
            TextButton.icon(
              onPressed: onImport,
              icon: _Outline(Icons.input_rounded, size: 19, color: context.muted),
              label: const Text(
                '导入配置',
                style: TextStyle(fontSize: 14, fontWeight: FontWeight.w500),
              ),
              style: TextButton.styleFrom(foregroundColor: context.muted),
            ),
          ],
        ),
      ],
    );
    final guide = _Surface(
      padding: EdgeInsets.zero,
      child: _Tile(Icons.link_rounded, '配对指南', onGuide, box: true, subtitle: '查看两台设备的连接步骤'),
    );
    final lab = _Surface(
      padding: EdgeInsets.zero,
      child: _Tile(
        Icons.science_outlined,
        '本机自测',
        onTest,
        box: true,
        subtitle: '在一台设备上体验 UDP 转发',
        color: _mint,
      ),
    );
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        _Surface(
          radius: 25,
          padding: wide
              ? EdgeInsets.fromLTRB(compact ? 28 : 42, 0, 13, 0)
              : const EdgeInsets.all(24),
          gradient: LinearGradient(
            begin: const Alignment(-.79, -.3),
            end: const Alignment(1, .38),
            colors: [context.colors.surface, context.tint],
          ),
          child: wide
              ? Row(
                  children: [
                    Expanded(
                      flex: 47,
                      child: Padding(
                        padding: const EdgeInsets.symmetric(vertical: 24),
                        child: lead,
                      ),
                    ),
                    Expanded(flex: 53, child: art),
                  ],
                )
              : Column(children: [art, lead]),
        ),
        const SizedBox(height: 26),
        const Text('快速开始', style: _heading),
        const SizedBox(height: 16),
        if (wide)
          Row(
            children: [
              Expanded(child: guide),
              const SizedBox(width: 18),
              Expanded(child: lab),
            ],
          )
        else ...[
          guide,
          const SizedBox(height: 12),
          lab,
        ],
        const SizedBox(height: 28),
      ],
    );
  }

  Widget _phoneIntro(BuildContext context, double height) {
    final small = height < 585;
    return Padding(
      padding: const EdgeInsets.symmetric(horizontal: 26, vertical: 20),
      child: Column(
        mainAxisAlignment: MainAxisAlignment.center,
        children: [
          ConstrainedBox(
            constraints: BoxConstraints(maxWidth: 450, maxHeight: small ? 143 : 245),
            child: AspectRatio(aspectRatio: 1.5, child: LinkArt(dark: context.night)),
          ),
          SizedBox(height: small ? 10 : 34),
          const Text(
            '连接两台设备',
            textAlign: TextAlign.center,
            style: TextStyle(fontSize: 28, fontWeight: FontWeight.w800, letterSpacing: -.7),
          ),
          const SizedBox(height: 12),
          Text(
            '一端分享 UDP 服务\n另一端通过本地端口访问',
            textAlign: TextAlign.center,
            style: TextStyle(color: context.muted, fontSize: 15, height: 1.7),
          ),
          SizedBox(height: small ? 19 : 34),
          ConstrainedBox(
            constraints: const BoxConstraints(maxWidth: 440),
            child: _create(context, full: true),
          ),
          const SizedBox(height: 6),
          TextButton(onPressed: onGuide, child: const Text('了解配对步骤')),
        ],
      ),
    );
  }

  Widget _saved(BuildContext context, Profile profile) {
    final selected = profile.id == activeId;
    final state = selected ? activeState ?? 'active' : 'off';
    final style = TextStyle(
      color: selected ? Colors.white : context.colors.onSurface,
      fontWeight: context.desktop ? FontWeight.w600 : FontWeight.bold,
      fontSize: context.desktop ? 19 : 16,
    );
    final icon = Container(
      padding: const EdgeInsets.all(10),
      decoration: BoxDecoration(
        color: selected ? Colors.white24 : context.tint,
        borderRadius: BorderRadius.circular(14),
      ),
      child: _Outline(
        _role(profile),
        color: selected ? Colors.white : context.colors.primary,
        size: 22,
      ),
    );
    final addressStyle = TextStyle(
      fontSize: context.desktop ? 14 : 13,
      color: selected ? Colors.white : context.muted,
    );
    final arrow = Icon(Icons.chevron_right, size: 19, color: addressStyle.color);
    final name = Text(profile.title, maxLines: 1, overflow: TextOverflow.ellipsis, style: style);
    final address = Text(
      '${_network(profile)} · ${profile.endpoint}',
      maxLines: 1,
      overflow: TextOverflow.ellipsis,
      style: addressStyle,
    );
    final tag = _Tag(state);
    final compact = !context.desktop && context.textFactor < 1.4;
    return _Surface(
      padding: EdgeInsets.all(compact ? 14 : 21),
      gradient: selected ? _accent : null,
      flow: selected && context.desktop,
      onTap: () => onOpen(profile),
      child: compact
          ? Row(
              children: [
                icon,
                const SizedBox(width: 10),
                Expanded(
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [name, const SizedBox(height: 5), address],
                  ),
                ),
                const SizedBox(width: 8),
                tag,
                arrow,
              ],
            )
          : Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              mainAxisAlignment: MainAxisAlignment.spaceBetween,
              children: [
                Row(mainAxisAlignment: MainAxisAlignment.spaceBetween, children: [icon, tag]),
                const SizedBox(height: 16),
                name,
                const SizedBox(height: 5),
                Row(
                  children: [
                    Expanded(child: address),
                    arrow,
                  ],
                ),
              ],
            ),
    );
  }
}

class DetailPage extends StatelessWidget {
  const DetailPage({
    super.key,
    required this.profile,
    required this.session,
    required this.logs,
    required this.onBack,
    required this.onConnect,
    required this.onDisconnect,
    required this.onEdit,
    required this.onDelete,
    required this.onDiagnose,
    required this.onLogs,
    required this.onInfo,
  });

  final Profile profile;
  final SessionView? session;
  final List<LogEntry> logs;
  final VoidCallback onBack, onConnect, onDisconnect, onEdit, onDelete, onDiagnose, onLogs, onInfo;

  String get _state => session?.state ?? 'off';
  bool get _running => !{'off', 'error', 'stopped'}.contains(_state);
  bool get _live => _state == 'live';
  bool get _failed => _state == 'error';
  bool get _waiting => _state == 'waiting';
  String get _localTitle => profile.server ? '本机服务地址' : '本机访问地址';
  String get _peerTitle => profile.manual
      ? '对端打洞地址'
      : profile.server
      ? '对端监听（配对码）'
      : '对端服务（配对码）';
  String get _peer =>
      _waiting || _live ? (profile.manual ? session?.peerHole : session?.peerService) ?? '' : '';
  String get _method => profile.manual ? '手动配对' : '交换配对码';
  String get _hole {
    final mapped = session?.localHole ?? '';
    if (_running && mapped.isNotEmpty) return mapped;
    return profile.hole == 0 ? '自动分配' : '端口 ${profile.hole}';
  }

  LinearGradient get _background => LinearGradient(
    colors: _failed
        ? const [Color(0xffad405f), Color(0xffd76641)]
        : !_running
        ? const [Color(0xff3d4f77), Color(0xff627dab)]
        : const [Color(0xff3f42e4), Color(0xff455bfe), Color(0xff467eff)],
  );

  @override
  Widget build(BuildContext context) => context.desktop
      ? LayoutBuilder(builder: (context, box) => _desktopView(context, box.maxWidth))
      : _mobileView(context);

  Widget _header(BuildContext context) {
    final phone = !context.desktop;
    final color = phone ? Colors.white : context.colors.onSurface;
    final bg = phone ? Colors.white12 : context.colors.surface;
    return Row(
      children: [
        IconButton.filled(
          style: IconButton.styleFrom(backgroundColor: bg, foregroundColor: color),
          tooltip: '返回',
          onPressed: onBack,
          icon: Icon(phone ? Icons.chevron_left_rounded : Icons.arrow_back, size: 21),
        ),
        const SizedBox(width: 10),
        Expanded(
          child: Text(
            profile.title,
            maxLines: 1,
            overflow: TextOverflow.ellipsis,
            textAlign: phone ? TextAlign.center : TextAlign.start,
            style: TextStyle(
              color: color,
              fontSize: phone ? 17 : 24,
              fontWeight: phone ? FontWeight.bold : FontWeight.w600,
            ),
          ),
        ),
        if (!phone)
          TextButton.icon(
            onPressed: onDiagnose,
            label: const Text('网络诊断'),
            icon: const Icon(Icons.wifi_rounded, size: 18),
          ),
        const SizedBox(width: 10),
        Material(
          color: bg,
          shape: const CircleBorder(),
          child: PopupMenuButton<VoidCallback>(
            tooltip: '更多操作',
            icon: Icon(Icons.more_horiz, size: 22, color: color),
            shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(16)),
            onSelected: (action) => action(),
            itemBuilder: (context) {
              PopupMenuItem<VoidCallback> action(
                String title,
                IconData icon,
                VoidCallback callback, {
                bool danger = false,
              }) {
                final c = danger ? context.colors.error : context.colors.onSurface;
                return PopupMenuItem(
                  value: callback,
                  child: Row(
                    children: [
                      Icon(icon, color: c, size: 20),
                      const SizedBox(width: 10),
                      Flexible(
                        child: Text(title, style: TextStyle(color: c)),
                      ),
                    ],
                  ),
                );
              }

              return [
                action('连接信息', Icons.info_outline_rounded, onInfo),
                if (phone) action('网络诊断', Icons.wifi_rounded, onDiagnose),
                if (_running) action('编辑连接', Icons.edit_outlined, onEdit),
                if (phone && _running) action('连接日志', Icons.list_alt_rounded, onLogs),
                action('删除连接', Icons.delete_outline, onDelete, danger: true),
              ];
            },
          ),
        ),
      ],
    );
  }

  Widget _primary(BuildContext context) {
    final desktop = context.desktop;
    final label = _running
        ? (_live || _waiting ? '断开连接' : '取消连接')
        : _failed
        ? '重新配对'
        : '开始配对';
    final accent = !desktop && !_running;
    return FilledButton.icon(
      onPressed: _running ? onDisconnect : onConnect,
      icon: Icon(_running ? Icons.power_settings_new_rounded : Icons.link_rounded, size: 21),
      label: Text(
        label,
        style: TextStyle(
          fontSize: desktop ? 14 : 17,
          fontWeight: desktop ? FontWeight.w500 : FontWeight.w600,
        ),
      ),
      style: FilledButton.styleFrom(
        foregroundColor: accent
            ? Colors.white
            : desktop
            ? context.colors.primary
            : context.colors.onSurface,
        backgroundColor: accent ? _blue : context.colors.surface,
        minimumSize: Size(0, desktop ? 40 : 52),
        side: !desktop && _running ? BorderSide(color: context.line) : null,
        padding: const EdgeInsets.symmetric(horizontal: 18, vertical: 10),
        shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(desktop ? 12 : 17)),
      ),
    );
  }

  Widget _copyButton(BuildContext context) => IconButton(
    tooltip: '复制地址',
    onPressed: () => copyWithFeedback(context, profile.access, '地址'),
    icon: const Icon(Icons.copy_rounded, size: 20),
    style: IconButton.styleFrom(
      foregroundColor: context.desktop ? Colors.white : context.colors.primary,
      backgroundColor: context.desktop ? Colors.white12 : context.tint,
      shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(12)),
    ),
  );

  Widget _meta(BuildContext context) {
    final pc = context.desktop;
    return DefaultTextStyle.merge(
      style: TextStyle(color: Colors.white, fontSize: pc ? 13 : 14, fontWeight: FontWeight.w500),
      child: Wrap(
        alignment: pc ? WrapAlignment.start : WrapAlignment.center,
        crossAxisAlignment: WrapCrossAlignment.center,
        spacing: 9,
        runSpacing: 5,
        children: [
          if (pc) _Tag(_state, onColor: true),
          Text('${_network(profile)}${_live && !pc ? ' 直连' : ' · UDP'}'),
          if (!pc) const Icon(Icons.circle, color: Colors.white60, size: 3),
          Row(
            mainAxisSize: MainAxisSize.min,
            children: [
              Icon(
                profile.secure ? Icons.lock_outline_rounded : Icons.lock_open_rounded,
                color: Colors.white,
                size: 15,
              ),
              const SizedBox(width: 5),
              Flexible(
                child: Text(
                  profile.secure
                      ? _running
                            ? '已加密'
                            : '加密已开启'
                      : '明文转发',
                ),
              ),
            ],
          ),
        ],
      ),
    );
  }

  Widget _desktopView(BuildContext context, double width) {
    final wide = width >= 725 * context.textFactor;
    final pad = width < 780 ? 18.0 : (width * .0375).clamp(22.0, 42.0).toDouble();
    final gap = context.shortDesktop ? 13.0 : 16.0;
    final flow = _live ? TrafficPanel(rates: session!.rates) : _actions(context);
    final parameters = _parameters(context);
    return ListView(
      key: PageStorageKey('desktop-detail-${profile.id}'),
      padding: EdgeInsets.fromLTRB(pad, Platform.isWindows ? 5 : 18, pad, 22),
      children: [
        _header(context),
        SizedBox(height: gap),
        _desktopHero(context),
        SizedBox(height: gap),
        if (_running && !_live || _failed) ...[_explanation(context), const SizedBox(height: 16)],
        if (wide)
          Row(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              Expanded(flex: 57, child: flow),
              const SizedBox(width: 18),
              Expanded(flex: 43, child: parameters),
            ],
          )
        else ...[
          flow,
          const SizedBox(height: 15),
          parameters,
        ],
        SizedBox(height: gap),
        _recent(context),
      ],
    );
  }

  Widget _desktopHero(BuildContext context) {
    final address = profile.access;
    final caption = Text(_localTitle, style: const TextStyle(color: Colors.white, fontSize: 14));
    return _Surface(
      gradient: _background,
      radius: 24,
      padding: context.shortDesktop
          ? const EdgeInsets.fromLTRB(31, 15, 11, 15)
          : const EdgeInsets.fromLTRB(34, 20, 12, 20),
      child: LayoutBuilder(
        builder: (context, box) {
          final showArt = box.maxWidth >= 480 && context.textFactor < 1.6;
          final meta = Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              _meta(context),
              const SizedBox(height: 13),
              caption,
              const SizedBox(height: 3),
              Row(
                children: [
                  Flexible(
                    child: Text(
                      address,
                      style: TextStyle(
                        color: Colors.white,
                        fontFamily: "Segoe UI",
                        fontSize: address.length <= 16 ? (box.maxWidth > 710 ? 36 : 26) : 22,
                        fontWeight: FontWeight.w600,
                        letterSpacing: -.7,
                      ),
                    ),
                  ),
                  const SizedBox(width: 8),
                  _copyButton(context),
                ],
              ),
              const SizedBox(height: 14),
              _primary(context),
            ],
          );
          if (!showArt) return meta;
          return Row(
            children: [
              Expanded(flex: 52, child: meta),
              Expanded(
                flex: 48,
                child: SizedBox(
                  height: context.shortDesktop ? 159 : 174,
                  child: _fadeEdges(
                    LinkArt(
                      connected: _live,
                      dark: context.night,
                      waiting: !_live && _running,
                      failed: _failed,
                      server: profile.server,
                      onColor: true,
                    ),
                  ),
                ),
              ),
            ],
          );
        },
      ),
    );
  }

  Widget _mobileView(BuildContext context) {
    final height = MediaQuery.sizeOf(context).height;
    final compact = height < 735;
    final gradient = _background;
    final pad = MediaQuery.sizeOf(context).width < 360 ? 16.0 : 22.0;
    return Column(
      children: [
        Expanded(
          child: ListView(
            key: PageStorageKey('phone-detail-${profile.id}'),
            padding: EdgeInsets.zero,
            children: [
              DecoratedBox(
                decoration: BoxDecoration(gradient: gradient),
                child: Column(
                  children: [
                    Padding(
                      padding: EdgeInsets.fromLTRB(pad - 4, 7, pad - 4, 0),
                      child: _header(context),
                    ),
                    SizedBox(
                      height: compact ? 95 : (height * .16).clamp(104.0, 142.0).toDouble(),
                      width: double.infinity,
                      child: SignalArt(
                        connected: _live,
                        failed: _failed,
                        disconnected: !_running && !_failed,
                        opening: _state == 'opening',
                      ),
                    ),
                    Text(
                      _status(_state),
                      style: TextStyle(
                        fontSize: compact ? 24 : 28,
                        fontWeight: FontWeight.w700,
                        color: Colors.white,
                      ),
                    ),
                    const SizedBox(height: 6),
                    _meta(context),
                    SizedBox(height: compact ? 17 : 25),
                  ],
                ),
              ),
              Stack(
                children: [
                  Positioned(
                    left: 0,
                    right: 0,
                    top: 0,
                    height: 39,
                    child: DecoratedBox(decoration: BoxDecoration(gradient: gradient)),
                  ),
                  Center(
                    child: ConstrainedBox(
                      constraints: const BoxConstraints(maxWidth: 500),
                      child: Padding(
                        padding: EdgeInsets.fromLTRB(pad, 0, pad, 14),
                        child: Column(
                          crossAxisAlignment: CrossAxisAlignment.stretch,
                          children: [
                            _Surface(
                              padding: EdgeInsets.all(compact ? 16 : 20),
                              child: Column(
                                children: [
                                  Row(
                                    children: [
                                      Expanded(
                                        child: Column(
                                          crossAxisAlignment: CrossAxisAlignment.start,
                                          children: [
                                            Text(
                                              _localTitle,
                                              style: TextStyle(color: context.muted),
                                            ),
                                            const SizedBox(height: 4),
                                            Text(
                                              profile.access,
                                              style: TextStyle(
                                                fontSize: profile.access.length > 17 || compact
                                                    ? 19
                                                    : 23,
                                                fontWeight: FontWeight.w700,
                                              ),
                                            ),
                                          ],
                                        ),
                                      ),
                                      const SizedBox(width: 6),
                                      _copyButton(context),
                                    ],
                                  ),
                                  if (_peer.isNotEmpty) ...[
                                    Divider(height: 26, color: context.line),
                                    _pair(context, _peerTitle, _peer),
                                  ],
                                ],
                              ),
                            ),
                            SizedBox(height: compact ? 12 : 16),
                            if (_live)
                              TrafficPanel(rates: session!.rates)
                            else
                              _explanation(context),
                            if (!_running) ...[const SizedBox(height: 13), _actions(context)],
                          ],
                        ),
                      ),
                    ),
                  ),
                ],
              ),
            ],
          ),
        ),
        Padding(
          padding: EdgeInsets.fromLTRB(pad, 8, pad, 16),
          child: SizedBox(width: 456, child: _primary(context)),
        ),
      ],
    );
  }

  Widget _pair(BuildContext context, String title, String value) {
    final left = Text(title, style: TextStyle(color: context.muted, fontSize: 13));
    final right = Text(
      value,
      textAlign: TextAlign.right,
      style: TextStyle(
        fontWeight: context.desktop ? FontWeight.w500 : FontWeight.w600,
        fontSize: 13,
      ),
    );
    if (context.textFactor > 1.3) {
      return Column(crossAxisAlignment: CrossAxisAlignment.start, children: [left, right]);
    }
    return Row(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Flexible(flex: 47, fit: FlexFit.tight, child: left),
        const SizedBox(width: 7),
        Flexible(flex: 53, fit: FlexFit.tight, child: right),
      ],
    );
  }

  Widget _parameters(BuildContext context) {
    final rows = [
      _pair(context, '本机角色', profile.role),
      if (_peer.isNotEmpty) _pair(context, _peerTitle, _peer),
      _pair(context, '本机打洞地址', _hole),
      _pair(context, '配对方式', _method),
      _pair(context, '数据加密', profile.secure ? 'XChaCha20-Poly1305' : '关闭'),
    ];
    return _Surface(
      child: ConstrainedBox(
        constraints: BoxConstraints(minHeight: context.shortDesktop ? 175 : 198),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.stretch,
          mainAxisAlignment: MainAxisAlignment.spaceBetween,
          children: [
            _title(context, Icons.route_outlined, '连接参数'),
            for (final row in rows) Padding(padding: const EdgeInsets.only(top: 8), child: row),
          ],
        ),
      ),
    );
  }

  Widget _title(BuildContext context, IconData icon, String title) => Row(
    children: [
      icon == Icons.monitor_heart_outlined
          ? _Outline(icon, color: context.colors.primary, size: 21)
          : Icon(icon, color: context.colors.primary, size: 21),
      const SizedBox(width: 8),
      Flexible(child: Text(title, style: _heading)),
    ],
  );

  Widget _actions(BuildContext context) {
    final pc = context.desktop;
    final completed = _waiting
        ? 2
        : _state == 'opening'
        ? 1
        : 0;
    return _Surface(
      padding: EdgeInsets.symmetric(horizontal: pc ? 20 : 14, vertical: pc ? 20 : 5),
      child: ConstrainedBox(
        constraints: BoxConstraints(
          minHeight: pc
              ? context.shortDesktop
                    ? 179
                    : 202
              : 0,
        ),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.stretch,
          mainAxisAlignment: MainAxisAlignment.spaceBetween,
          children: [
            if (pc)
              _title(context, _running ? Icons.timeline : Icons.tune, _running ? '连接进度' : '连接操作'),
            if (_running)
              Wrap(
                alignment: WrapAlignment.spaceEvenly,
                spacing: 9,
                runSpacing: 8,
                children: [
                  for (final (i, label) in ['完成配对', 'UDP 打洞', '业务响应'].indexed)
                    Column(
                      mainAxisSize: MainAxisSize.min,
                      children: [
                        Icon(
                          i < completed ? Icons.check_circle_rounded : Icons.schedule_rounded,
                          color: i < completed ? context.colors.primary : context.muted,
                        ),
                        const SizedBox(height: 6),
                        Text(label, style: TextStyle(color: context.muted, fontSize: 13)),
                      ],
                    ),
                ],
              )
            else
              _Tile(Icons.edit_outlined, '编辑连接', onEdit, subtitle: pc ? '修改本机地址、网络和配对方式' : null),
            if (!pc) Divider(color: context.line, height: 1),
            _Tile(Icons.list_alt_rounded, '连接日志', onLogs, subtitle: pc ? '查看本次启动记录' : null),
          ],
        ),
      ),
    );
  }

  Widget _explanation(BuildContext context) {
    final (title, message) = switch (_state) {
      'error' => ('连接失败', session!.error.isNotEmpty ? session!.error : '请检查网卡、对端打洞地址和防火墙设置。'),
      'waiting' => (
        '本机代理已启动',
        profile.server ? '等待对端的请求和本机 UDP 服务回复。' : '请用应用访问上方地址，收到服务响应后即可验证往返转发。',
      ),
      'opening' => ('正在打洞', '两端正在进行 UDP 握手。'),
      'starting' => ('正在探测网络', '正在获取本机打洞地址。'),
      'pair' || 'ready' => ('等待配对', '两端交换信息并确认后开始打洞。'),
      _ => ('配置已保留', '使用前请重新交换配对信息。'),
    };
    return _Surface(
      padding: const EdgeInsets.symmetric(horizontal: 18, vertical: 14),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          Row(
            children: [
              Icon(
                Icons.info_outline,
                size: 19,
                color: _failed ? context.colors.error : context.colors.primary,
              ),
              const SizedBox(width: 7),
              Expanded(
                child: Text(title, style: const TextStyle(fontWeight: FontWeight.w600)),
              ),
            ],
          ),
          const SizedBox(height: 6),
          Text(message, style: TextStyle(fontSize: 14, color: context.muted, height: 1.5)),
          if (_waiting)
            TextButton(onPressed: () => _troubleshoot(context), child: const Text('排查原因')),
        ],
      ),
    );
  }

  Future<void> _troubleshoot(BuildContext context) async {
    final viewLogs = await showDialog<bool>(
      context: context,
      builder: (context) => AlertDialog(
        title: const Text('没有收到服务响应'),
        scrollable: true,
        content: Text(
          '请检查以下几项，再通过应用发送请求。\n\n'
          '1. 访问端的应用已向本机监听地址发送 UDP 请求。\n\n'
          '2. 服务端指定的 UDP 服务正在运行，能够接收请求并回复。\n\n'
          '3. ${profile.secure ? '两端均已开启加密，本端和对端种子交叉对应。' : '双方均已关闭数据加密。'}',
        ),
        actions: [
          TextButton(onPressed: () => Navigator.pop(context), child: const Text('继续等待')),
          FilledButton(onPressed: () => Navigator.pop(context, true), child: const Text('查看日志')),
        ],
      ),
    );
    if (viewLogs == true && context.mounted) onLogs();
  }

  Widget _recent(BuildContext context) => _Surface(
    padding: EdgeInsets.symmetric(horizontal: 22, vertical: context.shortDesktop ? 9 : 12),
    child: Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Row(
          children: [
            Expanded(child: _title(context, Icons.monitor_heart_outlined, '最近活动')),
            if (_live)
              TextButton.icon(
                onPressed: onLogs,
                icon: const Icon(Icons.chevron_right, size: 16),
                iconAlignment: IconAlignment.end,
                label: const Text('全部日志'),
              ),
          ],
        ),
        if (logs.isEmpty)
          Padding(
            padding: const EdgeInsets.only(top: 12),
            child: Text('暂无活动', style: TextStyle(color: context.muted)),
          ),
        for (final log in logs.take(3))
          InkWell(
            onTap: () => showLogEntry(context, log),
            borderRadius: BorderRadius.circular(9),
            child: Padding(
              padding: EdgeInsets.symmetric(horizontal: 4, vertical: context.shortDesktop ? 6 : 8),
              child: Row(
                children: [
                  Icon(Icons.circle, size: 7, color: log.error ? context.colors.error : _mint),
                  const SizedBox(width: 11),
                  Expanded(
                    child: Text.rich(
                      TextSpan(
                        children: [
                          TextSpan(
                            text: log.title,
                            style: TextStyle(
                              color: context.colors.onSurface,
                              fontWeight: FontWeight.w500,
                            ),
                          ),
                          TextSpan(
                            text: '   ${log.detail}',
                            style: TextStyle(color: context.muted),
                          ),
                        ],
                      ),
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: const TextStyle(fontSize: 13),
                    ),
                  ),
                  const SizedBox(width: 12),
                  Text(
                    log.time.toLocal().toString().substring(11, 19),
                    style: TextStyle(color: context.muted, fontSize: 12),
                  ),
                  Icon(Icons.chevron_right, size: 17, color: context.muted),
                ],
              ),
            ),
          ),
      ],
    ),
  );
}

class DesktopSidebar extends StatelessWidget {
  const DesktopSidebar({
    super.key,
    required this.page,
    required this.profiles,
    required this.currentId,
    required this.activeId,
    required this.activeState,
    required this.onNew,
    required this.onHome,
    required this.onLogs,
    required this.onSettings,
    required this.onImport,
    required this.onOpen,
  });

  final String page;
  final List<Profile> profiles;
  final String? currentId, activeId, activeState;
  final VoidCallback onNew, onHome, onLogs, onSettings, onImport;
  final ValueChanged<Profile> onOpen;

  @override
  Widget build(BuildContext context) {
    final screen = MediaQuery.sizeOf(context).width;
    final railWidth = (screen * .205).clamp(screen < 970 ? 183.0 : 205.0, 248.0).toDouble();
    final tight = railWidth < 222;
    final inset = tight ? 11.0 : 19.0;
    final empty = page == 'home' && profiles.isEmpty;
    final add = !empty && page != 'edit' && page != 'pair';
    return DecoratedBox(
      decoration: BoxDecoration(
        color: context.night ? const Color(0xff151f35) : const Color(0xfff9fbff),
        border: Border(right: BorderSide(color: context.line)),
        boxShadow: const [
          BoxShadow(
            color: Color(0x111c3764),
            blurRadius: 30,
            spreadRadius: -16,
            offset: Offset(6, 0),
          ),
        ],
      ),
      child: Material(
        type: MaterialType.transparency,
        child: SizedBox(
          width: railWidth,
          child: Padding(
            padding: EdgeInsets.fromLTRB(inset, 25, inset, 17),
            child: LayoutBuilder(
              builder: (context, box) {
                final header = <Widget>[
                  Padding(
                    padding: const EdgeInsets.only(left: 2, bottom: 26),
                    child: FittedBox(
                      fit: BoxFit.scaleDown,
                      alignment: Alignment.centerLeft,
                      child: Row(
                        children: [
                          BrandMark(size: tight ? 29 : 34),
                          SizedBox(width: tight ? 7 : 9),
                          Text(
                            appName,
                            style: TextStyle(
                              fontSize: tight ? 18 : 21,
                              fontFamily: 'Segoe UI',
                              fontWeight: FontWeight.w700,
                              letterSpacing: -.65,
                            ),
                          ),
                        ],
                      ),
                    ),
                  ),
                  if (add) ...[_createDesktop(onNew, stretch: true), const SizedBox(height: 18)],
                  _nav(context, Icons.grid_view, '连接概览', onHome, page == 'home'),
                  const SizedBox(height: 2),
                  _nav(context, Icons.monitor_heart_outlined, '运行日志', onLogs, page == 'logs'),
                ];
                final footer = <Widget>[
                  Divider(height: 26, thickness: 1, color: context.line),
                  if (!empty) _nav(context, Icons.input_rounded, '导入配置', onImport, false),
                  const SizedBox(height: 2),
                  _nav(context, Icons.settings_outlined, '设置', onSettings, page == 'settings'),
                ];
                final saved = <Widget>[
                  if (page != 'home') ...[
                    Divider(height: 32, thickness: 1, color: context.line),
                    Padding(
                      padding: const EdgeInsets.fromLTRB(12, 8, 11, 12),
                      child: Row(
                        children: [
                          Expanded(
                            child: Text(
                              '我的连接',
                              style: TextStyle(
                                color: context.muted,
                                fontSize: 13,
                                fontWeight: FontWeight.w500,
                              ),
                            ),
                          ),
                          Container(
                            padding: const EdgeInsets.symmetric(horizontal: 7, vertical: 2),
                            decoration: BoxDecoration(
                              borderRadius: BorderRadius.circular(8),
                              color: Theme.of(context).scaffoldBackgroundColor,
                            ),
                            child: Text(
                              '${profiles.length}',
                              style: TextStyle(
                                color: context.muted,
                                fontSize: 12,
                                fontFamily: 'Segoe UI',
                                fontWeight: FontWeight.w600,
                              ),
                            ),
                          ),
                        ],
                      ),
                    ),
                    if (profiles.isEmpty)
                      Padding(
                        padding: const EdgeInsets.all(12),
                        child: Text(
                          '保存后在这里切换',
                          style: TextStyle(color: context.muted, fontSize: 12),
                        ),
                      ),
                  ],
                ];
                final showProfiles = page != 'home' && profiles.isNotEmpty;
                if (box.maxHeight < 450 * context.textFactor) {
                  return ListView(
                    children: [
                      ...header,
                      ...saved,
                      if (showProfiles)
                        for (final profile in profiles) _profile(context, profile, tight),
                      ...footer,
                    ],
                  );
                }
                return Column(
                  crossAxisAlignment: CrossAxisAlignment.stretch,
                  children: [
                    ...header,
                    ...saved,
                    Expanded(
                      child: showProfiles
                          ? ListView.builder(
                              itemCount: profiles.length,
                              itemBuilder: (_, i) => _profile(context, profiles[i], tight),
                            )
                          : const SizedBox.shrink(),
                    ),
                    ...footer,
                  ],
                );
              },
            ),
          ),
        ),
      ),
    );
  }

  Widget _nav(BuildContext context, IconData icon, String title, VoidCallback tap, bool selected) {
    final ink = selected ? context.colors.primary : context.muted;
    return Semantics(
      selected: selected,
      button: true,
      child: Material(
        color: selected ? context.tint : Colors.transparent,
        borderRadius: BorderRadius.circular(13),
        child: InkWell(
          onTap: tap,
          hoverColor: context.tint,
          borderRadius: BorderRadius.circular(13),
          child: ConstrainedBox(
            constraints: const BoxConstraints(minHeight: 45),
            child: Padding(
              padding: const EdgeInsets.symmetric(horizontal: 13, vertical: 10),
              child: Row(
                children: [
                  _Outline(icon, color: ink, size: 20),
                  const SizedBox(width: 11),
                  Expanded(
                    child: Text(
                      title,
                      style: TextStyle(
                        color: ink,
                        fontSize: 14,
                        fontWeight: selected ? FontWeight.w500 : FontWeight.w400,
                        letterSpacing: .12,
                      ),
                    ),
                  ),
                ],
              ),
            ),
          ),
        ),
      ),
    );
  }

  Widget _profile(BuildContext context, Profile p, bool compact) {
    final selected = page == 'detail' && p.id == currentId;
    final state = p.id == activeId ? (activeState ?? 'active') : 'off';
    final ink = selected ? context.colors.primary : context.muted;
    return Padding(
      padding: const EdgeInsets.only(bottom: 3),
      child: Material(
        color: selected ? context.tint : Colors.transparent,
        borderRadius: BorderRadius.circular(13),
        child: InkWell(
          onTap: () => onOpen(p),
          hoverColor: context.tint,
          borderRadius: BorderRadius.circular(13),
          child: Padding(
            padding: EdgeInsets.symmetric(horizontal: compact ? 8 : 12, vertical: 11),
            child: Row(
              children: [
                _Outline(_role(p), color: ink, size: 21),
                SizedBox(width: compact ? 8 : 11),
                Expanded(
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Text(
                        p.title,
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: TextStyle(
                          color: selected ? ink : context.colors.onSurface,
                          fontSize: 14,
                          fontWeight: FontWeight.w500,
                        ),
                      ),
                      const SizedBox(height: 4),
                      Text(
                        '${_network(p)} · ${_status(state)}',
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: TextStyle(color: ink, fontSize: 12),
                      ),
                    ],
                  ),
                ),
                const SizedBox(width: 4),
                Icon(
                  Icons.circle,
                  size: 8,
                  color: state == 'live'
                      ? const Color(0xff10bd92)
                      : state == 'off'
                      ? context.muted
                      : context.colors.primary,
                ),
              ],
            ),
          ),
        ),
      ),
    );
  }
}

Widget _createDesktop(VoidCallback onTap, {bool stretch = false}) => _Surface(
  padding: EdgeInsets.zero,
  gradient: _accent,
  radius: 14,
  onTap: onTap,
  child: ConstrainedBox(
    constraints: const BoxConstraints(minHeight: 46),
    child: Padding(
      padding: EdgeInsets.symmetric(horizontal: stretch ? 10 : 21, vertical: 10),
      child: Row(
        mainAxisSize: stretch ? MainAxisSize.max : MainAxisSize.min,
        mainAxisAlignment: MainAxisAlignment.center,
        children: [
          const Icon(Icons.add, size: 19, color: Colors.white),
          const SizedBox(width: 8),
          const Flexible(
            child: Text(
              '新建连接',
              style: TextStyle(color: Colors.white, fontSize: 15, fontWeight: FontWeight.w500),
            ),
          ),
        ],
      ),
    ),
  ),
);

class _Outline extends StatelessWidget {
  const _Outline(this.icon, {required this.color, this.size = 21});
  final IconData icon;
  final Color color;
  final double size;
  @override
  Widget build(BuildContext context) {
    if (icon == Icons.settings_outlined) return Icon(icon, color: color, size: size);
    return CustomPaint(size: Size.square(size), painter: _StrokeIcon(icon, color));
  }
}

class _StrokeIcon extends CustomPainter {
  const _StrokeIcon(this.icon, this.color);
  final IconData icon;
  final Color color;

  @override
  void paint(Canvas canvas, Size size) {
    canvas.scale(size.width / 24, size.height / 24);
    final pen = Paint()
      ..style = PaintingStyle.stroke
      ..strokeWidth = 1.8
      ..strokeCap = StrokeCap.round
      ..strokeJoin = StrokeJoin.round
      ..color = color;
    void box(double x, double y, double w, double h, double r) {
      canvas.drawRRect(RRect.fromRectAndRadius(Rect.fromLTWH(x, y, w, h), Radius.circular(r)), pen);
    }

    if (icon == Icons.grid_view) {
      for (final x in [3.0, 14.0]) {
        for (final y in [3.0, 14.0]) {
          box(x, y, 7, 7, 1);
        }
      }
    } else if (icon == Icons.monitor_heart_outlined) {
      canvas.drawPath(
        Path()
          ..moveTo(2, 12)
          ..lineTo(7, 12)
          ..lineTo(10, 3)
          ..lineTo(15, 21)
          ..lineTo(18, 12)
          ..lineTo(22, 12),
        pen,
      );
    } else if (icon == Icons.input_rounded) {
      canvas.drawPath(
        Path()
          ..moveTo(3, 11)
          ..lineTo(3, 19)
          ..quadraticBezierTo(3, 21, 5, 21)
          ..lineTo(19, 21)
          ..quadraticBezierTo(21, 21, 21, 19)
          ..lineTo(21, 11)
          ..moveTo(12, 3)
          ..lineTo(12, 15)
          ..moveTo(7, 10)
          ..lineTo(12, 15)
          ..lineTo(17, 10),
        pen,
      );
    } else if (icon == Icons.science_outlined) {
      canvas.drawPath(
        Path()
          ..moveTo(8, 3)
          ..lineTo(16, 3)
          ..moveTo(10, 3)
          ..lineTo(10, 9)
          ..lineTo(3.7, 18.5)
          ..quadraticBezierTo(2, 21, 5, 21)
          ..lineTo(19, 21)
          ..quadraticBezierTo(22, 21, 20.3, 18.5)
          ..lineTo(14, 9)
          ..lineTo(14, 3)
          ..moveTo(7, 14)
          ..lineTo(17, 14),
        pen,
      );
    } else if (icon == Icons.link_rounded) {
      canvas.drawPath(
        Path()
          ..moveTo(10, 13)
          ..cubicTo(12, 15, 14, 14, 16, 12)
          ..lineTo(20, 8)
          ..cubicTo(23, 4, 18, 0, 14, 3)
          ..lineTo(11, 6)
          ..moveTo(14, 11)
          ..cubicTo(12, 9, 10, 10, 8, 12)
          ..lineTo(4, 16)
          ..cubicTo(1, 20, 6, 24, 10, 21)
          ..lineTo(13, 18),
        pen,
      );
    } else {
      box(4, 5, 16, 12, 1.5);
      canvas.drawLine(const Offset(2, 20), const Offset(22, 20), pen);
      if (icon == Icons.present_to_all_rounded) {
        canvas.drawPath(
          Path()
            ..moveTo(12, 12)
            ..lineTo(12, 2)
            ..moveTo(8, 6)
            ..lineTo(12, 2)
            ..lineTo(16, 6),
          pen,
        );
      }
    }
  }

  @override
  bool shouldRepaint(_StrokeIcon oldDelegate) =>
      icon != oldDelegate.icon || color != oldDelegate.color;
}

Widget _fadeEdges(Widget child) => ShaderMask(
  blendMode: BlendMode.dstIn,
  shaderCallback: (rect) => const LinearGradient(
    colors: [Colors.transparent, Colors.white, Colors.white, Colors.transparent],
    stops: [0, .07, .93, 1],
  ).createShader(rect),
  child: child,
);

class _Waves extends CustomPainter {
  const _Waves();
  @override
  void paint(Canvas canvas, Size size) {
    final w = size.width, h = size.height;
    final paint = Paint()
      ..style = PaintingStyle.stroke
      ..strokeWidth = 1.1
      ..shader = const LinearGradient(
        colors: [Color(0x45ffffff), Color(0x8899efff), Color(0x7793fbff)],
        stops: [0, .52, 1],
      ).createShader(Offset.zero & size);
    for (var i = 0; i < 18; i++) {
      final n = i / 17;
      final path = Path()
        ..moveTo(w * .05, h * (1.12 + .10 * n))
        ..cubicTo(
          w * .44,
          h * (.27 + n),
          w * .53,
          h * (1.59 - 1.46 * n),
          w * .79,
          h * (.64 - .24 * n),
        )
        ..quadraticBezierTo(w * .91, h * (.41 + .05 * n), w * 1.1, h * (.46 - .18 * n));
      canvas.drawPath(path, paint);
    }
  }

  @override
  bool shouldRepaint(_Waves oldDelegate) => false;
}
