import 'dart:io';

import 'package:udp_tcp_proxy/model.dart';
import 'package:udp_tcp_proxy/tunnel.dart';

Future<void> main(List<String> args) async {
  final count = args.isEmpty ? 3 : int.parse(args.first);
  final n = await NetworkSnapshot.read(defaultIpv4);
  if (n.v4.isEmpty) throw StateError('No IPv4 interface');
  stdout.writeln('IPv4 route matched: ${n.defaultV4 != null}');
  for (var i = 0; i < count; i++) {
    await loopbackCheck();
    stdout.writeln('Native loopback ${i + 1}/$count OK');
  }
}
