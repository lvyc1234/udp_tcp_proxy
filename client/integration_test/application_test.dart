import 'package:flutter_test/flutter_test.dart';
import 'package:integration_test/integration_test.dart';
import 'package:udp_tcp_proxy/main.dart';
import 'package:udp_tcp_proxy/model.dart';
import 'package:udp_tcp_proxy/tunnel.dart';

class _IsolatedVault implements LocalVault {
  final key = 'udp_tcp_proxy.test.${DateTime.now().microsecondsSinceEpoch}';
  @override
  Future<String?> load() => SecureVault.storage.read(key: key);
  @override
  Future<void> store(String value) => SecureVault.storage.write(key: key, value: value);
  Future<void> erase() => SecureVault.storage.delete(key: key);
}

void main() {
  IntegrationTestWidgetsFlutterBinding.ensureInitialized();
  testWidgets('Installed native library, secure storage and self-test', (tester) async {
    final storage = _IsolatedVault();
    addTearDown(storage.erase);
    await storage.store('{"profiles":[],"theme":"light","v6":false,"secure":true}');
    expect(await storage.load(), contains('profiles'));
    final adapters = await NetworkSnapshot.read(defaultIpv4);
    final route = defaultIpv4();
    if (route.isNotEmpty) {
      expect(adapters.defaultV4?.ip, route);
    }
    await tester.pumpWidget(ProxyApp(vault: storage));
    await tester.pumpAndSettle();
    for (var n = 0; n < 50 && find.text('新建连接').evaluate().isEmpty; n++) {
      await tester.pump(const Duration(milliseconds: 100));
    }
    expect(find.text(appName), findsWidgets);
    if (tester.view.physicalSize.width / tester.view.devicePixelRatio < 760) {
      await tester.tap(find.text('设置').first);
      await tester.pumpAndSettle();
    }
    final button = find.text('本机自测').first;
    await tester.ensureVisible(button);
    await tester.tap(button);
    await tester.pumpAndSettle();
    await tester.tap(find.text('开始自测'));
    for (var n = 0; n < 100 && find.textContaining('往返验证成功').evaluate().isEmpty; n++) {
      await tester.pump(const Duration(milliseconds: 150));
    }
    expect(find.textContaining('往返验证成功'), findsOneWidget);
  });
}
