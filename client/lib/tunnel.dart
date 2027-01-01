import 'dart:async';
import 'dart:convert';
import 'dart:ffi';
import 'dart:io';
import 'dart:isolate';
import 'dart:typed_data';

import 'package:ffi/ffi.dart';

import 'model.dart';

DynamicLibrary _loadLibrary() {
  if (!const bool.fromEnvironment('dart.vm.product')) {
    final override = Platform.environment['UDP_PROXY_BRIDGE'];
    if (override != null && override.isNotEmpty) return DynamicLibrary.open(override);
  }
  if (Platform.isMacOS || Platform.isIOS) return DynamicLibrary.process();
  if (Platform.isLinux) {
    return DynamicLibrary.open(
      '${File(Platform.resolvedExecutable).parent.path}/lib/libudp_proxy_bridge.so',
    );
  }
  if (Platform.isWindows) {
    return DynamicLibrary.open(
      '${File(Platform.resolvedExecutable).parent.path}\\udp_proxy_bridge.dll',
    );
  }
  return DynamicLibrary.open('libudp_proxy_bridge.so');
}

final _library = _loadLibrary();
final _defaultIp = _library.lookupFunction<Pointer<Utf8> Function(), Pointer<Utf8> Function()>(
  'utp_default_ipv4',
);
final _start = _library
    .lookupFunction<Pointer<Void> Function(Pointer<Utf8>), Pointer<Void> Function(Pointer<Utf8>)>(
      'utp_create',
    );
final _submit = _library
    .lookupFunction<
      Int32 Function(Pointer<Void>, Pointer<Utf8>),
      int Function(Pointer<Void>, Pointer<Utf8>)
    >('utp_pair');
final _confirm = _library
    .lookupFunction<Int32 Function(Pointer<Void>), int Function(Pointer<Void>)>('utp_connect');
final _snapshot = _library
    .lookupFunction<Pointer<Utf8> Function(Pointer<Void>), Pointer<Utf8> Function(Pointer<Void>)>(
      'utp_poll',
    );
final _stop = _library.lookupFunction<Void Function(Pointer<Void>), void Function(Pointer<Void>)>(
  'utp_stop',
);
final _destroy = _library
    .lookupFunction<Void Function(Pointer<Void>), void Function(Pointer<Void>)>('utp_destroy');
void _release(int address) => _destroy(Pointer<Void>.fromAddress(address));
// Avoid capturing this object (and its native handle) in the isolate closure.
Future<void> _join(int address) => Isolate.run(() => _release(address));
String defaultIpv4() {
  try {
    return _defaultIp().toDartString();
  } on ArgumentError {
    return '';
  }
}

T _withText<T>(String value, T Function(Pointer<Utf8>) run) {
  if (value.contains('\x00')) throw const FormatException('无效字符');
  final ptr = value.toNativeUtf8(allocator: calloc);
  try {
    return run(ptr);
  } finally {
    calloc.free(ptr);
  }
}

class Tunnel {
  Tunnel(Profile profile, {bool test = false}) {
    final json = jsonEncode({...profile.toConfig(), if (test) 'is_test': '1'});
    _handle = _withText(json, _start);
    if (_handle == nullptr) throw StateError('无法启动代理线程');
  }
  late Pointer<Void> _handle;
  final _ticks = Stopwatch()..start();
  int _prevTx = 0, _prevRx = 0, _prevMs = 0;
  final List<RatePoint> _points = [];
  Future<void>? _closing;
  bool pair(String code) => _handle != nullptr && _withText(code, (v) => _submit(_handle, v)) == 1;
  bool connect() => _handle != nullptr && _confirm(_handle) == 1;
  SessionView poll() {
    if (_handle == nullptr) return const SessionView(state: 'stopped');
    final v = jsonDecode(_snapshot(_handle).toDartString()) as Map<String, dynamic>;
    final ms = _ticks.elapsedMilliseconds;
    if (v['state'] == 'waiting' || v['state'] == 'live') {
      if (_prevMs == 0) {
        _prevMs = ms;
      }
      if (ms - _prevMs >= 1000) {
        final tx = v['tx_bytes'] as int, rx = v['rx_bytes'] as int;
        final rate = 1000 / (ms - _prevMs);
        _points.add(RatePoint(tx: (tx - _prevTx) * rate, rx: (rx - _prevRx) * rate));
        if (_points.length > 300) _points.removeAt(0);
        _prevTx = tx;
        _prevRx = rx;
        _prevMs = ms;
      }
    }
    return SessionView.fromJson(v, List.unmodifiable(_points));
  }

  Future<void> close() {
    if (_closing != null) return _closing!;
    final handle = _handle;
    _handle = nullptr;
    _stop(handle);
    return _closing = _join(handle.address);
  }
}

Future<SessionView> waitForTunnel(
  Tunnel t,
  String state, {
  Duration limit = const Duration(seconds: 10),
}) async {
  final sw = Stopwatch()..start();
  while (sw.elapsed < limit) {
    final view = t.poll();
    if (view.state == state) return view;
    if (view.error.isNotEmpty) throw StateError(view.error);
    await Future<void>.delayed(const Duration(milliseconds: 40));
  }
  throw TimeoutException('等待代理状态超时');
}

/// Real UDP echo, with ephemeral ports. No external service or STUN involved.
Future<String> loopbackCheck() async {
  final host = InternetAddress.loopbackIPv4;
  final echo = await RawDatagramSocket.bind(host, 0);
  RawDatagramSocket? app, reserved;
  Tunnel? a, b;
  try {
    echo.listen((event) {
      if (event != RawSocketEvent.read) return;
      Datagram? packet;
      while ((packet = echo.receive()) != null) {
        final d = packet!;
        echo.send(d.data, d.address, d.port);
      }
    });
    reserved = await RawDatagramSocket.bind(host, 0);
    final listen = reserved.port;
    app = await RawDatagramSocket.bind(host, 0);
    a = Tunnel(Profile(manual: true, secure: false, port: listen), test: true);
    b = Tunnel(Profile(manual: true, secure: false, server: true, port: echo.port), test: true);
    final left = await waitForTunnel(a, 'pair');
    final right = await waitForTunnel(b, 'pair');
    if (!a.pair(right.code) || !b.pair(left.code)) throw StateError('无法交换本地地址');
    await Future.wait([waitForTunnel(a, 'ready'), waitForTunnel(b, 'ready')]);
    reserved.close();
    reserved = null;
    if (!a.connect() || !b.connect()) throw StateError('无法开始本机握手');
    await Future.wait([waitForTunnel(a, 'waiting'), waitForTunnel(b, 'waiting')]);
    final payload = Uint8List.fromList(
      utf8.encode('udp tcp proxy - ${DateTime.now().microsecondsSinceEpoch}'),
    );
    final reply = Completer<void>();
    final socket = app;
    socket.listen((event) {
      if (event != RawSocketEvent.read || reply.isCompleted) return;
      final d = socket.receive();
      if (d != null &&
          d.port == listen &&
          d.address.isLoopback &&
          d.data.length == payload.length) {
        for (int i = 0; i < payload.length; i++) {
          if (d.data[i] != payload[i]) return;
        }
        reply.complete();
      }
    });
    socket.send(payload, host, listen);
    await reply.future.timeout(const Duration(seconds: 4));
    await Future.wait([waitForTunnel(a, 'live'), waitForTunnel(b, 'live')]);
    return '127.0.0.1:$listen → 127.0.0.1:${echo.port}\n已验证 ${payload.length} 字节原样返回。';
  } finally {
    app?.close();
    reserved?.close();
    echo.close();
    await Future.wait([if (a != null) a.close(), if (b != null) b.close()]);
  }
}
