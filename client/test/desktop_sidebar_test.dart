import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';
import 'package:udp_tcp_proxy/dashboard.dart';
import 'package:udp_tcp_proxy/model.dart';

const _pages = ['home', 'logs', 'edit', 'pair', 'settings', 'detail'];
const _controls = ['新建连接', '连接概览', '运行日志', '导入配置', '设置'];
const _anchors = [..._controls, '我的连接'];

void _resize(WidgetTester tester, Size size) {
  tester.view.devicePixelRatio = 1.25;
  tester.view.physicalSize = size * 1.25;
  addTearDown(tester.view.resetDevicePixelRatio);
  addTearDown(tester.view.resetPhysicalSize);
}

List<Profile> _profiles(int count) => [
  for (var n = 0; n < count; n++) Profile(id: 'profile-$n', name: '连接 $n', server: n.isOdd),
];

/// Keep the sidebar mounted across pages, just like the desktop workspace.
Future<void> _show(
  WidgetTester tester,
  String page,
  List<Profile> profiles,
  List<String> actions, {
  double textScale = 1,
}) async {
  await tester.pumpWidget(
    MaterialApp(
      builder: (context, child) => MediaQuery.withClampedTextScaling(
        minScaleFactor: textScale,
        maxScaleFactor: textScale,
        child: child!,
      ),
      home: Scaffold(
        body: Row(
          children: [
            DesktopSidebar(
              page: page,
              profiles: profiles,
              currentId: profiles.lastOrNull?.id,
              activeId: profiles.firstOrNull?.id,
              activeState: profiles.isEmpty ? null : 'live',
              onNew: () => actions.add('新建连接'),
              onHome: () => actions.add('连接概览'),
              onLogs: () => actions.add('运行日志'),
              onSettings: () => actions.add('设置'),
              onImport: () => actions.add('导入配置'),
              onOpen: (profile) => actions.add(profile.id),
            ),
            Expanded(child: Text(page)),
          ],
        ),
      ),
    ),
  );
  await tester.pumpAndSettle();
  expect(tester.takeException(), isNull, reason: 'sidebar on $page');
  expect(find.text('本机自测'), findsNothing);
}

Map<String, Offset> _positions(WidgetTester tester, Iterable<String> labels) {
  final result = <String, Offset>{};
  for (final label in labels) {
    final target = find.text(label);
    expect(target, findsOneWidget, reason: 'missing or duplicated $label');
    expect(target.hitTestable(), findsOneWidget, reason: '$label is off screen');
    result[label] = tester.getTopLeft(target);
  }
  return result;
}

Future<void> _reveal(WidgetTester tester, String label, double step) async {
  final visible = find.text(label).hitTestable();
  if (visible.evaluate().isEmpty) {
    await tester.scrollUntilVisible(visible, step, scrollable: find.byType(Scrollable).last);
    await tester.pumpAndSettle();
  }
  expect(visible, findsOneWidget, reason: 'cannot scroll to $label');
}

void main() {
  for (final width in [820.0, 1250.0]) {
    testWidgets('all sidebar sections retain their positions at width $width', (tester) async {
      _resize(tester, Size(width, 740));
      final actions = <String>[];
      await _show(tester, 'home', [], actions);
      final controls = _positions(tester, _anchors);

      for (final profiles in [<Profile>[], _profiles(2)]) {
        Map<String, Offset>? rows;
        for (final page in _pages) {
          await _show(tester, page, profiles, actions);
          final scope = '$page with ${profiles.length} profiles';
          expect(_positions(tester, _anchors), controls, reason: scope);
          final current = _positions(tester, profiles.map((p) => p.title));
          rows ??= current;
          expect(current, rows, reason: scope);
          expect(find.text('${profiles.length}'), findsOneWidget, reason: scope);
        }
      }
    });
  }

  testWidgets('sidebar buttons and saved connections invoke their own callbacks', (tester) async {
    _resize(tester, const Size(1250, 740));
    final actions = <String>[];
    for (final profiles in [<Profile>[], _profiles(2)]) {
      actions.clear();
      await _show(tester, 'pair', profiles, actions);
      for (final label in _controls) {
        await tester.tap(find.text(label));
        await tester.pumpAndSettle();
      }
      for (final profile in profiles) {
        await tester.tap(find.text(profile.title));
        await tester.pumpAndSettle();
      }
      expect(actions, [..._controls, ...profiles.map((p) => p.id)]);
    }
  });

  testWidgets('a short window can reach the last profile, settings and new connection', (
    tester,
  ) async {
    _resize(tester, const Size(980, 350));
    final actions = <String>[];
    final profiles = _profiles(8);
    await _show(tester, 'edit', profiles, actions);
    expect(find.byType(Scrollable), findsWidgets);
    await _reveal(tester, profiles.last.title, 120);
    await tester.tap(find.text(profiles.last.title));
    await _reveal(tester, '设置', 120);
    await tester.tap(find.text('设置'));
    await _reveal(tester, '新建连接', -120);
    await tester.tap(find.text('新建连接'));
    await tester.pumpAndSettle();
    expect(actions, [profiles.last.id, '设置', '新建连接']);
    expect(tester.takeException(), isNull);
  });

  testWidgets('a small font does not reduce space needed for fixed-height buttons', (tester) async {
    _resize(tester, const Size(980, 410));
    final actions = <String>[];
    await _show(tester, 'home', [], actions, textScale: .8);
    await _reveal(tester, '设置', 80);
    await _reveal(tester, '新建连接', -80);
  });

  testWidgets('scrolling a long profile list preserves navigation and list position', (
    tester,
  ) async {
    _resize(tester, const Size(1250, 740));
    final profiles = _profiles(30);
    final actions = <String>[];
    await _show(tester, 'home', profiles, actions);
    final anchors = _positions(tester, _anchors);
    final target = profiles[17];
    await _reveal(tester, target.title, 165);
    expect(find.text(profiles.first.title).hitTestable(), findsNothing);
    final row = _positions(tester, [target.title]);
    await tester.tap(find.text(target.title));
    await tester.pumpAndSettle();
    expect(actions, [target.id]);
    for (final page in [..._pages.skip(1), 'home']) {
      await _show(tester, page, profiles, actions);
      expect(_positions(tester, _anchors), anchors, reason: page);
      expect(_positions(tester, [target.title]), row, reason: page);
    }
  });
}
