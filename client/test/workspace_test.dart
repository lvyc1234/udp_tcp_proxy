import 'dart:convert';

import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';
import 'package:udp_tcp_proxy/dashboard.dart';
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
  testWidgets('sidebar New protects drafts and never overwrites the connection being edited', (
    tester,
  ) async {
    tester.view.devicePixelRatio = 1;
    tester.view.physicalSize = const Size(1320, 880);
    addTearDown(tester.view.resetPhysicalSize);
    addTearDown(tester.view.resetDevicePixelRatio);
    final original = Profile(id: 'saved', name: '原连接', port: 6301, manual: true, secure: false);
    final store = _Store()
      ..saved = jsonEncode({
        'theme': 'light',
        'v6': false,
        'secure': false,
        'profiles': [original],
      });
    final name = find.byKey(const ValueKey('setup.name'));
    String input(String field) =>
        tester.widget<TextField>(find.byKey(ValueKey('setup.$field'))).controller!.text;
    Finder side(String label) =>
        find.descendant(of: find.byType(DesktopSidebar), matching: find.text(label));
    Future<void> tap(Finder target) async {
      await tester.ensureVisible(target);
      await tester.pumpAndSettle();
      await tester.tap(target);
      await tester.pumpAndSettle();
    }

    await tester.pumpWidget(ProxyApp(vault: store));
    await tester.pumpAndSettle();
    await tap(side(original.title));
    await tap(find.text('编辑连接'));
    expect(input('name'), original.name);
    await tester.enterText(name, '编辑草稿');
    await tap(side('新建连接'));
    await tap(find.text('继续编辑'));
    expect(input('name'), '编辑草稿');
    await tap(side('新建连接'));
    await tap(find.text('放弃修改'));
    expect(input('name'), isEmpty);
    expect(input('port'), Profile().port.toString());

    await tester.enterText(name, '新建草稿');
    await tap(side('新建连接'));
    await tap(find.text('继续编辑'));
    expect(input('name'), '新建草稿');
    await tap(side('新建连接'));
    await tap(find.text('放弃修改'));
    expect(input('name'), isEmpty);
    await tester.enterText(name, '第二条连接');
    await tester.enterText(find.byKey(const ValueKey('setup.pass')), 'local-test');
    await tap(find.byKey(const ValueKey('setup.save')));
    final saved = jsonDecode(store.saved!)['profiles'] as List;
    expect(saved, hasLength(2));
    expect(saved.first, original.toJson());
    final added = Profile.fromJson(saved.last);
    expect(added.id, isNotEmpty);
    expect(added.id, isNot(original.id));
    expect(added.title, '第二条连接');
    expect(side(original.title), findsOneWidget);
    expect(side(added.title), findsOneWidget);
    await tester.pumpWidget(const SizedBox());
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
