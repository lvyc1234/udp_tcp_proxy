import 'dart:convert';
import 'dart:io';
import 'dart:ui' as ui;

import 'package:flutter/rendering.dart';
import 'package:flutter/widgets.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:integration_test/integration_test.dart';
import 'package:material_ui/material_ui.dart' show AlertDialog;
import 'package:udp_tcp_proxy/dashboard.dart';
import 'package:udp_tcp_proxy/main.dart';
import 'package:udp_tcp_proxy/model.dart';
import 'package:udp_tcp_proxy/pair_page.dart';
import 'package:udp_tcp_proxy/tools_pages.dart';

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

    final anchors = <String, Offset>{};
    final desktop = tester.view.physicalSize.width / tester.view.devicePixelRatio >= 760;
    Finder side(String label) =>
        find.descendant(of: find.byType(DesktopSidebar), matching: find.text(label));
    Future<void> capture(String filename) async {
      if (desktop) {
        for (final label in ['新建连接', '连接概览', '运行日志', '我的连接', '导入配置', '设置']) {
          final target = side(label);
          expect(target, findsOneWidget, reason: '$filename / $label');
          final position = tester.getTopLeft(target);
          expect(
            position,
            anchors.putIfAbsent(label, () => position),
            reason: '$filename / $label',
          );
        }
      }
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

    Future<void> tap(String label, {bool sidebar = false}) async {
      final target = sidebar ? side(label) : find.text(label).first;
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
    if (desktop) {
      await tap('运行日志', sidebar: true);
      await tester.pumpAndSettle();
      expect(find.byType(LogsPage), findsOneWidget);
      await capture('logs');
      await tap('设置', sidebar: true);
      await tester.pumpAndSettle();
      expect(find.byType(SettingsPage), findsOneWidget);
      await capture('settings');
      await tap('连接概览', sidebar: true);
      await tester.pumpAndSettle();
      expect(find.byType(HomePage), findsOneWidget);
    }
    await tap('新建连接', sidebar: desktop);
    await tester.pumpAndSettle();
    await capture('setup');
    await display(profile);
    if (desktop) await capture('overview-saved');
    await tap(profile.title, sidebar: desktop);
    if (desktop) await capture('detail');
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
    if (desktop) {
      final hole = page().session.localHole;
      await tap('新建连接', sidebar: true);
      await tester.pumpAndSettle();
      await tap('取消');
      await tester.pumpAndSettle();
      expect(page().session.localHole, hole);
      await tap('新建连接', sidebar: true);
      await tester.pumpAndSettle();
      await tester.tap(find.descendant(of: find.byType(AlertDialog), matching: find.text('取消配对')));
      await wait(() => find.byKey(const ValueKey('setup.name')).evaluate().isNotEmpty);
      expect(find.byType(PairPage), findsNothing);
      expect(side(profile.title), findsOneWidget);
      final released = await RawDatagramSocket.bind(
        InternetAddress.loopbackIPv4,
        int.parse(hole.split(':').last),
      );
      released.close();
    }
    await tester.pumpWidget(const SizedBox());
    await tester.pumpAndSettle();
  });
}
