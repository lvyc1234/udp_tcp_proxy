part of 'setup_page.dart';

class _Pairing extends StatelessWidget {
  const _Pairing(this.draft, {this.sheet = false, this.stack = false});
  final _Draft draft;
  final bool sheet, stack;

  @override
  Widget build(BuildContext context) {
    final p = draft.value;
    final wide = sheet || stack;
    final method = _Choice(
      '交换配对码',
      '手动配对',
      p.manual,
      (manual) => draft.change(() => p.manual = manual),
      wide: wide,
    );
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        if (!sheet) ...[
          _Heading(
            '配对与安全',
            icon: Icons.shield_outlined,
            trailing: TextButton(
              style: TextButton.styleFrom(
                padding: EdgeInsets.zero,
                tapTargetSize: MaterialTapTargetSize.shrinkWrap,
                minimumSize: const Size(58, 32),
              ),
              onPressed: () => _guide(context),
              child: const Text('填写说明', style: TextStyle(fontSize: 13)),
            ),
          ),
          const SizedBox(height: 8),
        ],
        if (wide) ...[
          const _Label('配对方式'),
          const SizedBox(height: 8),
          method,
        ] else
          _Label('配对方式', action: method),
        const SizedBox(height: 11),
        if (p.manual)
          _caption(context, '下一步交换打洞地址，请自行核对角色和加密设置。')
        else
          _Input(
            draft,
            _Field.pass,
            '配对口令',
            note: sheet ? 'pair_key' : '两端相同',
            help: sheet ? '两端填写相同的口令。' : '',
          ),
        Divider(height: 22, color: _line(context)),
        Row(
          children: [
            Expanded(
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  const _Label('数据加密'),
                  if (sheet) _caption(context, p.secure ? 'XChaCha20-Poly1305' : '明文转发 UDP 数据'),
                ],
              ),
            ),
            Switch.adaptive(
              value: p.secure,
              materialTapTargetSize: MaterialTapTargetSize.shrinkWrap,
              onChanged: (secure) => draft.change(() => p.secure = secure),
            ),
          ],
        ),
        if (p.secure) ...[
          const SizedBox(height: 7),
          _Split(
            _Input(draft, _Field.mine, '本端种子', note: sheet ? 'cryptor_seed_my' : ''),
            _Input(draft, _Field.theirs, '对端种子', note: sheet ? 'cryptor_seed_peer' : ''),
            stack: sheet || MediaQuery.textScalerOf(context).scale(14) > 18,
          ),
          if (sheet) ...[
            const SizedBox(height: 14),
            const _SeedMap(),
            const SizedBox(height: 8),
            _caption(context, '两端交叉填写，建议使用不同的种子。'),
          ],
        ] else if (sheet) ...[
          const SizedBox(height: 12),
          _Hint(p.manual ? '应用数据将以明文转发。' : '配对口令只用于交换信息，应用数据将以明文转发。', warning: true),
        ],
      ],
    );
  }

  Future<void> _guide(BuildContext context) => showDialog<void>(
    context: context,
    builder: (context) => AlertDialog(
      title: const Text('配对与密钥填写说明'),
      content: SizedBox(
        width: 425,
        child: SingleChildScrollView(
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              const _Label('配对口令'),
              const SizedBox(height: 5),
              _caption(context, '交换配对码时，双方填写相同的口令。手动配对时直接交换打洞地址，无需填写口令。'),
              const SizedBox(height: 16),
              const _Label('数据加密'),
              const SizedBox(height: 5),
              _caption(context, '启用后使用 XChaCha20-Poly1305。请约定两个不同的种子，在两台设备上交叉填写。'),
              const SizedBox(height: 12),
              const _SeedMap(),
              const SizedBox(height: 12),
              _caption(context, '本端种子对应对方的「对端种子」，对端种子对应对方的「本端种子」。手动配对也可以加密。'),
            ],
          ),
        ),
      ),
      actions: [FilledButton(onPressed: () => Navigator.pop(context), child: const Text('知道了'))],
    ),
  );
}

class _SeedMap extends StatelessWidget {
  const _SeedMap();
  @override
  Widget build(BuildContext context) {
    final blue = _accent(context);
    final green = _dark(context) ? const Color(0xff4cdec6) : const Color(0xff008b7b);
    final back = Color.alphaBlend(blue.withValues(alpha: .09), _surface(context));
    Widget side(String label, Color top, Color bottom) => Column(
      children: [
        Text(label, style: const TextStyle(fontSize: 13, fontWeight: FontWeight.w700)),
        const SizedBox(height: 6),
        Text('本端种子', style: TextStyle(fontSize: 13, color: top)),
        const SizedBox(height: 6),
        Text('对端种子', style: TextStyle(fontSize: 13, color: bottom)),
      ],
    );
    return MediaQuery.withClampedTextScaling(
      maxScaleFactor: 1.3,
      child: Container(
        padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 12),
        decoration: BoxDecoration(color: back, borderRadius: BorderRadius.circular(13)),
        child: Row(
          children: [
            side('这台设备', blue, green),
            Expanded(
              child: Padding(
                padding: const EdgeInsets.fromLTRB(10, 24, 10, 0),
                child: CustomPaint(
                  size: const Size(double.infinity, 42),
                  painter: _SeedLines(blue, green, back),
                ),
              ),
            ),
            side('对方设备', green, blue),
          ],
        ),
      ),
    );
  }
}

class _SeedLines extends CustomPainter {
  _SeedLines(this.blue, this.green, this.background);
  final Color blue, green, background;
  @override
  void paint(Canvas canvas, Size size) {
    final middle = size.width / 2;
    final low = size.height * .8;
    final high = size.height * .2;
    void line(double y1, double y2, Color color, double width) {
      final pen = Paint()
        ..color = color
        ..strokeWidth = width
        ..style = PaintingStyle.stroke;
      canvas.drawPath(
        Path()
          ..moveTo(0, y1)
          ..cubicTo(middle, y1, middle, y2, size.width, y2),
        pen,
      );
      pen.style = PaintingStyle.fill;
      canvas.drawCircle(Offset(0, y1), 3, pen);
      canvas.drawCircle(Offset(size.width, y2), 3, pen);
    }

    line(high, low, blue, 2);
    line(low, high, background, 6);
    line(low, high, green, 2);
  }

  @override
  bool shouldRepaint(_SeedLines old) =>
      old.blue != blue || old.green != green || old.background != background;
}
