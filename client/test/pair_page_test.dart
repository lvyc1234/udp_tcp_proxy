import 'package:material_ui/material_ui.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:qr_flutter/qr_flutter.dart';
import 'package:udp_tcp_proxy/model.dart';
import 'package:udp_tcp_proxy/pair_page.dart';

void main() {
  const local = '192.0.2.1:50000';
  const peer = '198.51.100.2:50001';
  final code = List.filled(100, 'ABCD0123').join();
  final peerCode = List.filled(100, '1234BEEF').join();

  void resize(WidgetTester tester, Size size) {
    tester.view
      ..devicePixelRatio = 1
      ..physicalSize = size;
    addTearDown(tester.view.resetDevicePixelRatio);
    addTearDown(tester.view.resetPhysicalSize);
  }

  Future<void> showPage(
    WidgetTester tester, {
    bool manual = false,
    bool lan = false,
    String stun = defaultStun,
    VoidCallback? onUseDefaultStun,
    double rail = 0,
    NetworkSnapshot network = const NetworkSnapshot(),
    VoidCallback? useLan,
    bool v6 = false,
    SessionView? session,
    Future<String?> Function()? scan,
    ValueChanged<String>? pair,
    VoidCallback? connect,
    VoidCallback? reset,
    VoidCallback? retry,
    VoidCallback? back,
    VoidCallback? cancel,
    VoidCallback? diagnose,
  }) async {
    final profile = Profile()
      ..stun = stun
      ..server = false
      ..lan = lan
      ..manual = manual
      ..v6 = v6;
    final hole = v6 ? '[fd42::10]:50000' : local;
    final page = PairPage(
      profile: profile,
      network: network,
      onUseLan: useLan,
      onUseDefaultStun: onUseDefaultStun,
      session: session ?? SessionView(state: 'pair', localHole: hole, code: manual ? hole : code),
      onBack: back ?? () {},
      onCancel: cancel ?? () {},
      onDiagnose: diagnose ?? () {},
      onRetry: retry ?? () {},
      onPair: pair ?? (_) {},
      onConnect: connect ?? () {},
      onReset: reset ?? () {},
      onScan: scan,
    );
    await tester.pumpWidget(
      MaterialApp(
        home: Scaffold(
          body: rail == 0
              ? page
              : Row(
                  children: [
                    SizedBox(width: rail),
                    Expanded(child: page),
                  ],
                ),
        ),
      ),
    );
  }

  Future<void> tap(WidgetTester tester, String text) async {
    final target = find.text(text);
    await tester.ensureVisible(target);
    await tester.pumpAndSettle();
    await tester.tap(target);
    await tester.pumpAndSettle();
  }

  testWidgets('desktop copies QR payload and validates pasted CLI input', (tester) async {
    resize(tester, const Size(1100, 850));
    final paired = <String>[];
    String? copied;
    var reads = 0;
    final messenger = tester.binding.defaultBinaryMessenger;
    messenger.setMockMethodCallHandler(SystemChannels.platform, (call) async {
      if (call.method == 'Clipboard.setData') {
        copied = (call.arguments as Map)['text'] as String;
      }
      if (call.method == 'Clipboard.getData') {
        reads++;
        return <String, String>{'text': 'begin\n${peerCode.toLowerCase()}\nend'};
      }
      return null;
    });
    addTearDown(() => messenger.setMockMethodCallHandler(SystemChannels.platform, null));
    await showPage(tester, pair: paired.add);
    expect(find.byType(QrImageView), findsOneWidget);
    expect(find.text('扫码配对'), findsNothing);
    expect(reads, 0);
    await tap(tester, '复制我的配对码');
    expect(copied, code);
    await tap(tester, '粘贴对方的配对码');
    expect(reads, 1);
    expect(paired, isEmpty);
    await tester.enterText(find.byType(TextField), '123Z');
    await tap(tester, '校验配对码');
    expect(paired, isEmpty);
    expect(find.textContaining('完整的十六进制'), findsOneWidget);
    await tester.enterText(find.byType(TextField), code);
    await tap(tester, '校验配对码');
    expect(paired, isEmpty);
    expect(find.textContaining('本机的配对码'), findsOneWidget);
    await tap(tester, '粘贴对方的配对码');
    await tap(tester, '校验配对码');
    expect(paired, [peerCode]);
  });

  testWidgets('mobile scans code and prompts before opening a tunnel', (tester) async {
    resize(tester, const Size(390, 844));
    final paired = <String>[];
    var connects = 0;
    var resets = 0;
    await showPage(tester, pair: paired.add, scan: () async => peerCode);
    await tap(tester, '扫码配对');
    expect(paired, [peerCode]);
    await showPage(
      tester,
      session: SessionView(state: 'ready', code: code, localHole: local, peerHole: peer),
      connect: () => connects++,
      reset: () => resets++,
    );
    expect(find.text(peer), findsOneWidget);
    expect(find.text('确认对端信息'), findsOneWidget);
    expect(connects, 0);
    await tap(tester, '重新输入');
    expect(resets, 1);
    expect(connects, 0);
    await tap(tester, '确认连接');
    expect(connects, 1);
  });

  testWidgets('manual pairing handles self, ports and full-width punctuation', (tester) async {
    resize(tester, const Size(320, 640));
    final paired = <String>[];
    await showPage(tester, manual: true, pair: paired.add);
    expect(find.byType(QrImageView), findsNothing);
    expect(find.byType(TextField), findsOneWidget);
    for (final value in [local, '0.0.0.0:50', '192.0.2.2:0', '192.0.2.2:65536', '[::1]:50000']) {
      await tester.enterText(find.byType(TextField), value);
      await tap(tester, '核对地址');
      expect(paired, isEmpty, reason: value);
    }
    await tester.enterText(find.byType(TextField), '198。51。100。2：50001');
    await tap(tester, '核对地址');
    expect(paired, [peer]);
    await showPage(tester, manual: true, v6: true, pair: paired.add);
    for (final value in ['[fd42:0:0:0:0:0:0:10]:50000', '[::]:50001', peer]) {
      await tester.enterText(find.byType(TextField), value);
      await tap(tester, '核对地址');
      expect(paired, [peer], reason: value);
    }
    await tester.enterText(find.byType(TextField), '【fd42::2】：05001');
    await tap(tester, '核对地址');
    expect(paired, [peer, '[fd42::2]:5001']);
  });

  testWidgets('pending and failed sessions hide the old code and allow recovery', (tester) async {
    resize(tester, const Size(760, 720));
    final actions = <String>[];
    await showPage(
      tester,
      session: SessionView(state: 'starting', code: code),
    );
    expect(find.byType(CircularProgressIndicator), findsOneWidget);
    expect(find.byType(QrImageView), findsNothing);
    await showPage(
      tester,
      session: SessionView(state: 'error', error: '无法取得映射', code: code),
      diagnose: () => actions.add('diagnose'),
      retry: () => actions.add('retry'),
      cancel: () => actions.add('cancel'),
      back: () => actions.add('back'),
    );
    expect(find.byType(QrImageView), findsNothing);
    expect(find.text('无法取得映射'), findsOneWidget);
    await tap(tester, '网络诊断');
    await tap(tester, '重试');
    await tap(tester, '取消配对');
    await tester.tap(find.byTooltip('返回'));
    expect(actions, ['diagnose', 'retry', 'cancel', 'back']);
  });

  testWidgets('desktop keeps the heading at the top and shows the real STUN route', (tester) async {
    resize(tester, const Size(1280, 920));
    const network = NetworkSnapshot(
      v4: [Adapter('Wi-Fi', '192.0.2.12'), Adapter('Ethernet', '192.0.2.15')],
      defaultV4: Adapter('Wi-Fi', '192.0.2.12'),
    );
    final actions = <String>[];
    await showPage(
      tester,
      rail: 240,
      network: network,
      session: const SessionView(state: 'starting', attempt: 2, localIp: '192.0.2.15'),
      useLan: () => actions.add('lan'),
    );
    final top = tester.getTopLeft(find.text('设备配对')).dy;
    expect(top, lessThan(48));
    expect(find.textContaining('第 2 轮'), findsOneWidget);
    expect(find.textContaining('Ethernet · 192.0.2.15'), findsOneWidget);
    expect(find.text('使用局域网直连'), findsNothing);
    await showPage(
      tester,
      rail: 240,
      network: network,
      session: const SessionView(
        state: 'error',
        error: 'STUN 探测三次均未取得有效映射。',
        localIp: '192.0.2.15',
      ),
      retry: () => actions.add('retry'),
      back: () => actions.add('edit'),
      useLan: () => actions.add('lan'),
    );
    expect(tester.getTopLeft(find.text('设备配对')).dy, top);
    expect(find.text(Profile().stun), findsOneWidget);
    expect(find.textContaining('Ethernet · 192.0.2.15'), findsOneWidget);
    expect(find.text('配对方式'), findsNothing);
    expect(
      tester.getCenter(find.text('STUN 服务器')).dx,
      lessThan(tester.getCenter(find.text('STUN 探测失败')).dx),
    );
    await tap(tester, '修改网络设置');
    await tap(tester, '重试');
    await tap(tester, '使用局域网直连');
    expect(actions, ['edit', 'retry', 'lan']);

    await showPage(
      tester,
      rail: 240,
      session: SessionView(state: 'pair', code: code, localHole: local),
    );
    expect(tester.getTopLeft(find.text('设备配对')).dy, top);
    expect(find.text('使用局域网直连'), findsNothing);
    expect(tester.takeException(), isNull);
  });

  testWidgets('Use a new STUN service only after explicit confirmation', (tester) async {
    resize(tester, const Size(1216, 734));
    var requests = 0;
    const error = SessionView(state: 'error', error: 'STUN 探测三次均未取得有效映射。');
    await showPage(
      tester,
      rail: 240,
      session: error,
      stun: 'old.example:3478',
      onUseDefaultStun: () => requests++,
      useLan: () {},
    );
    expect(find.text('old.example:3478'), findsOneWidget);
    expect(requests, 0);
    await tap(tester, '改用 $defaultStun 重试');
    expect(requests, 1);
    await showPage(tester, rail: 240, session: error, onUseDefaultStun: () => requests++);
    expect(find.text('改用 $defaultStun 重试'), findsNothing);
    expect(tester.takeException(), isNull);
  });

  testWidgets('only IPv4 STUN failures offer a LAN retry on mobile', (tester) async {
    resize(tester, const Size(320, 640));
    var lanAttempts = 0;
    void useLan() => lanAttempts++;
    const failed = SessionView(state: 'error', error: '无法访问 STUN 服务器');
    for (final type in ['ipv6', 'lan', 'bind', 'no-callback']) {
      await showPage(
        tester,
        session: type == 'bind' ? const SessionView(state: 'error', error: '端口已占用') : failed,
        v6: type == 'ipv6',
        lan: type == 'lan',
        useLan: type == 'no-callback' ? null : useLan,
      );
      expect(find.text('使用局域网直连'), findsNothing);
      if (type == 'ipv6' || type == 'lan') expect(find.text('STUN 服务器'), findsNothing);
    }
    await showPage(tester, session: failed, useLan: useLan);
    await tap(tester, '使用局域网直连');
    expect(lanAttempts, 1);
    await showPage(tester, manual: true, lan: true);
    expect(find.text('交换直连地址'), findsOneWidget);
    expect(find.text('使用局域网直连'), findsNothing);
    expect(find.text('STUN 服务器'), findsNothing);
    expect(tester.takeException(), isNull);
  });
}
