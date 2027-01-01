import 'dart:async';

import 'package:material_ui/material_ui.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:udp_tcp_proxy/model.dart';
import 'package:udp_tcp_proxy/setup_page.dart';

const _wifi = Adapter('Wi-Fi', '192.0.2.10');
const _lan = Adapter('Ethernet', '192.0.2.20');
const _available = NetworkSnapshot(
  v4: [_lan, _wifi],
  defaultV4: _wifi,
  v6: [Adapter('Wi-Fi', 'fd42::10')],
);

Finder _field(String name) => find.byKey(ValueKey('setup.$name'));

String _read(WidgetTester t, String name) => t.widget<TextField>(_field(name)).controller!.text;

Future<void> _open(
  WidgetTester t,
  Size size, {
  Profile? profile,
  void Function(Profile, bool)? save,
  VoidCallback? cancel,
  bool unsaved = false,
  bool duplicate = false,
  NetworkSnapshot refreshed = _available,
}) async {
  t.view.devicePixelRatio = 1;
  t.view.physicalSize = size;
  addTearDown(t.view.resetPhysicalSize);
  addTearDown(t.view.resetDevicePixelRatio);
  await t.pumpWidget(
    MaterialApp(
      home: Scaffold(
        body: SetupPage(
          initial: profile ?? Profile(),
          unsaved: unsaved,
          network: _available,
          refreshNetwork: () async => refreshed,
          duplicate: (_) => duplicate,
          onCancel: cancel ?? () {},
          onSave: (p, connect) async {
            save?.call(p, connect);
          },
        ),
      ),
    ),
  );
  await t.pumpAndSettle();
}

Future<void> _tap(WidgetTester t, Finder what) async {
  await t.ensureVisible(what);
  await t.pumpAndSettle();
  await t.tap(what);
  await t.pumpAndSettle();
}

Future<void> _pick(WidgetTester t, String field, String option) async {
  await _tap(t, _field(field));
  await _tap(t, find.text(option).last);
}

void main() {
  testWidgets(
    'desktop LAN mode bypasses STUN but keeps the selected interface and public settings',
    (t) async {
      Profile? saved;
      await _open(
        t,
        const Size(1320, 880),
        profile: Profile(manual: true, secure: false, stun: 'incomplete'),
        save: (p, _) => saved = p,
      );
      expect(find.text('公网打洞'), findsOneWidget);
      expect(find.text('局域网直连'), findsOneWidget);
      await _tap(t, _field('next'));
      expect(saved, isNull);
      expect(find.textContaining('请输入主机名或 IPv4'), findsOneWidget);
      await _pick(t, 'ipv4', 'Ethernet · 192.0.2.20');
      await _tap(t, find.text('局域网直连'));
      expect(_field('stun'), findsNothing);
      expect(find.textContaining('可互通的局域网'), findsOneWidget);
      await _tap(t, _field('next'));
      expect(saved!.lan, isTrue);
      expect(saved!.toConfig()['ipv4_addr_my'], _lan.ip);
      expect(saved!.toConfig().containsKey('stun_addr'), isFalse);
      await _tap(t, find.text('IPv6'));
      expect(find.text('局域网直连'), findsNothing);
      expect(find.text('公网打洞'), findsNothing);
      expect(find.textContaining('可互通的局域网'), findsNothing);
      await _pick(t, 'nic6', 'Wi-Fi · fd42::10');
      await _tap(t, _field('save'));
      expect(saved!.v6, isTrue);
      expect(saved!.toConfig()['ipv6_addr_my'], 'fd42::10');
      await _tap(t, find.text('IPv4'));
      expect(_field('stun'), findsNothing);
      expect(t.widget<DropdownButton<String>>(_field('ipv4')).value, _lan.ip);
      await _tap(t, find.text('公网打洞'));
      expect(_read(t, 'stun'), 'incomplete');
      await t.enterText(_field('stun'), 'stun.example.org:3478');
      await _tap(t, _field('save'));
      expect(saved!.lan, isFalse);
      expect(saved!.toConfig()['stun_addr'], 'stun.example.org:3478');
    },
  );

  testWidgets('mobile network sheet applies or cancels only its own LAN selection', (t) async {
    final initial = Profile(manual: true, secure: false, stun: '');
    Profile? saved;
    await _open(t, const Size(320, 568), profile: initial, save: (p, _) => saved = p);
    expect(find.text('公网打洞'), findsNothing);
    await _tap(t, find.text('网络参数'));
    expect(find.text('局域网直连'), findsOneWidget);
    await _tap(t, find.text('局域网直连'));
    expect(_field('stun'), findsNothing);
    expect(find.textContaining('可互通的局域网'), findsOneWidget);
    await _tap(t, find.text('取消'));
    await _tap(t, find.text('网络参数'));
    expect(_field('stun'), findsOneWidget);
    await _tap(t, find.text('局域网直连'));
    await _tap(t, find.text('应用设置'));
    expect(find.text('局域网 · 系统默认'), findsOneWidget);
    await _tap(t, _field('back'));
    expect(find.text('放弃本次修改？'), findsOneWidget);
    await _tap(t, find.text('继续编辑'));
    await _tap(t, _field('save'));
    expect(saved!.lan, isTrue);
    expect(initial.lan, isFalse);
  });

  testWidgets('returning from pairing still protects unsaved settings', (t) async {
    var exits = 0;
    await _open(t, const Size(390, 844), unsaved: true, cancel: () => exits++);
    await _tap(t, _field('back'));
    await _tap(t, find.text('继续编辑'));
    expect(exits, 0);
    await _tap(t, _field('back'));
    await _tap(t, find.text('放弃修改'));
    expect(exits, 1);
  });

  testWidgets(
    'open network sheet follows resume snapshots without overwriting an explicit adapter',
    (t) async {
      t.view.devicePixelRatio = 1;
      t.view.physicalSize = const Size(390, 844);
      addTearDown(t.view.resetPhysicalSize);
      addTearDown(t.view.resetDevicePixelRatio);
      final net = ValueNotifier(_available);
      addTearDown(net.dispose);
      final pending = Completer<NetworkSnapshot>();
      var calls = 0;
      final profile = Profile();
      await t.pumpWidget(
        MaterialApp(
          home: Scaffold(
            body: ValueListenableBuilder<NetworkSnapshot>(
              valueListenable: net,
              builder: (context, snapshot, _) => SetupPage(
                initial: profile,
                network: snapshot,
                refreshNetwork: () {
                  calls++;
                  return pending.future;
                },
                duplicate: (_) => false,
                onSave: (_, _) async {},
                onCancel: () {},
              ),
            ),
          ),
        ),
      );
      await t.pumpAndSettle();
      await _tap(t, find.text('网络参数'));
      await _pick(t, 'ipv4', 'Ethernet · 192.0.2.20');
      await t.enterText(_field('hole'), '15000');
      // Simulate a snapshot supplied by the workspace's onResume listener.
      net.value = const NetworkSnapshot(v4: [_wifi], defaultV4: _wifi);
      await t.pumpAndSettle();
      expect(t.widget<DropdownButton<String>>(_field('ipv4')).value, _lan.ip);
      expect(_read(t, 'hole'), '15000');
      await _tap(t, find.text('应用设置'));
      expect(find.text('指定网卡不可用，请刷新或重新选择'), findsOneWidget);
      net.value = _available;
      await t.pumpAndSettle();
      expect(find.text('指定网卡不可用，请刷新或重新选择'), findsNothing);
      expect(calls, 0);
      await _tap(t, find.byTooltip('刷新本机网卡'));
      expect(calls, 1);
      await _tap(t, find.text('取消'));
      await t.pumpWidget(const SizedBox());
      pending.complete(_available);
      await t.pumpAndSettle();
      expect(t.takeException(), isNull);
    },
  );

  testWidgets(
    'desktop keeps adapters, port and keys independent across role and protocol changes',
    (t) async {
      Profile? result;
      bool? connect;
      await _open(
        t,
        const Size(1320, 880),
        save: (p, next) {
          result = p;
          connect = next;
        },
      );
      expect(find.text('配对方式'), findsOneWidget);
      expect(find.text('数据加密'), findsOneWidget);
      expect(find.text('系统默认 · Wi-Fi'), findsOneWidget);
      expect(_field('nic6'), findsNothing);
      expect(_read(t, 'port'), '4567');
      await _tap(t, find.text('服务端'));
      expect(_read(t, 'port'), '8081');
      expect(_field('idle'), findsNothing);
      await t.enterText(_field('port'), '32100');
      await _tap(t, find.text('访问端'));
      expect(_read(t, 'port'), '32100');
      await _pick(t, 'ipv4', 'Ethernet · 192.0.2.20');
      expect(_read(t, 'ip'), '127.0.0.1');
      await _tap(t, find.text('IPv6'));
      await _pick(t, 'nic6', 'Wi-Fi · fd42::10');
      await _tap(t, find.text('IPv4'));
      expect(t.widget<DropdownButton<String>>(_field('ipv4')).value, _lan.ip);
      await t.enterText(_field('pass'), 'example-pass');
      await t.enterText(_field('mine'), 'local-example');
      await t.enterText(_field('theirs'), 'remote-example');
      await _tap(t, _field('next'));
      expect(connect, isTrue);
      expect(result!.ipv4, _lan.ip);
      expect(result!.ipv6, 'fd42::10');
      expect(result!.toConfig()['ipv4_addr_my'], _lan.ip);
      expect(result!.toConfig().containsKey('ipv6_addr_my'), isFalse);
      expect(result!.ip, '127.0.0.1');
    },
  );

  testWidgets('mobile offers a single pairing control group and discards cancelled sheet changes', (
    t,
  ) async {
    Profile? result;
    await _open(
      t,
      const Size(390, 844),
      save: (p, next) {
        result = p;
      },
    );
    expect(find.text('配对方式'), findsNothing);
    expect(find.text('数据加密'), findsNothing);
    await _tap(t, find.text('网络参数'));
    expect(find.text('配对方式'), findsNothing);
    expect(find.text('数据加密'), findsNothing);
    await _pick(t, 'ipv4', 'Ethernet · 192.0.2.20');
    await _tap(t, find.text('取消'));
    await _tap(t, find.text('网络参数'));
    expect(t.widget<DropdownButton<String>>(_field('ipv4')).value, isEmpty);
    await _tap(t, find.text('应用设置'));
    await _tap(t, find.text('配对与密钥'));
    expect(find.text('配对方式'), findsOneWidget);
    expect(find.text('数据加密'), findsOneWidget);
    await _tap(t, find.text('手动配对'));
    expect(_field('pass'), findsNothing);
    expect(_field('mine'), findsOneWidget);
    await _tap(t, find.byType(Switch));
    expect(_field('mine'), findsNothing);
    await _tap(t, find.text('应用设置'));
    await _tap(t, _field('save'));
    expect(result!.manual, isTrue);
    expect(result!.secure, isFalse);
    expect(result!.toConfig().containsKey('ipv4_addr_my'), isFalse);
  });

  testWidgets('a removed adapter is reported and never silently replaced', (t) async {
    var saves = 0;
    await _open(
      t,
      const Size(1024, 768),
      profile: Profile(ipv4: _lan.ip, secure: false, manual: true),
      refreshed: const NetworkSnapshot(v4: [_wifi], defaultV4: _wifi),
      save: (_, _) => saves++,
    );
    await _tap(t, find.byTooltip('刷新本机网卡'));
    await _tap(t, _field('next'));
    expect(find.text('指定网卡不可用，请刷新或重新选择'), findsOneWidget);
    expect(saves, 0);
    await _pick(t, 'ipv4', '系统默认 · Wi-Fi');
    await _tap(t, _field('next'));
    expect(saves, 1);
  });

  testWidgets('validation and unsaved changes survive layout changes', (t) async {
    var exits = 0;
    await _open(t, const Size(320, 568), cancel: () => exits++);
    await _tap(t, find.text('网络参数'));
    await _tap(t, find.text('应用设置'));
    await _tap(t, _field('back'));
    expect(exits, 1);
    await t.enterText(_field('port'), '70000');
    await _tap(t, _field('next'));
    expect(find.text('端口范围为 1 到 65535'), findsOneWidget);
    t.view.physicalSize = const Size(760, 720);
    await t.pumpAndSettle();
    expect(_read(t, 'port'), '70000');
    await _tap(t, _field('back'));
    expect(find.text('放弃本次修改？'), findsOneWidget);
    await _tap(t, find.text('继续编辑'));
    expect(exits, 1);
    await _tap(t, _field('back'));
    await _tap(t, find.text('放弃修改'));
    expect(exits, 2);
  });

  testWidgets('manual IPv6 and HTTP sources do not overwrite the other source', (t) async {
    Profile? result;
    await _open(
      t,
      const Size(940, 720),
      profile: Profile(manual: true, secure: false),
      save: (p, _) => result = p,
    );
    await _tap(t, find.text('IPv6'));
    await _pick(t, 'nic6', '手动填写');
    await t.enterText(_field('ipv6'), '[::1]');
    await _pick(t, 'nic6', 'HTTP 查询');
    await t.enterText(_field('api'), 'https://example.invalid');
    await _tap(t, _field('save'));
    expect(find.text('请输入有效的 HTTP 地址'), findsOneWidget);
    expect(result, isNull);
    await _pick(t, 'nic6', '手动填写');
    expect(_read(t, 'ipv6'), '[::1]');
    await _tap(t, _field('save'));
    expect(result!.toConfig()['ipv6_addr_my'], '::1');
    expect(result!.toConfig().containsKey('ipv6_addr_api'), isFalse);
    expect(result!.toConfig().containsKey('stun_addr'), isFalse);
  });

  testWidgets('invalid numeric paste and duplicate titles prevent saving', (t) async {
    int saves = 0;
    await _open(
      t,
      const Size(1280, 840),
      profile: Profile(manual: true, secure: false, id: 'saved'),
      duplicate: true,
      save: (_, _) => saves++,
    );
    expect(find.text('编辑连接'), findsOneWidget);
    await t.enterText(_field('hole'), '-1');
    await _tap(t, _field('save'));
    expect(_read(t, 'hole'), '-1');
    expect(find.text('打洞端口范围为 0 到 65535'), findsOneWidget);
    await t.enterText(_field('hole'), '0');
    await _tap(t, _field('save'));
    expect(find.text('已有同名连接，请换一个名称'), findsOneWidget);
    expect(saves, 0);
  });

  testWidgets('empty secure credentials route to mobile sheet without mutating the source', (
    t,
  ) async {
    final initial = Profile();
    await _open(t, const Size(390, 844), profile: initial);
    await _tap(t, _field('next'));
    expect(find.text('请填写双方约定的配对口令'), findsOneWidget);
    await t.enterText(_field('pass'), 'test input');
    await _tap(t, find.text('应用设置'));
    expect(find.text('开启加密时须填写两项种子'), findsOneWidget);
    await _tap(t, find.text('取消'));
    expect(initial.pass, isEmpty);
    await _tap(t, _field('next'));
    expect(_read(t, 'pass'), isEmpty);
  });
}
