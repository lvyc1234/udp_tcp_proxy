import 'dart:async';
import 'dart:io';

import 'package:flutter_test/flutter_test.dart';
import 'package:udp_tcp_proxy/model.dart';
import 'package:udp_tcp_proxy/tunnel.dart';

final _host = InternetAddress.loopbackIPv4;

Future<RawDatagramSocket> _bind([int port = 0]) async {
  final socket = await RawDatagramSocket.bind(_host, port, reuseAddress: false);
  addTearDown(socket.close);
  return socket;
}

Future<Datagram> _receive(RawDatagramSocket socket) {
  final result = Completer<Datagram>();
  socket.listen((event) {
    if (event != RawSocketEvent.read) return;
    final packet = socket.receive();
    if (packet != null && !result.isCompleted) result.complete(packet);
  });
  return result.future.timeout(const Duration(seconds: 4));
}

void main() {
  final skip = (Platform.environment['UDP_PROXY_BRIDGE'] ?? '').trim().isEmpty;
  for (final manual in [true, false]) {
    final mode = manual ? 'manual addresses' : 'encrypted pairing codes';
    test('IPv4 LAN uses $mode without STUN and releases the sockets', () async {
      final stun = await _bind();
      final service = await _bind();
      final app = await _bind();
      final reservation = await _bind();
      final port = reservation.port;

      // A previously configured STUN endpoint must never receive traffic in LAN mode.
      var probes = 0;
      stun.listen((event) {
        if (event == RawSocketEvent.read && stun.receive() != null) probes++;
      });

      Tunnel start({required bool server}) {
        final profile = Profile(
          lan: true,
          ipv4: _host.address,
          server: server,
          port: server ? service.port : port,
          stun: server ? '' : addressOf(_host.address, stun.port),
          manual: manual,
          secure: !manual,
          pass: manual ? '' : 'lan-loopback',
          mine: server ? 'bravo' : 'alpha',
          theirs: server ? 'alpha' : 'bravo',
        );
        expect(profile.validate(), isNull);
        expect(profile.toConfig()['ipv4_lan'], '1');
        expect(profile.toConfig()['ipv4_addr_my'], _host.address);
        final tunnel = Tunnel(profile);
        addTearDown(tunnel.close);
        return tunnel;
      }

      final client = start(server: false);
      final server = start(server: true);
      final left = await waitForTunnel(client, 'pair');
      final right = await waitForTunnel(server, 'pair');
      final holes = <int>[];
      for (final view in [left, right]) {
        expect(view.attempt, 0);
        expect(view.localIp, _host.address);
        final hole = int.parse(view.localHole.split(':').last);
        expect(hole, inInclusiveRange(1, 65535));
        expect(view.localHole, addressOf(_host.address, hole));
        holes.add(hole);
        if (manual) {
          expect(view.code, view.localHole);
        } else {
          expect(view.code, matches(RegExp(r'^[0-9a-fA-F]+$')));
        }
      }
      expect(holes.first, isNot(holes.last));
      expect(client.pair(right.code), isTrue);
      expect(server.pair(left.code), isTrue);
      final clientReady = await waitForTunnel(client, 'ready');
      final serverReady = await waitForTunnel(server, 'ready');
      expect(clientReady.peerHole, right.localHole);
      expect(serverReady.peerHole, left.localHole);
      expect(clientReady.peerService, manual ? '' : addressOf(_host.address, service.port));
      expect(serverReady.peerService, manual ? '' : addressOf(_host.address, port));

      reservation.close();
      expect(client.connect(), isTrue);
      expect(server.connect(), isTrue);
      await Future.wait([waitForTunnel(client, 'waiting'), waitForTunnel(server, 'waiting')]);
      final incoming = _receive(service);
      app.send([1, 2, 3], _host, port);
      final request = await incoming;
      expect(request.address.address, _host.address);
      expect(request.data, [1, 2, 3]);
      final returning = _receive(app);
      service.send([4, 5], request.address, request.port);
      final reply = await returning;
      expect(reply.address.address, _host.address);
      expect(reply.port, port);
      expect(reply.data, [4, 5]);
      for (final tunnel in [client, server]) {
        expect((await waitForTunnel(tunnel, 'live')).attempt, 0);
      }

      await Future.wait([client.close(), server.close()]);
      for (final released in [port, ...holes]) {
        await _bind(released);
      }
      expect(probes, 0);
      expect(stun.receive(), isNull);
    }, skip: skip);
  }
}
