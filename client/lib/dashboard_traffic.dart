import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';

import 'model.dart';

/// The controller records one sample of successfully forwarded bytes per second.
class TrafficPanel extends StatefulWidget {
  const TrafficPanel({super.key, required this.rates});

  final List<RatePoint> rates;

  @override
  State<TrafficPanel> createState() => _TrafficPanelState();
}

class _TrafficPanelState extends State<TrafficPanel> {
  int minutes = 1;

  @override
  Widget build(BuildContext context) {
    final colors = Theme.of(context).colorScheme;
    final dark = colors.brightness == Brightness.dark;
    final muted = dark ? const Color(0xffafbeda) : const Color(0xff647695);
    final line = dark ? const Color(0xff324362) : const Color(0xffe5ebf6);
    final tx = dark ? const Color(0xff8a9aff) : const Color(0xff5765ff);
    final rx = dark ? const Color(0xff18d7c0) : const Color(0xff0bb9aa);
    final count = minutes * 60;
    // Copy the tail so a mutated input list cannot invalidate previous painters.
    final samples = widget.rates.sublist(math.max(0, widget.rates.length - count));
    final last = samples.lastOrNull;
    final desktop = MediaQuery.sizeOf(context).width >= 760;
    final compact = MediaQuery.sizeOf(context).height < (desktop ? 826 : 735);
    final axisStyle = TextStyle(fontSize: 12, color: muted);
    return DecoratedBox(
      decoration: BoxDecoration(
        borderRadius: BorderRadius.circular(21),
        color: colors.surface,
        boxShadow: const [
          BoxShadow(
            color: Color(0x16304984),
            blurRadius: 21,
            offset: Offset(0, 7),
            spreadRadius: -5,
          ),
        ],
      ),
      child: Padding(
        padding: EdgeInsets.symmetric(
          horizontal: desktop
              ? 22
              : compact
              ? 15
              : 20,
          vertical: compact
              ? desktop
                    ? 15
                    : 12
              : 18,
        ),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            Wrap(
              alignment: WrapAlignment.spaceBetween,
              crossAxisAlignment: WrapCrossAlignment.center,
              spacing: 9,
              runSpacing: 6,
              children: [
                Text(
                  '实时流量',
                  style: TextStyle(
                    fontSize: 17,
                    fontWeight: desktop ? FontWeight.w600 : FontWeight.w700,
                  ),
                ),
                Material(
                  color: Theme.of(context).scaffoldBackgroundColor,
                  borderRadius: BorderRadius.circular(13),
                  child: Padding(
                    padding: const EdgeInsets.all(3),
                    child: Row(
                      mainAxisSize: MainAxisSize.min,
                      children: [
                        for (final n in [1, 5])
                          Semantics(
                            selected: minutes == n,
                            button: true,
                            child: Material(
                              color: n == minutes ? colors.surface : Colors.transparent,
                              elevation: n == minutes ? 2 : 0,
                              shadowColor: Colors.black26,
                              borderRadius: BorderRadius.circular(11),
                              child: InkWell(
                                onTap: () => setState(() => minutes = n),
                                borderRadius: BorderRadius.circular(11),
                                child: Padding(
                                  padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 7),
                                  child: Text(
                                    '$n 分钟',
                                    style: TextStyle(
                                      fontSize: 12,
                                      color: n == minutes ? colors.primary : muted,
                                      fontWeight: n == minutes ? FontWeight.w600 : FontWeight.w400,
                                    ),
                                  ),
                                ),
                              ),
                            ),
                          ),
                      ],
                    ),
                  ),
                ),
              ],
            ),
            SizedBox(height: compact ? 9 : 13),
            Row(
              children: [
                Expanded(child: _meter('发送', Icons.north_east_rounded, last?.tx, tx, muted)),
                Container(
                  height: 48,
                  width: 1,
                  color: line,
                  margin: const EdgeInsets.only(right: 18, left: 6),
                ),
                Expanded(child: _meter('接收', Icons.south_west_rounded, last?.rx, rx, muted)),
              ],
            ),
            const SizedBox(height: 6),
            SizedBox(
              height: compact ? (desktop ? 62 : 53) : 71,
              child: last == null
                  ? Center(child: Text('等待流量采样', style: axisStyle))
                  : RepaintBoundary(
                      child: CustomPaint(painter: _TrafficPainter(samples, count, tx, rx, line)),
                    ),
            ),
            const SizedBox(height: 5),
            Row(
              mainAxisAlignment: MainAxisAlignment.spaceBetween,
              children: [
                Text('$minutes 分钟前', style: axisStyle),
                Text('现在', style: axisStyle),
              ],
            ),
          ],
        ),
      ),
    );
  }

  Widget _meter(String label, IconData icon, double? speed, Color color, Color muted) {
    var value = speed ?? 0;
    var i = 0;
    const units = ['B/s', 'KB/s', 'MB/s', 'GB/s'];
    while (i < units.length - 1 && value >= 1024) {
      value /= 1024;
      i++;
    }
    final number = speed == null ? '—' : value.toStringAsFixed(i > 0 && value < 10 ? 1 : 0);
    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Row(
          children: [
            Icon(icon, size: 17, color: color),
            const SizedBox(width: 5),
            Flexible(
              child: Text(label, style: TextStyle(color: muted, fontSize: 13)),
            ),
          ],
        ),
        const SizedBox(height: 3),
        FittedBox(
          fit: BoxFit.scaleDown,
          alignment: Alignment.centerLeft,
          child: Text.rich(
            TextSpan(
              children: [
                TextSpan(
                  text: number,
                  style: const TextStyle(
                    fontSize: 26,
                    height: 1.2,
                    fontWeight: FontWeight.bold,
                    fontFeatures: [FontFeature.tabularFigures()],
                  ),
                ),
                TextSpan(
                  text: ' ${units[i]}',
                  style: TextStyle(color: muted, fontSize: 13),
                ),
              ],
            ),
          ),
        ),
      ],
    );
  }
}

class _TrafficPainter extends CustomPainter {
  _TrafficPainter(this.samples, this.count, this.send, this.receive, this.grid);
  final List<RatePoint> samples;
  final int count;
  final Color send, receive, grid;

  @override
  void paint(Canvas canvas, Size size) {
    if (samples.isEmpty || size.width < 10 || size.height < 10) return;
    final rule = Paint()
      ..color = grid
      ..strokeWidth = 1;
    for (var row = 0; row < 3; row++) {
      final y = 5 + row * (size.height - 10) / 3;
      for (var x = 0.0; x + 4 < size.width; x += 9) {
        canvas.drawLine(Offset(x, y), Offset(x + 4, y), rule);
      }
    }
    // Both lines have the same scale and origin. Unobserved history stays empty.
    final peak = samples.fold<double>(1, (m, s) => math.max(m, math.max(s.tx, s.rx)));
    final step = (size.width - 9) / (count - 1);
    final base = size.height - 5;

    void draw(Color color, double Function(RatePoint) rate) {
      final stroke = Path();
      final startX = size.width - 5 - (samples.length - 1) * step;
      var previous = Offset.zero;
      for (var i = 0; i < samples.length; i++) {
        final point = Offset(startX + step * i, base - (base - 5) * rate(samples[i]) / peak);
        if (i == 0) {
          stroke.moveTo(point.dx, point.dy);
        } else {
          final mid = (point.dx + previous.dx) / 2;
          stroke.cubicTo(mid, previous.dy, mid, point.dy, point.dx, point.dy);
        }
        previous = point;
      }
      final area = Path.from(stroke)
        ..lineTo(previous.dx, base)
        ..lineTo(startX, base)
        ..close();
      canvas.drawPath(
        area,
        Paint()
          ..shader = LinearGradient(
            begin: Alignment.topCenter,
            end: Alignment.bottomCenter,
            colors: [color.withValues(alpha: .25), color.withValues(alpha: .02)],
          ).createShader(Offset.zero & size),
      );
      canvas.drawPath(
        stroke,
        Paint()
          ..color = color
          ..style = PaintingStyle.stroke
          ..strokeJoin = StrokeJoin.round
          ..strokeWidth = 2,
      );
      canvas.drawCircle(previous, 4.5, Paint()..color = Colors.white);
      canvas.drawCircle(previous, 3, Paint()..color = color);
    }

    draw(receive, (p) => p.rx);
    draw(send, (p) => p.tx);
  }

  @override
  bool shouldRepaint(_TrafficPainter oldDelegate) =>
      oldDelegate.count != count ||
      oldDelegate.send != send ||
      oldDelegate.receive != receive ||
      oldDelegate.samples.length != samples.length ||
      oldDelegate.samples.lastOrNull != samples.lastOrNull;
}
