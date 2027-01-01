import 'dart:convert';

import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';
import 'package:udp_tcp_proxy/main.dart';
import 'package:udp_tcp_proxy/model.dart';

class _Store implements LocalVault {
  String? saved;
  @override
  Future<String?> load() async => saved;
  @override
  Future<void> store(String value) async => saved = value;
}

void main() {
  test('CLI profile import preserves addresses and only prints masked secrets', () {
    final source = Profile(
      ip: '0.0.0.0',
      port: 54321,
      ipv4: '127.0.0.1',
      pass: 'x=pair-secret',
      mine: 'test-mine',
      theirs: 'test-theirs',
    );
    final config = source.toConfig().entries.map((e) => '${e.key}=${e.value}').join('\r\n');
    final p = Profile.parse('\uFEFF$config\nremote_proxy_ip=127.0.0.2\nremote_proxy_port=3211');
    expect(p.access, '127.0.0.1:54321');
    expect(p.ipv4, '127.0.0.1');
    expect(p.pass, 'x=pair-secret');
    expect(p.preview, isNot(contains('remote_proxy')));
    for (final key in [p.pass, p.mine, p.theirs]) {
      expect(p.preview, isNot(contains(key)));
    }
    expect(Profile.fromJson(jsonDecode(jsonEncode(source))).toConfig(), source.toConfig());
    expect(
      Profile.parse(config.replaceFirst('ipv4_addr_my=127.0.0.1', 'ipv4_addr_my=0.0.0.0')).ipv4,
      isEmpty,
    );
    expect(
      () => Profile.parse(config.replaceFirst('ipv4_addr_my=127.0.0.1', 'ipv4_addr_my=::1')),
      throwsFormatException,
    );
    expect(
      () => Profile.parse(config.replaceFirst('proxy_local_port=54321', 'proxy_local_port=0')),
      throwsFormatException,
    );
  });
  for (final width in [390.0, 1320.0]) {
    testWidgets('save and reload a connection at $width', (tester) async {
      tester.view.devicePixelRatio = 1;
      tester.view.physicalSize = Size(width, 880);
      addTearDown(tester.view.resetPhysicalSize);
      addTearDown(tester.view.resetDevicePixelRatio);
      final store = _Store();
      Future<void> step(String label) async {
        final button = find.text(label).first;
        await tester.ensureVisible(button);
        await tester.pumpAndSettle();
        await tester.tap(button);
        await tester.pumpAndSettle();
      }

      await tester.pumpWidget(ProxyApp(vault: store));
      await tester.pumpAndSettle();
      expect(find.text(appName), findsWidgets);
      await step('新建连接');
      await tester.enterText(find.byKey(const ValueKey('setup.name')), '已保存的配置');
      if (width < 760) {
        await step('配对与密钥');
      }
      for (final k in ['pass', 'mine', 'theirs']) {
        final input = find.byKey(ValueKey('setup.$k'));
        await tester.ensureVisible(input);
        await tester.enterText(input, 'widget-$k');
      }
      if (width < 760) {
        await step('应用设置');
      }
      await step('仅保存');
      expect(store.saved, isNotNull);
      await tester.pumpWidget(const SizedBox());
      await tester.pumpWidget(ProxyApp(vault: store));
      await tester.pumpAndSettle();
      expect(find.text('已保存的配置'), findsWidgets);
      await step('已保存的配置');
      expect(find.text('开始配对'), findsWidgets);
      await tester.pumpWidget(const SizedBox());
    });
  }
}
