part of 'setup_page.dart';

class _Roles extends StatelessWidget {
  const _Roles(this.draft, {required this.compact, required this.mobile});
  final _Draft draft;
  final bool compact, mobile;

  @override
  Widget build(BuildContext context) {
    Widget card(bool server) {
      final chosen = server == draft.value.server;
      final accent = _accent(context);
      final paper = _surface(context);
      final title = server ? '服务端' : '访问端';
      final explanation = server ? '分享本机服务' : '访问对方服务';
      final radius = BorderRadius.circular(mobile ? 20 : 16);
      final padding = compact ? 12.0 : 16.0;
      return Semantics(
        button: true,
        selected: chosen,
        child: DecoratedBox(
          decoration: BoxDecoration(
            color: chosen
                ? null
                : mobile
                ? paper
                : _fill(context),
            gradient: chosen
                ? LinearGradient(
                    begin: Alignment.topLeft,
                    end: Alignment.bottomRight,
                    colors: [paper, Color.alphaBlend(accent.withValues(alpha: .115), paper)],
                  )
                : null,
            borderRadius: radius,
            border: Border.all(
              color: chosen
                  ? accent
                  : mobile
                  ? Colors.transparent
                  : _line(context),
              width: 1.5,
            ),
            boxShadow: mobile
                ? const [BoxShadow(color: Color(0x0b314a86), offset: Offset(0, 6), blurRadius: 20)]
                : null,
          ),
          child: Material(
            color: Colors.transparent,
            borderRadius: radius,
            child: InkWell(
              borderRadius: radius,
              onTap: () => draft.setRole(server),
              child: Padding(
                padding: EdgeInsets.fromLTRB(padding, compact ? 9 : 12, padding, compact ? 11 : 14),
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    Row(
                      crossAxisAlignment: CrossAxisAlignment.start,
                      children: [
                        DeviceArt(
                          server: server,
                          width: compact
                              ? 49
                              : mobile
                              ? 60
                              : 72,
                        ),
                        const Spacer(),
                        Icon(
                          chosen
                              ? Icons.check_circle_rounded
                              : Icons.radio_button_unchecked_rounded,
                          color: chosen ? accent : _line(context),
                          size: 19,
                        ),
                      ],
                    ),
                    const SizedBox(height: 5),
                    Text(
                      title,
                      style: TextStyle(
                        fontWeight: FontWeight.w700,
                        color: chosen ? accent : _ink(context),
                        fontSize: mobile ? 16 : 17,
                      ),
                    ),
                    const SizedBox(height: 3),
                    Text(
                      explanation,
                      style: TextStyle(fontSize: compact ? 12 : 13, color: _muted(context)),
                    ),
                  ],
                ),
              ),
            ),
          ),
        ),
      );
    }

    return _Split(card(false), card(true));
  }
}

class _DesktopEditor extends StatelessWidget {
  const _DesktopEditor(
    this.draft,
    this.network,
    this.refresh, {
    required this.dual,
    required this.stack,
    required this.compact,
  });
  final _Draft draft;
  final NetworkSnapshot network;
  final VoidCallback? refresh;
  final bool dual, stack, compact;

  @override
  Widget build(BuildContext context) {
    final server = draft.value.server;
    final gap = compact ? 12.0 : 16.0;
    final padding = EdgeInsets.symmetric(
      horizontal: compact ? 16 : 23,
      vertical: compact ? 13 : 15,
    );
    final ip = _Input(draft, _Field.ip, server ? '本机服务地址' : '本机监听地址');
    final port = _Input(draft, _Field.port, server ? '服务端口' : '本机端口');
    final local = _Panel(
      Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        mainAxisAlignment: MainAxisAlignment.spaceBetween,
        spacing: gap,
        children: [
          const _Heading('本机角色', icon: Icons.laptop_mac_outlined),
          _Roles(draft, compact: compact, mobile: false),
          _Input(draft, _Field.name, '连接名称', hint: '留空时按角色和端口命名'),
          if (dual) ...[ip, port] else _Split(ip, port),
          _Hint(server ? '填写这台设备上已启动的 UDP 服务地址和端口。' : '连接后，让应用访问详情页的「本机访问地址」。'),
        ],
      ),
      padding: padding,
    );
    final net = _Panel(_Network(draft, network, refresh, stack: stack), padding: padding);
    final security = _Panel(_Pairing(draft, stack: stack), padding: padding);
    if (!dual) {
      return Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        spacing: gap,
        children: [local, net, security],
      );
    }
    // Lay out both columns before equalizing their heights. A dry intrinsic
    // measurement can miss a pixel after text fields round to device pixels.
    return Table(
      columnWidths: const {1: FixedColumnWidth(18)},
      defaultVerticalAlignment: TableCellVerticalAlignment.intrinsicHeight,
      children: [
        TableRow(
          children: [
            local,
            const SizedBox.shrink(),
            Column(
              mainAxisSize: MainAxisSize.min,
              crossAxisAlignment: CrossAxisAlignment.stretch,
              spacing: gap,
              children: [
                net,
                Flexible(child: security),
              ],
            ),
          ],
        ),
      ],
    );
  }
}

class _MobileEditor extends StatelessWidget {
  const _MobileEditor(this.draft, this.network, this.open, {required this.short});
  final _Draft draft;
  final NetworkSnapshot network;
  final void Function(_Section) open;
  final bool short;

  @override
  Widget build(BuildContext context) {
    final p = draft.value;
    final gap = short ? 9.0 : 13.0;
    Widget section(String title, Widget content) => Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Text(
          title,
          style: TextStyle(color: _muted(context), fontSize: 14, fontWeight: FontWeight.w600),
        ),
        SizedBox(height: gap),
        content,
      ],
    );
    Widget group(List<Widget> rows) => _Panel(
      Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          for (final row in rows) ...[
            if (row != rows.first) Divider(color: _line(context), height: 1),
            row,
          ],
        ],
      ),
      padding: const EdgeInsets.symmetric(horizontal: 16),
    );
    Widget tile(IconData icon, String label, Widget child, {VoidCallback? onTap}) => Material(
      color: Colors.transparent,
      child: InkWell(
        onTap: onTap,
        child: ConstrainedBox(
          constraints: BoxConstraints(minHeight: short ? 48 : 54),
          child: Row(
            children: [
              Icon(icon, color: _muted(context), size: 19),
              const SizedBox(width: 9),
              Expanded(
                flex: 4,
                child: Text(label, style: TextStyle(fontSize: 15, color: _ink(context))),
              ),
              const SizedBox(width: 5),
              if (onTap == null)
                child
              else ...[
                Expanded(flex: 5, child: child),
                const SizedBox(width: 4),
                Icon(Icons.chevron_right_rounded, size: 18, color: _muted(context)),
              ],
            ],
          ),
        ),
      ),
    );
    Widget summary(String label) => Text(
      label,
      maxLines: 1,
      textAlign: TextAlign.end,
      overflow: TextOverflow.ellipsis,
      style: TextStyle(color: _muted(context), fontSize: 13),
    );
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      spacing: short ? 13 : 20,
      children: [
        section('本机角色', _Roles(draft, compact: short, mobile: true)),
        section(
          '连接信息',
          group([
            _Input(draft, _Field.name, '连接名称', inline: true, hint: '自动命名'),
            _Input(draft, _Field.ip, p.server ? '本机服务地址' : '本机监听地址', inline: true),
            _Input(draft, _Field.port, p.server ? '服务端口' : '本机端口', inline: true),
          ]),
        ),
        section(
          '网络与安全',
          group([
            tile(Icons.language_rounded, '网络协议', _Protocol(draft)),
            tile(
              Icons.tune_rounded,
              '网络参数',
              summary(_summary(draft, network)),
              onTap: () => open(_Section.network),
            ),
            tile(
              Icons.key_rounded,
              '配对与密钥',
              summary('${p.manual ? "手动" : "配对码"} · ${p.secure ? "加密" : "明文"}'),
              onTap: () => open(_Section.pairing),
            ),
          ]),
        ),
        if (!p.secure) const _Hint('关闭加密后，应用数据将以明文转发。', warning: true),
      ],
    );
  }
}
