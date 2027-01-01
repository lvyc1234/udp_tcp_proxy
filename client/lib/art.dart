import 'dart:math' as math;
import 'dart:ui' as ui;

import 'package:flutter/widgets.dart';

/// The artwork is decorative. Labels and connection states live in the UI.
class BrandMark extends StatelessWidget {
  const BrandMark({super.key, this.size = 34});

  final double size;

  @override
  Widget build(BuildContext context) =>
      CustomPaint(size: Size.square(size), painter: const _MarkPainter());
}

class DeviceArt extends StatelessWidget {
  const DeviceArt({super.key, required this.server, this.width = 72});

  final bool server;
  final double width;

  @override
  Widget build(BuildContext context) =>
      CustomPaint(size: Size(width, width * 114 / 130), painter: _DevicePainter(server));
}

class LinkArt extends StatelessWidget {
  const LinkArt({
    super.key,
    this.connected = false,
    this.dark = false,
    this.server = false,
    this.onColor = false,
    this.waiting = false,
    this.failed = false,
  });

  final bool connected;
  final bool dark;
  final bool server;
  final bool onColor;
  final bool waiting;
  final bool failed;

  @override
  Widget build(BuildContext context) {
    final colored = onColor || connected || waiting || failed;
    final emblem = _emblemFor(connected: connected, failed: failed, waiting: waiting);
    return RepaintBoundary(
      child: CustomPaint(
        size: Size(440, colored ? 208 : 308),
        painter: _LinkPainter(emblem, colored, dark, server),
      ),
    );
  }
}

class SignalArt extends StatelessWidget {
  const SignalArt({
    super.key,
    required this.connected,
    this.failed = false,
    this.disconnected = false,
    this.opening = false,
  });

  final bool connected;
  final bool failed;
  final bool disconnected;
  final bool opening;

  @override
  Widget build(BuildContext context) {
    final emblem = _emblemFor(
      connected: connected,
      failed: failed,
      waiting: !opening,
      disconnected: disconnected,
    );
    return RepaintBoundary(
      child: CustomPaint(size: const Size(390, 132), painter: _SignalPainter(emblem)),
    );
  }
}

enum _Emblem { link, check, clock, retry, power }

_Emblem _emblemFor({
  required bool connected,
  required bool failed,
  required bool waiting,
  bool disconnected = false,
}) {
  if (failed) return _Emblem.retry;
  if (disconnected) return _Emblem.power;
  if (connected) return _Emblem.check;
  return waiting ? _Emblem.clock : _Emblem.link;
}

Paint _stroke(int color, double width) => Paint()
  ..style = PaintingStyle.stroke
  ..strokeJoin = StrokeJoin.round
  ..strokeCap = StrokeCap.round
  ..color = Color(color)
  ..strokeWidth = width;

Paint _fill(int color) => Paint()..color = Color(color);

Paint _blur(int color, double sigma) =>
    _fill(color)..maskFilter = MaskFilter.blur(BlurStyle.normal, sigma);

class _MarkPainter extends CustomPainter {
  const _MarkPainter();

  @override
  void paint(Canvas canvas, Size size) {
    if (size.isEmpty) return;
    canvas.save();
    canvas.translate((size.width - size.shortestSide) / 2, (size.height - size.shortestSide) / 2);
    canvas.scale(size.shortestSide / 44);
    final stroke = _stroke(0xff2658fe, 5.2)
      ..shader = ui.Gradient.linear(const Offset(12, 38), const Offset(32, 4), const [
        Color(0xff284cf0),
        Color(0xff257cfa),
      ]);
    const corner = Radius.circular(3);
    final half = Path()
      ..moveTo(19, 9)
      ..lineTo(5, 23)
      ..arcToPoint(const Offset(5, 27), radius: corner, clockwise: false)
      ..lineTo(15, 37)
      ..arcToPoint(const Offset(19, 37), radius: corner, clockwise: false)
      ..lineTo(32, 24);
    canvas.drawPath(half, stroke);
    canvas.save();
    canvas.translate(44, 44);
    canvas.scale(-1, -1);
    stroke.shader = ui.Gradient.linear(const Offset(12, 38), const Offset(32, 4), const [
      Color(0xff2581ff),
      Color(0xff2855f8),
    ]);
    canvas.drawPath(half, stroke);
    canvas.restore();
    canvas.drawLine(const Offset(17, 27), const Offset(27, 17), _stroke(0xff284cf0, 5.2));
    canvas.restore();
  }

  @override
  bool shouldRepaint(_MarkPainter oldDelegate) => false;
}

class _DevicePainter extends CustomPainter {
  const _DevicePainter(this.server);
  final bool server;

  @override
  void paint(Canvas canvas, Size size) {
    if (size.isEmpty) return;
    _laptop(
      canvas,
      size.center(Offset.zero),
      math.min(size.width, size.height * 130 / 114),
      server: server,
      mirror: server,
    );
  }

  @override
  bool shouldRepaint(_DevicePainter oldDelegate) => oldDelegate.server != server;
}

// Coordinates follow the 130 × 114 drawing in the approved prototype.
void _laptop(
  Canvas canvas,
  Offset center,
  double width, {
  required bool server,
  required bool mirror,
  double tilt = 0,
}) {
  canvas.save();
  canvas.translate(center.dx, center.dy);
  canvas.rotate(tilt);
  canvas.scale((mirror ? -width : width) / 130, width / 130);
  canvas.translate(-64, -54);
  final lid = Path()
    ..moveTo(21, 18)
    ..quadraticBezierTo(21, 10, 30, 11)
    ..lineTo(101, 22)
    ..quadraticBezierTo(108, 23, 108, 31)
    ..lineTo(104, 82)
    ..lineTo(18, 69)
    ..close();
  final deck = Path()
    ..moveTo(18, 67)
    ..lineTo(104, 80)
    ..lineTo(126, 88)
    ..quadraticBezierTo(125, 92, 119, 92)
    ..lineTo(32, 88)
    ..quadraticBezierTo(26, 88, 21, 85)
    ..lineTo(4, 76)
    ..close();
  final shadow = _blur(0x34384fd3, 8);
  canvas.drawPath(lid.shift(const Offset(0, 9)), shadow);
  canvas.drawPath(deck.shift(const Offset(0, 12)), shadow);

  Paint aluminium(Path path) {
    final rect = path.getBounds();
    return Paint()
      ..shader = ui.Gradient.linear(
        rect.topLeft + Offset(rect.width * .1, rect.height * .05),
        rect.bottomRight - Offset(rect.width * .1, rect.height * .1),
        const [Color(0xffffffff), Color(0xffeaf3ff), Color(0xffaabfff)],
        const [0, .42, 1],
      );
  }

  canvas.drawPath(
    Path()
      ..moveTo(25, 18)
      ..quadraticBezierTo(26, 10, 34, 9)
      ..lineTo(105, 20)
      ..quadraticBezierTo(112, 21, 112, 30)
      ..lineTo(108, 81)
      ..lineTo(32, 70)
      ..close(),
    _fill(0xff7586f3),
  );
  canvas.drawPath(lid, aluminium(lid));
  canvas.drawPath(lid, _stroke(0xffffffff, 1.6));
  canvas.drawPath(
    Path()
      ..moveTo(26, 21)
      ..quadraticBezierTo(26, 16, 31, 17)
      ..lineTo(98, 27)
      ..quadraticBezierTo(103, 27, 103, 33)
      ..lineTo(100, 75)
      ..lineTo(23, 64)
      ..close(),
    Paint()
      ..shader = ui.Gradient.linear(
        const Offset(95, 23),
        const Offset(31, 70),
        server
            ? const [Color(0xffaafcf8), Color(0xff51ded8), Color(0xff2fb7e5), Color(0xff3374ef)]
            : const [Color(0xffa0f4ff), Color(0xff6cbaff), Color(0xff557dff), Color(0xff504bea)],
        const [0, .38, .68, 1],
      ),
  );
  canvas.drawPath(
    Path()
      ..moveTo(23, 60)
      ..cubicTo(54, 60, 49, 30, 87, 25)
      ..lineTo(99, 27)
      ..quadraticBezierTo(103, 27, 103, 33)
      ..lineTo(103, 45)
      ..cubicTo(70, 38, 67, 65, 45, 67)
      ..lineTo(23, 64)
      ..close(),
    _fill(0x4fc6f4ff),
  );
  canvas.drawPath(
    Path()
      ..moveTo(23, 61)
      ..cubicTo(47, 70, 68, 40, 102, 44)
      ..lineTo(100, 75)
      ..lineTo(23, 64)
      ..close(),
    _fill(server ? 0x8f289de1 : 0x8f697aff),
  );
  canvas.drawPath(
    Path()
      ..moveTo(66, 70)
      ..cubicTo(72, 66, 79, 58, 101, 56)
      ..lineTo(100, 75)
      ..close(),
    _fill(0x73a3ecff),
  );

  canvas.drawPath(
    Path()
      ..moveTo(18, 67)
      ..lineTo(104, 81)
      ..lineTo(126, 88)
      ..lineTo(126, 92)
      ..quadraticBezierTo(125, 96, 117, 96)
      ..lineTo(31, 92)
      ..quadraticBezierTo(23, 92, 19, 89)
      ..lineTo(4, 80)
      ..lineTo(4, 76)
      ..close(),
    Paint()
      ..shader = ui.Gradient.linear(
        const Offset(4, 78),
        const Offset(126, 78),
        const [Color(0xff8396fc), Color(0xff4e77ff), Color(0xff94c9ff)],
        const [0, .56, 1],
      ),
  );
  canvas.drawPath(deck, aluminium(deck));
  canvas.drawPath(deck, _stroke(0xffeef5ff, 1.4));
  canvas.drawPath(
    Path()
      ..moveTo(23, 71)
      ..lineTo(97, 81)
      ..lineTo(107, 86)
      ..lineTo(30, 80)
      ..lineTo(18, 75)
      ..close(),
    _fill(0xff849fec),
  );
  canvas.drawPath(
    Path()
      ..moveTo(19, 74)
      ..lineTo(97, 83)
      ..moveTo(24, 77)
      ..lineTo(103, 85)
      ..moveTo(32, 72)
      ..lineTo(41, 81)
      ..moveTo(45, 74)
      ..lineTo(55, 82)
      ..moveTo(60, 76)
      ..lineTo(69, 83)
      ..moveTo(75, 78)
      ..lineTo(83, 84)
      ..moveTo(87, 80)
      ..lineTo(96, 85),
    _stroke(0xffd4e3ff, 1.3),
  );
  canvas.drawPath(
    Path()
      ..moveTo(48, 82)
      ..lineTo(70, 84)
      ..lineTo(75, 88)
      ..lineTo(52, 87)
      ..close(),
    _fill(0xffb3c8ff),
  );
  canvas.restore();
}

// Draw the 27 cubic paths in the same coordinate space on both platforms.
// On the paired-device illustration the ends fade behind the laptops.
void _ribbon(Canvas canvas, Rect bounds, {bool blue = false, bool fade = true}) {
  canvas.save();
  canvas.translate(bounds.left, bounds.top);
  canvas.scale(bounds.width / 400, bounds.height / 144);
  final palette = blue
      ? const [Color(0xff5654ff), Color(0xff666fff)]
      : const [Color(0xffc7f9ff), Color(0xff93fff0)];
  final pen = _stroke(0xffffffff, 1)
    ..shader = ui.Gradient.linear(
      const Offset(0, 0),
      const Offset(400, 0),
      [
        Color(fade ? 0x004d69ff : 0x7fa1eaff),
        palette.first,
        palette.last,
        Color(fade ? 0x0021bfe6 : 0x7792f9ff),
      ],
      const [0, .26, .62, 1],
    );
  for (var j = 0; j < 27; j++) {
    final t = j / 26;
    pen
      ..strokeWidth = j % 7 == 0 ? 1.35 : .72
      ..color = Color.fromARGB((255 * (.30 + t * .60)).round(), 255, 255, 255);
    canvas.drawPath(
      Path()
        ..moveTo(-20, 82 - 64 * t)
        ..cubicTo(75, 24 + 115 * t, 100, 171 - 173 * t, 199, 72)
        ..cubicTo(298, 173 * t - 27, 310, 111 - 128 * t, 420, 24 + 101 * t),
      pen,
    );
  }
  canvas.restore();
}

void _emblem(Canvas canvas, _Emblem state, double size, double weight) {
  canvas.save();
  canvas.scale(size / 24);
  canvas.translate(-12, -12);
  final pen = _stroke(0xff425dff, weight);
  const middle = Offset(12, 12);
  final ring = Rect.fromCircle(center: middle, radius: 9);
  final icon = Path();
  switch (state) {
    case _Emblem.link:
      const curve = Radius.circular(5.65);
      icon
        ..moveTo(10, 6)
        ..lineTo(12, 4)
        ..arcToPoint(const Offset(20, 12), radius: curve)
        ..lineTo(17, 15)
        ..quadraticBezierTo(13, 19, 9, 15)
        ..moveTo(14, 18)
        ..lineTo(12, 20)
        ..arcToPoint(const Offset(4, 12), radius: curve)
        ..lineTo(7, 9)
        ..quadraticBezierTo(11, 5, 15, 9);
    case _Emblem.check:
      icon
        ..moveTo(4, 12)
        ..lineTo(9, 17)
        ..lineTo(20, 6);
    case _Emblem.clock:
      icon
        ..addOval(ring)
        ..moveTo(12, 7)
        ..lineTo(12, 13)
        ..lineTo(15, 15);
    case _Emblem.retry:
      icon
        ..addArc(ring, math.pi * 1.16, math.pi * 1.67)
        ..moveTo(4, 3)
        ..lineTo(4, 9)
        ..lineTo(10, 9);
    case _Emblem.power:
      icon
        ..addArc(ring, -math.pi / 3, 5 * math.pi / 3)
        ..moveTo(12, 2)
        ..lineTo(12, 11);
  }
  canvas.drawPath(icon, pen);
  canvas.restore();
}

void _pearl(
  Canvas canvas,
  Offset center,
  double radius,
  _Emblem state, {
  required bool colored,
  bool signal = false,
}) {
  canvas.save();
  canvas.translate(center.dx, center.dy);
  canvas.scale(radius / 34);
  if (colored) {
    canvas.drawCircle(Offset.zero, 47, _blur(0x8075e3ff, 16));
    canvas.drawCircle(Offset.zero, 49, _fill(0x18ffffff));
    canvas.drawCircle(Offset.zero, 41, _fill(0x29ffffff));
    if (signal) {
      canvas.drawCircle(Offset.zero, 49, _stroke(0x55ffffff, 1));
      canvas.drawCircle(Offset.zero, 61, _stroke(0x36ffffff, 1));
    }
  } else {
    canvas.drawCircle(Offset.zero, 42, _fill(0x55ffffff));
  }
  canvas.drawCircle(
    Offset(0, colored ? 4 : 8),
    34,
    _blur(colored ? 0x492148db : 0x33294ddd, colored ? 6 : 11),
  );
  final shell = _fill(0xffffffff);
  if (colored) {
    shell.shader = ui.Gradient.radial(
      const Offset(0, -10),
      45,
      const [Color(0xffffffff), Color(0xfff0f6ff), Color(0xffc8dcff)],
      const [0.32, .8, 1],
    );
  }
  canvas.drawCircle(Offset.zero, 34, shell);
  _emblem(canvas, state, signal ? 37 : 35, signal ? 3 : 2.6);
  canvas.restore();
}

class _SignalPainter extends CustomPainter {
  const _SignalPainter(this.emblem);
  final _Emblem emblem;

  @override
  void paint(Canvas canvas, Size size) {
    if (size.isEmpty) return;
    final bounds = Offset.zero & size;
    canvas.save();
    canvas.clipRect(bounds);
    if (size.width > 110) _ribbon(canvas, bounds, fade: false);
    _pearl(
      canvas,
      bounds.center,
      math.min(37.0, size.shortestSide * .26),
      emblem,
      colored: true,
      signal: true,
    );
    canvas.restore();
  }

  @override
  bool shouldRepaint(_SignalPainter oldDelegate) => emblem != oldDelegate.emblem;
}

class _LinkPainter extends CustomPainter {
  const _LinkPainter(this.emblem, this.colored, this.dark, this.server);

  final _Emblem emblem;
  final bool colored;
  final bool dark;
  final bool server;

  void _backdrop(Canvas canvas, double w, double h) {
    final tint = colored ? const Color(0xff90deff) : const Color(0xff849fff);
    canvas.save();
    canvas.scale(w * .55, h * .6);
    canvas.drawCircle(
      Offset.zero,
      1,
      Paint()
        ..shader = ui.Gradient.radial(Offset.zero, 1, [
          tint.withAlpha(colored ? 44 : 45),
          tint.withAlpha(0),
        ]),
    );
    canvas.restore();
    final dots = Paint();
    final ink = colored || dark ? const Color(0xffd7f3ff) : const Color(0xff7397ff);
    const spacing = 14.0;
    for (var x = 0.0; x < w / 2; x += spacing) {
      for (var y = 0.0; y < h / 2; y += spacing) {
        final fade = 1 - 4 * x * x / (w * w) - 4 * y * y / (h * h);
        if (fade <= 0) continue;
        dots.color = ink.withAlpha((fade * (dark ? 50 : 84)).round());
        canvas.drawCircle(Offset(x, y), .85, dots);
        if (x != 0) canvas.drawCircle(Offset(-x, y), .85, dots);
        if (y != 0) canvas.drawCircle(Offset(x, -y), .85, dots);
        if (x != 0 && y != 0) canvas.drawCircle(Offset(-x, -y), .85, dots);
      }
    }
  }

  void _orbit(Canvas canvas, double width, double height, bool dashed) {
    final tint = colored || dark ? const Color(0xfff0f8ff) : const Color(0xff6983fa);
    final pen = _stroke(0xffffffff, 1)
      ..shader = ui.Gradient.linear(
        Offset(-width * .5, 0),
        Offset(width * .5, 0),
        [tint.withAlpha(62), tint.withAlpha(15), tint.withAlpha(65)],
        const [0, .5, 1],
      );
    canvas.save();
    canvas.rotate((dashed ? 23 : -16) * math.pi / 180);
    final oval = Rect.fromCenter(center: Offset.zero, width: width, height: height);
    if (dashed) {
      // Step by arc length so each dash needs only a line, not its own Path.
      final intervals = Path();
      final rx = width / 2;
      final ry = height / 2;
      var angle = 0.0;
      while (angle < 2 * math.pi) {
        final dx = rx * math.sin(angle);
        final dy = ry * math.cos(angle);
        final radiansPerPixel = 1 / math.sqrt(dx * dx + dy * dy);
        final end = angle + 2 * radiansPerPixel;
        intervals
          ..moveTo(rx * math.cos(angle), ry * math.sin(angle))
          ..lineTo(rx * math.cos(end), ry * math.sin(end));
        angle += 5 * radiansPerPixel;
      }
      canvas.drawPath(intervals, pen);
    } else {
      canvas.drawOval(oval, pen);
    }
    canvas.restore();
  }

  void _spark(Canvas canvas, Offset point, double radius, {bool teal = false}) {
    canvas.drawCircle(point + const Offset(0, 3), radius, _blur(0x554761ef, 3));
    final delta = Offset(radius * .74, radius * .74);
    canvas.drawCircle(
      point,
      radius,
      Paint()
        ..shader = ui.Gradient.linear(
          point - delta,
          point + delta,
          teal
              ? const [Color(0xffb9fff0), Color(0xff1cdeea)]
              : colored || dark
              ? const [Color(0xfff5ffff), Color(0xff73dafa)]
              : const [Color(0xff9abcff), Color(0xff394bff)],
        ),
    );
  }

  @override
  void paint(Canvas canvas, Size size) {
    if (size.isEmpty) return;
    final w = math.min(size.width, size.height * 2.8);
    final h = math.min(size.height, w * .85);
    final mobile = !colored && w < 410;
    final deviceWidth = mobile ? w * .295 : w * (colored ? .30 : .32);
    final dx = w * (mobile ? .43 : .45) - deviceWidth / 2;
    final dy = deviceWidth * .035;
    final radius = math.min(w * .073, h * .178);
    final bright = colored || dark;

    canvas.save();
    canvas.clipRect(Offset.zero & size);
    canvas.translate(size.width / 2, size.height / 2);
    _backdrop(canvas, w, h);
    final orbitWidth = math.min(w, h * 2.18);
    _orbit(canvas, orbitWidth * .85, orbitWidth * .33, false);
    _orbit(canvas, orbitWidth * .80, orbitWidth * .31, true);
    _ribbon(
      canvas,
      Rect.fromCenter(
        center: Offset.zero,
        width: w * (mobile ? .84 : 1.08),
        height: h * (mobile ? .55 : .70),
      ),
      blue: !bright,
    );
    _laptop(
      canvas,
      Offset(-dx, dy),
      deviceWidth,
      server: server,
      mirror: false,
      tilt: -math.pi / 36,
    );
    _laptop(canvas, Offset(dx, dy), deviceWidth, server: !server, mirror: true, tilt: math.pi / 36);
    _pearl(canvas, Offset.zero, radius, emblem, colored: bright);
    _spark(canvas, Offset(-.22 * w, (mobile ? -.26 : -.35) * h), w * .012);
    _spark(canvas, Offset(.18 * w, (mobile ? .27 : .32) * h), w * .016, teal: true);
    _spark(canvas, Offset(.28 * w, -.36 * h), w * .007);
    if (mobile) _spark(canvas, Offset(-.13 * w, .31 * h), w * .008);
    canvas.restore();
  }

  @override
  bool shouldRepaint(_LinkPainter oldDelegate) =>
      emblem != oldDelegate.emblem ||
      dark != oldDelegate.dark ||
      colored != oldDelegate.colored ||
      server != oldDelegate.server;
}
