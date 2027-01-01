import 'dart:async';
import 'dart:convert';
import 'dart:io';

import 'package:material_ui/material_ui.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:udp_tcp_proxy/main.dart';
import 'package:udp_tcp_proxy/model.dart';
import 'package:udp_tcp_proxy/tunnel.dart';
import 'package:udp_tcp_proxy/pair_page.dart';
import 'package:udp_tcp_proxy/dashboard.dart';

class _Memory implements LocalVault {
  _Memory(Profile value)
    : saved = jsonEncode({
        'v6': false,
        'secure': true,
        'theme': 'light',
        'profiles': [value],
      });
  String saved;
  @override
  Future<String?> load() async => saved;
  @override
  Future<void> store(String value) async => saved = value;
}

void main() {
  final enabled = Platform.environment['UDP_PROXY_BRIDGE'] != null;
  testWidgets(
    'Flutter enters an encrypted C++ tunnel, verifies service response, and releases its port',
    (tester) async {
      tester.view.devicePixelRatio = 1;
      tester.view.physicalSize = const Size(1320, 880);
      addTearDown(tester.view.resetPhysicalSize);
      addTearDown(tester.view.resetDevicePixelRatio);
      final addr = InternetAddress.loopbackIPv4;
      late RawDatagramSocket echo, app;
      late Tunnel server;
      late Profile client;
      late String remote;
      Future<void> tick([int ticks = 1]) async {
        for (int i = 0; i < ticks; i++) {
          await tester.runAsync(() => Future<void>.delayed(const Duration(milliseconds: 60)));
          await tester.pump(const Duration(milliseconds: 300));
        }
      }

      Future<void> awaitUi(bool Function() ready) async {
        for (int i = 0; i < 120; i++) {
          await tick();
          if (ready()) return;
        }
        fail('UI state timeout');
      }

      Future<void> tap(String title) async {
        final button = find.text(title).first;
        await tester.ensureVisible(button);
        await tester.pump();
        await tester.tap(button);
        await tester.pump(const Duration(milliseconds: 320));
        await tester.pump(const Duration(milliseconds: 350));
      }

      await tester.runAsync(() async {
        echo = await RawDatagramSocket.bind(addr, 0);
        app = await RawDatagramSocket.bind(addr, 0);
        final reserved = await RawDatagramSocket.bind(addr, 0);
        final port = reserved.port;
        echo.listen((event) {
          if (event == RawSocketEvent.read) {
            final packet = echo.receive();
            if (packet != null) {
              echo.send(packet.data.reversed.toList(), packet.address, packet.port);
            }
          }
        });
        const password = 'loopback-only';
        server = Tunnel(
          Profile(
            server: true,
            v6: true,
            ipv6: '::1',
            port: echo.port,
            pass: password,
            mine: 'bravo',
            theirs: 'alpha',
          ),
        );
        remote = (await waitForTunnel(server, 'pair')).code;
        client = Profile(
          id: 'local',
          name: '回环验证',
          v6: true,
          ipv6: '::1',
          port: port,
          pass: password,
          mine: 'alpha',
          theirs: 'bravo',
        );
        reserved.close();
      });
      try {
        final vault = _Memory(client);
        final channel = tester.binding.defaultBinaryMessenger;
        channel.setMockMethodCallHandler(
          SystemChannels.platform,
          (c) async => c.method == 'Clipboard.getData' ? <String, String>{'text': remote} : null,
        );
        addTearDown(() => channel.setMockMethodCallHandler(SystemChannels.platform, null));
        await tester.pumpWidget(ProxyApp(vault: vault));
        await tick(3);
        await tap(client.title);
        await tap('开始配对');
        await awaitUi(
          () =>
              find.byType(PairPage).evaluate().isNotEmpty &&
              tester.widget<PairPage>(find.byType(PairPage)).session.state == 'pair',
        );
        final code = tester.widget<PairPage>(find.byType(PairPage)).session.code;
        expect(server.pair(code), isTrue);
        await tap('粘贴对方的配对码');
        expect(
          tester.widget<TextField>(find.byType(TextField)).controller!.text == remote.toUpperCase(),
          isTrue,
        );
        await tap('校验配对码');
        await awaitUi(() => find.text('确认连接').evaluate().isNotEmpty);
        expect(server.poll().state, 'ready');
        await tap('确认连接');
        expect(server.connect(), isTrue);
        SessionView? view() => tester.widget<DetailPage>(find.byType(DetailPage)).session;
        await awaitUi(() => view()?.state == 'waiting' && server.poll().state == 'waiting');
        expect(view()!.peerService, '127.0.0.1:${echo.port}');
        final response = await tester.runAsync(() async {
          final result = Completer<List<int>>();
          app.listen((event) {
            if (event == RawSocketEvent.read && !result.isCompleted) {
              final reply = app.receive();
              if (reply != null) result.complete(reply.data);
            }
          });
          app.send([9, 5, 2, 7], addr, client.port);
          return result.future.timeout(const Duration(seconds: 4));
        });
        expect(response, [7, 2, 5, 9]);
        await awaitUi(() => view()?.state == 'live');
        expect(view()!.txBytes, 4);
        expect(view()!.rxBytes, 4);
        expect(find.text('已连接'), findsWidgets);
        await tap('断开连接');
        await tap('确认断开');
        await awaitUi(() => view() == null);
        await tester.runAsync(() async {
          final released = await RawDatagramSocket.bind(addr, client.port);
          released.close();
        });
        expect(jsonDecode(vault.saved)['profiles'].length, 1);
      } finally {
        await tester.pumpWidget(const SizedBox());
        await tester.runAsync(() async {
          await server.close();
          echo.close();
          app.close();
        });
      }
    },
    skip: !enabled,
    timeout: const Timeout(Duration(minutes: 1)),
  );
}
