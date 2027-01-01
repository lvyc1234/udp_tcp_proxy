import 'package:flutter/widgets.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:udp_tcp_proxy/art.dart';

void main() {
  testWidgets('link art paints all gradients across sizes and color schemes', (tester) async {
    for (final size in const [Size(220, 148), Size(510, 312)]) {
      for (final dark in [false, true]) {
        for (final artwork in [
          LinkArt(dark: dark),
          LinkArt(dark: dark, connected: true, server: true),
          LinkArt(dark: dark, waiting: true),
          LinkArt(dark: dark, failed: true),
        ]) {
          await tester.pumpWidget(
            Center(
              child: SizedBox.fromSize(size: size, child: artwork),
            ),
          );
          expect(tester.takeException(), isNull);
          expect(tester.getSize(find.byType(LinkArt)), size);
        }
      }
    }
  });

  testWidgets('device, logo and status artwork paint in compact layouts', (tester) async {
    for (final widget in const [
      BrandMark(),
      DeviceArt(server: false),
      DeviceArt(server: true),
      SignalArt(connected: true),
      SignalArt(connected: false),
      SignalArt(connected: false, disconnected: true),
      SignalArt(connected: false, opening: true),
      SignalArt(connected: false, failed: true),
    ]) {
      for (final width in [72.0, 390.0]) {
        await tester.pumpWidget(
          Center(
            child: SizedBox(width: width, height: 100, child: widget),
          ),
        );
        expect(tester.takeException(), isNull);
      }
    }
  });
}
