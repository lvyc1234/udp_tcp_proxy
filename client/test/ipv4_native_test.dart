import 'dart:async';
import 'dart:io';
import 'dart:typed_data';

import 'package:flutter_test/flutter_test.dart';
import 'package:udp_tcp_proxy/model.dart';
import 'package:udp_tcp_proxy/tunnel.dart';

final _host = InternetAddress.loopbackIPv4;

Future<RawDatagramSocket> _socket([int port = 0]) async {
  final socket = await RawDatagramSocket.bind(_host, port, reuseAddress: false);
  addTearDown(socket.close);
  return socket;
}

// Each socket receives a single request. Keep it open for sending the response.
Future<Datagram> _receive(RawDatagramSocket socket) {
  final result = Completer<Datagram>();
  socket.listen((event) {
    if (event != RawSocketEvent.read) return;
    final packet = socket.receive();
    if (packet != null && !result.isCompleted) result.complete(packet);
  });
  return result.future.timeout(const Duration(seconds: 4));
}

Future<(Tunnel, SessionView, int)> _start(int port, {required bool server}) async {
  final stun = await _socket();
  final profile = Profile(
    server: server,
    port: port,
    ipv4: _host.address,
    stun: addressOf(_host.address, stun.port),
    pass: 'local-only',
    mine: server ? 'bravo' : 'alpha',
    theirs: server ? 'alpha' : 'bravo',
  );
  expect(profile.validate(), isNull);
  expect(profile.toConfig()['ipv4_addr_my'], _host.address);
  final tunnel = Tunnel(profile);
  addTearDown(tunnel.close);

  final request = await _receive(stun);
  expect(request.address.address, _host.address);
  final bytes = ByteData.sublistView(request.data);
  expect(bytes.getUint16(0), 0x0001);
  expect(bytes.getUint32(4), 0x2112a442);

  // STUN Binding Success with the original transaction ID and MAPPED-ADDRESS.
  final response = Uint8List(32)
    ..setRange(4, 20, request.data, 4)
    ..setRange(28, 32, request.address.rawAddress);
  ByteData.sublistView(response)
    ..setUint16(0, 0x0101)
    ..setUint16(2, 12)
    ..setUint16(20, 0x0001)
    ..setUint16(22, 8)
    ..setUint16(24, 1)
    ..setUint16(26, request.port);
  stun.send(response, request.address, request.port);

  final view = await waitForTunnel(tunnel, 'pair');
  expect(view.localIp, _host.address);
  expect(view.localHole, addressOf(_host.address, request.port));
  return (tunnel, view, request.port);
}

void main() {
  final skip = (Platform.environment['UDP_PROXY_BRIDGE'] ?? '').trim().isEmpty;
  test('IPv4 binding survives STUN, pairing and forwarding, then releases all ports', () async {
    final service = await _socket();
    final app = await _socket();
    final reservation = await _socket();
    final port = reservation.port;
    final (client, left, clientHole) = await _start(port, server: false);
    final (server, right, serverHole) = await _start(service.port, server: true);
    expect(client.pair(right.code), isTrue);
    expect(server.pair(left.code), isTrue);
    final ready = await waitForTunnel(client, 'ready');
    expect(ready.peerHole, right.localHole);
    expect(ready.peerService, addressOf(_host.address, service.port));
    expect((await waitForTunnel(server, 'ready')).peerHole, left.localHole);

    reservation.close();
    expect(client.connect(), isTrue);
    expect(server.connect(), isTrue);
    await Future.wait([waitForTunnel(client, 'waiting'), waitForTunnel(server, 'waiting')]);
    app.send([1, 3, 5], _host, port);
    final request = await _receive(service);
    expect(request.data, [1, 3, 5]);
    expect(request.address.address, _host.address);
    service.send([7, 11], request.address, request.port);
    final reply = await _receive(app);
    expect(reply.address.address, _host.address);
    expect(reply.port, port);
    expect(reply.data, [7, 11]);
    final live = await waitForTunnel(client, 'live');
    expect(live.txBytes, 3);
    expect(live.rxBytes, 2);
    await waitForTunnel(server, 'live');

    await Future.wait([client.close(), server.close()]);
    for (final released in [port, clientHole, serverHole]) {
      await _socket(released);
    }
  }, skip: skip);

  test(
    'Invalid IPv4 selection fails instead of silently falling back to the system route',
    () async {
      final stun = await _socket();
      final profile = Profile(
        ipv4: '::1',
        stun: addressOf(_host.address, stun.port),
        manual: true,
        secure: false,
      );
      expect(profile.validate(), isNotNull);
      final tunnel = Tunnel(profile);
      addTearDown(tunnel.close);
      final failed = await waitForTunnel(tunnel, 'error', limit: const Duration(seconds: 3));
      expect(failed.error, isNotEmpty);
      expect(failed.attempt, 0);
      expect(stun.receive(), isNull);
    },
    skip: skip,
  );
}
