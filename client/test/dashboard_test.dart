import 'package:material_ui/material_ui.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:udp_tcp_proxy/dashboard.dart';
import 'package:udp_tcp_proxy/model.dart';
import 'package:udp_tcp_proxy/tools_pages.dart';

void _ignore() {}

Widget _home(List<Profile> items, {VoidCallback onNew = _ignore}) {
  return HomePage(
    profiles: items,
    activeId: items.firstOrNull?.id,
    activeState: 'waiting',
    onNew: onNew,
    onImport: _ignore,
    onGuide: _ignore,
    onTest: _ignore,
    onOpen: (_) {},
  );
}

Widget _details(
  Profile profile,
  SessionView? session, {
  VoidCallback onInfo = _ignore,
  VoidCallback onDisconnect = _ignore,
  VoidCallback onLogs = _ignore,
  List<LogEntry> logs = const [],
}) {
  return DetailPage(
    profile: profile,
    session: session,
    logs: logs,
    onBack: _ignore,
    onConnect: _ignore,
    onDisconnect: onDisconnect,
    onEdit: _ignore,
    onDelete: _ignore,
    onDiagnose: _ignore,
    onInfo: onInfo,
    onLogs: onLogs,
  );
}

void _resize(WidgetTester tester, Size size) {
  tester.view.devicePixelRatio = 1;
  tester.view.physicalSize = size;
  addTearDown(tester.view.resetDevicePixelRatio);
  addTearDown(tester.view.resetPhysicalSize);
}

Future<void> _show(WidgetTester tester, Widget page, {bool dark = false}) async {
  final desktop = tester.view.physicalSize.width >= 760;
  await tester.pumpWidget(
    MaterialApp(
      theme: dark ? ThemeData.dark() : ThemeData.light(),
      home: Scaffold(
        body: Row(
          children: [
            if (desktop) SizedBox(width: tester.view.physicalSize.width < 980 ? 183 : 248),
            Expanded(child: page),
          ],
        ),
        bottomNavigationBar: !desktop && page is HomePage ? const SizedBox(height: 70) : null,
      ),
    ),
  );
  await tester.pumpAndSettle();
  expect(tester.takeException(), isNull);
}

void main() {
  for (final size in const [Size(320, 568), Size(390, 844), Size(780, 720), Size(1320, 880)]) {
    testWidgets('overview and running states at $size', (tester) async {
      _resize(tester, size);
      var created = false;
      await _show(tester, _home([], onNew: () => created = true));
      final create = find.text('新建连接');
      await tester.ensureVisible(create);
      await tester.tap(create);
      expect(created, isTrue);

      final long = Profile(
        id: 'a',
        name: 'IPv6 访问端名称很长的连接',
        v6: true,
        ip: 'fd42:abcd:1234:5678:9012:3456:7890:abcd',
        port: 65001,
      );
      await _show(tester, _home([long, Profile(id: 'b', server: true)]));
      expect(find.text('等待响应'), findsOneWidget);
      expect(find.text('已连接'), findsNothing);
      await _show(tester, _details(long, null));
      expect(find.text('开始配对'), findsOneWidget);
      await _show(tester, _details(long, SessionView(state: 'opening')));
      expect(find.text('取消连接'), findsOneWidget);
      await _show(tester, _details(long, SessionView(state: 'error', error: '本机网卡不可用')));
      expect(find.text('重新配对'), findsOneWidget);
      await _show(
        tester,
        _details(
          long,
          SessionView(
            state: 'live',
            peerService: '[fd42::8]:40001',
            localHole: '[fd42::9]:60000',
            rates: List.generate(300, (i) => RatePoint(tx: i * 0.5, rx: i * 1.5)),
          ),
        ),
        dark: true,
      );
      expect(find.text('断开连接'), findsOneWidget);
      expect(find.text('模拟'), findsNothing);
    });
  }

  testWidgets('manual session, traffic history, and mobile actions', (tester) async {
    _resize(tester, const Size(390, 844));
    var info = false, stopped = false;
    await _show(
      tester,
      _details(
        Profile(id: 'a', manual: true),
        SessionView(
          state: 'live',
          peerHole: '192.0.2.8:55001',
          peerService: '127.0.0.1:8081',
          rates: [RatePoint(tx: 1536, rx: 1048576)],
        ),
        onInfo: () => info = true,
        onDisconnect: () => stopped = true,
      ),
    );
    expect(find.text('192.0.2.8:55001'), findsOneWidget);
    expect(find.text('127.0.0.1:8081'), findsNothing);
    expect(find.text('1.5 KB/s', findRichText: true), findsOneWidget);
    expect(find.text('1.0 MB/s', findRichText: true), findsOneWidget);
    await tester.tap(find.text('5 分钟'));
    await tester.pumpAndSettle();
    expect(find.text('5 分钟前'), findsOneWidget);
    await tester.tap(find.byTooltip('更多操作'));
    await tester.pumpAndSettle();
    expect(find.text('编辑连接'), findsOneWidget);
    await tester.tap(find.text('连接信息'));
    await tester.pumpAndSettle();
    expect(info, isTrue);
    await tester.tap(find.text('断开连接'));
    expect(stopped, isTrue);
  });

  testWidgets('waiting is distinct from live and links to logs', (tester) async {
    _resize(tester, const Size(1320, 880));
    var openedLogs = false;
    final profile = Profile(id: 'a', ip: '0.0.0.0', port: 4567);
    await _show(
      tester,
      _details(
        profile,
        const SessionView(
          state: 'waiting',
          peerService: '127.0.0.1:32109',
          localHole: '192.0.2.3:50211',
        ),
        onLogs: () => openedLogs = true,
      ),
    );
    expect(find.text('127.0.0.1:4567'), findsOneWidget);
    expect(find.text('127.0.0.1:32109'), findsOneWidget);
    expect(find.text('已连接'), findsNothing);
    await tester.tap(find.text('排查原因'));
    await tester.pumpAndSettle();
    await tester.tap(find.text('查看日志'));
    await tester.pumpAndSettle();
    expect(openedLogs, isTrue);

    await _show(tester, _details(profile, null));
    expect(find.text('127.0.0.1:32109'), findsNothing);
    expect(find.text('192.0.2.3:50211'), findsNothing);
    expect(find.text('编辑连接'), findsOneWidget);
  });

  testWidgets('the most recent event opens its own details', (tester) async {
    _resize(tester, const Size(1320, 880));
    final profile = Profile(id: 'a', server: true);
    final logs = [
      for (var i = 1; i <= 4; i++)
        LogEntry(profileId: profile.id, name: profile.title, title: '活动 $i', detail: '记录 $i'),
    ];
    await _show(tester, _details(profile, const SessionView(state: 'live'), logs: logs));
    expect(find.text('等待流量采样'), findsOneWidget);
    expect(find.textContaining('活动 4', findRichText: true), findsNothing);
    final first = find.textContaining('活动 1', findRichText: true);
    await tester.ensureVisible(first);
    await tester.tap(first);
    await tester.pumpAndSettle();
    expect(find.text('日志详情'), findsOneWidget);
    final details = tester.widget<SelectableText>(
      find.descendant(of: find.byType(AlertDialog), matching: find.byType(SelectableText)),
    );
    expect(details.data, contains('记录 1'));
    expect(details.data, isNot(contains('记录 2')));
  });

  testWidgets('settings avoid duplicate desktop actions and expose mobile tools', (tester) async {
    _resize(tester, const Size(1320, 880));
    ThemeMode? mode;
    bool? v6, secure;
    var tested = false;
    final settings = SettingsPage(
      mode: ThemeMode.system,
      v6: false,
      secure: true,
      onMode: (v) => mode = v,
      onNetwork: (v) => v6 = v,
      onSecure: (v) => secure = v,
      onImport: _ignore,
      onTest: () => tested = true,
      onGuide: _ignore,
      onAbout: _ignore,
    );
    await _show(tester, settings);
    expect(find.text('本机自测'), findsNothing);
    expect(find.text('导入配置'), findsNothing);
    await tester.tap(find.text('深色'));
    await tester.tap(find.text('IPv6'));
    await tester.tap(find.byType(Switch));
    expect(mode, ThemeMode.dark);
    expect(v6, isTrue);
    expect(secure, isFalse);
    tester.view.physicalSize = const Size(320, 600);
    await _show(tester, settings, dark: true);
    final selfTest = find.text('本机自测').hitTestable();
    await tester.scrollUntilVisible(selfTest, 150);
    await tester.pumpAndSettle();
    expect(selfTest, findsOneWidget);
    await tester.tap(selfTest);
    expect(tested, isTrue);
    expect(find.text('导入配置'), findsOneWidget);
  });

  testWidgets('log filters and details are scoped to the supplied connection', (tester) async {
    _resize(tester, const Size(320, 640));
    final requests = <bool>[];
    final entries = [
      LogEntry(title: '正在打洞', name: '测试'),
      LogEntry(title: '端口占用', error: true, name: '测试'),
    ];
    LogsPage logs() =>
        LogsPage(entries: entries, filterName: '测试', onBack: _ignore, onClear: requests.add);
    await _show(tester, logs());
    await tester.tap(find.text('异常'));
    await tester.pumpAndSettle();
    expect(find.text('正在打洞'), findsNothing);
    expect(find.text('测试 · 1 条记录'), findsOneWidget);
    await tester.tap(find.text('端口占用'));
    await tester.pumpAndSettle();
    expect(find.text('复制记录'), findsOneWidget);
    await tester.tap(find.text('返回'));
    await tester.pumpAndSettle();
    await tester.tap(find.byTooltip('清空当前连接的异常日志'));
    expect(requests, [true]);
    entries.removeWhere((entry) => entry.error);
    await _show(tester, logs());
    expect(find.text('暂无异常记录'), findsOneWidget);
    final clear = tester.widget<IconButton>(find.widgetWithIcon(IconButton, Icons.delete_outline));
    expect(clear.onPressed, isNull);
    await tester.tap(find.text('全部'));
    await tester.pumpAndSettle();
    expect(find.text('正在打洞'), findsOneWidget);
    await tester.tap(find.byTooltip('清空当前连接的全部日志'));
    expect(requests, [true, false]);
  });
}
