import 'dart:convert';
import 'dart:io';
import 'dart:ui' as ui;

import 'package:flutter/rendering.dart';
import 'package:flutter/widgets.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:integration_test/integration_test.dart';
import 'package:udp_tcp_proxy/main.dart';
import 'package:udp_tcp_proxy/model.dart';
import 'package:udp_tcp_proxy/pair_page.dart';

class _Vault implements LocalVault {
  _Vault(this.entry);
  final Profile? entry;

  @override
  Future<String?> load() async => jsonEncode({
    'theme': 'light',
    'v6': false,
    'secure': true,
    'profiles': [if (entry != null) entry],
  });

  @override
  Future<void> store(String value) async {}
}

void main() {
  IntegrationTestWidgetsFlutterBinding.ensureInitialized();
  testWidgets('Recover from a silent STUN server in a real window', (tester) async {
    final blackhole = await RawDatagramSocket.bind(InternetAddress.loopbackIPv4, 0);
    addTearDown(blackhole.close);
    var packets = 0;
    blackhole.listen((event) {
      if (event == RawSocketEvent.read && blackhole.receive() != null) packets++;
    });
    final profile = Profile(
      id: 'local-stun',
      name: '访问端 · 4567',
      ipv4: '127.0.0.1',
      manual: true,
      secure: false,
      stun: '127.0.0.1:${blackhole.port}',
    );
    final key = GlobalKey();
    Future<void> wait(bool Function() ready) async {
      for (var i = 0; i < 240; i++) {
        await tester.pump(const Duration(milliseconds: 100));
        if (ready()) return;
      }
      fail('Timed out while waiting for the native client');
    }

    Future<void> capture(String filename) async {
      final dir = Platform.environment['UTP_TEST_CAPTURES'];
      if (dir == null || dir.isEmpty) return;
      await tester.pump(const Duration(milliseconds: 320));
      final canvas = key.currentContext!.findRenderObject()! as RenderRepaintBoundary;
      final image = await canvas.toImage(pixelRatio: tester.view.devicePixelRatio);
      try {
        final bytes = await image.toByteData(format: ui.ImageByteFormat.png);
        await File('$dir/$filename.png').writeAsBytes(bytes!.buffer.asUint8List());
      } finally {
        image.dispose();
      }
    }

    Future<void> tap(String label) async {
      final target = find.text(label).first;
      await tester.ensureVisible(target);
      await tester.tap(target);
      await tester.pump(const Duration(milliseconds: 320));
    }

    Future<void> display(Profile? p) async {
      await tester.pumpWidget(
        RepaintBoundary(
          key: key,
          child: ProxyApp(key: UniqueKey(), vault: _Vault(p)),
        ),
      );
      await tester.pumpAndSettle();
      await wait(() => find.text(p?.title ?? '新建连接').evaluate().isNotEmpty);
    }

    await display(null);
    await capture('home');
    await tap('新建连接');
    await tester.pumpAndSettle();
    await capture('setup');
    await display(profile);
    await tap(profile.title);
    await tap('开始配对');
    await wait(() => find.text('STUN 探测失败').evaluate().isNotEmpty);
    expect(packets, greaterThanOrEqualTo(3));
    await capture('stun-error');
    final attempts = packets;
    await tap('使用局域网直连');
    PairPage page() => tester.widget<PairPage>(find.byType(PairPage));
    await wait(() => find.byType(PairPage).evaluate().isNotEmpty && page().session.state == 'pair');
    expect(page().profile.lan, isTrue);
    expect(page().profile.ipv4, profile.ipv4);
    expect(page().session.localHole, startsWith('127.0.0.1:'));
    expect(page().session.attempt, 0);
    expect(packets, attempts);
    await capture('lan-pair');
    await tester.pumpWidget(const SizedBox());
    await tester.pumpAndSettle();
  });
}
