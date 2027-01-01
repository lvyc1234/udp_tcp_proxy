import 'dart:io';

const appName = 'udp tcp proxy';
const defaultStun = 'stun.cloudflare.com:3478';
String addressOf(String ip, int port) => ip.contains(':') ? '[$ip]:$port' : '$ip:$port';
String _strip(String v) => v.startsWith('[') && v.endsWith(']') ? v.substring(1, v.length - 1) : v;
bool _ip(String v, InternetAddressType type) => InternetAddress.tryParse(v)?.type == type;

class Adapter {
  const Adapter(this.name, this.ip);
  final String name, ip;
}

class NetworkSnapshot {
  const NetworkSnapshot({this.v4 = const [], this.v6 = const [], this.defaultV4});
  final List<Adapter> v4, v6;
  final Adapter? defaultV4;
  static Future<NetworkSnapshot> read(String Function() route) async {
    final a4 = <Adapter>[], a6 = <Adapter>[];
    try {
      for (final card in await NetworkInterface.list(
        includeLoopback: true,
        includeLinkLocal: false,
      )) {
        for (final addr in card.addresses) {
          if (addr.isMulticast || addr.address.contains('%')) continue;
          (addr.type == InternetAddressType.IPv4 ? a4 : a6).add(Adapter(card.name, addr.address));
        }
      }
    } on SocketException {
      /* allow manual IPv6 and automatic IPv4 */
    }
    for (final list in [a4, a6]) {
      list.sort((a, b) {
        final left = InternetAddress(a.ip).isLoopback;
        final right = InternetAddress(b.ip).isLoopback;
        return left == right
            ? a.name.compareTo(b.name)
            : left
            ? 1
            : -1;
      });
    }
    final local = route();
    return NetworkSnapshot(v4: a4, v6: a6, defaultV4: a4.where((a) => a.ip == local).firstOrNull);
  }

  String describe(Profile p, {String actual = ''}) {
    if (p.v6) {
      return actual.isNotEmpty
          ? actual
          : p.v6Mode == 'api'
          ? 'HTTP 查询'
          : p.ipv6;
    }
    final ip = actual.isNotEmpty && actual != '0.0.0.0' ? actual : p.ipv4;
    final nic = ip.isEmpty ? defaultV4 : v4.where((a) => a.ip == ip).firstOrNull;
    final desc = nic == null ? ip : '${nic.name} · ${nic.ip}';
    return p.ipv4.isNotEmpty
        ? desc
        : desc.isEmpty
        ? '跟随系统'
        : '系统默认 · $desc';
  }
}

class Profile {
  Profile({
    this.id = '',
    this.name = '',
    this.server = false,
    this.v6 = false,
    this.lan = false,
    this.manual = false,
    this.secure = true,
    this.ip = '127.0.0.1',
    int? port,
    this.hole = 0,
    this.idle = 60000,
    this.ipv4 = '',
    this.ipv6 = '',
    this.v6Mode = 'nic',
    this.stun = defaultStun,
    this.api = '',
    this.pass = '',
    this.mine = '',
    this.theirs = '',
  }) : port = port ?? (server ? 8081 : 4567);
  String id, name, ip, stun, ipv4, ipv6, v6Mode, api, pass, mine, theirs;
  bool server, v6, lan, manual, secure;
  int port, hole, idle;
  String get role => server ? '服务端' : '访问端';
  String get title => name.trim().isEmpty ? '$role · $port' : name.trim();
  String get endpoint => addressOf(ip, port);
  String get access {
    if (server) return endpoint;
    final addr = InternetAddress.tryParse(ip);
    if (addr == InternetAddress.anyIPv4) return addressOf('127.0.0.1', port);
    if (addr == InternetAddress.anyIPv6) return addressOf('::1', port);
    return endpoint;
  }

  Profile copy() => Profile(
    id: id,
    name: name,
    server: server,
    v6: v6,
    lan: lan,
    manual: manual,
    secure: secure,
    ip: ip,
    port: port,
    hole: hole,
    idle: idle,
    ipv4: ipv4,
    ipv6: ipv6,
    v6Mode: v6Mode,
    stun: stun,
    api: api,
    pass: pass,
    mine: mine,
    theirs: theirs,
  );
  String? validate() {
    if (InternetAddress.tryParse(ip) == null || ip.contains('%')) return '请填写有效的本机 IP 地址';
    if (port < 1 || port > 65535 || hole < 0 || hole > 65535) return '请检查本机端口和打洞端口';
    if (!server && (idle <= 0 || idle > 2147483647)) return '空闲超时应为正整数毫秒';
    if (v6) {
      if (v6Mode == 'api') {
        final uri = Uri.tryParse(api);
        if (uri == null || uri.scheme != 'http' || uri.host.isEmpty) return '请填写 HTTP 查询地址';
      } else if (!_ip(ipv6, InternetAddressType.IPv6) ||
          InternetAddress(ipv6) == InternetAddress.anyIPv6) {
        return '请选择有效的 IPv6 地址';
      }
    } else {
      if (ipv4.isNotEmpty && !_ip(ipv4, InternetAddressType.IPv4)) return '请重新选择 IPv4 网卡';
      final m = RegExp(r'^([^:/\s]+):([0-9]{1,5})$').firstMatch(stun);
      if (!lan && (m == null || int.parse(m[2]!) < 1 || int.parse(m[2]!) > 65535)) {
        return '请填写 STUN 服务器地址及端口';
      }
    }
    if (!manual && (pass.trim().isEmpty || pass.trim() == 'not')) return '请填写配对口令';
    if (secure && (mine.trim().isEmpty || theirs.trim().isEmpty)) return '请填写双方种子';
    if ([
      pass,
      mine,
      theirs,
      ip,
      api,
      stun,
      ipv4,
      ipv6,
    ].any((s) => s.contains(RegExp(r'[\r\n\x00]')))) {
      return '配置包含不支持的控制字符';
    }
    return null;
  }

  Map<String, String> toConfig() => {
    'is_producer': server ? '1' : '0',
    'use_ipv6': v6 ? '1' : '0',
    'proxy_local_ip': ip,
    'proxy_local_port': '$port',
    'local_hole_port': '$hole',
    if (!server) 'udp_client_idle_ms': '$idle',
    'reliable_type': '-1',
    if (!v6) ...{
      if (lan) 'ipv4_lan': '1' else 'stun_addr': stun,
      if (ipv4.isNotEmpty) 'ipv4_addr_my': ipv4,
    } else if (v6Mode == 'api')
      'ipv6_addr_api': api
    else
      'ipv6_addr_my': ipv6,
    'pair_key': manual ? 'not' : pass.trim(),
    'encrypt_type': secure ? '0' : '-1',
    'custom_agreed_key_gen': secure ? '1' : '0',
    if (secure) ...{'cryptor_seed_my': mine.trim(), 'cryptor_seed_peer': theirs.trim()},
  };
  String get preview => toConfig().entries
      .map((e) {
        final sensitive = e.key.startsWith('cryptor_seed') || e.key == 'pair_key' && !manual;
        return '${e.key}=${sensitive ? '••••••' : e.value}';
      })
      .join('\n');
  Map<String, dynamic> toJson() => {
    'id': id,
    'name': name,
    'config': toConfig(),
    'lan': lan,
    'v6Mode': v6Mode,
    'ipv4': ipv4,
    'ipv6': ipv6,
    'api': api,
    'stun': stun,
    'idle': idle,
  };
  factory Profile.fromJson(Map<String, dynamic> saved) {
    final p = Profile.fromConfig(Map<String, String>.from(saved['config'] as Map));
    return p
      ..id = saved['id'] as String
      ..name = saved['name'] as String
      ..lan = (saved['lan'] as bool?) ?? p.lan
      ..v6Mode = saved['v6Mode'] as String
      ..ipv4 = saved['ipv4'] as String
      ..ipv6 = saved['ipv6'] as String
      ..api = saved['api'] as String
      ..stun = saved['stun'] as String
      ..idle = saved['idle'] as int;
  }
  factory Profile.parse(String text) {
    final c = <String, String>{};
    for (final line in text.replaceFirst('\ufeff', '').split('\n')) {
      if (line.trim().isEmpty || line.trimLeft().startsWith('#')) continue;
      final i = line.indexOf('=');
      if (i <= 0) throw const FormatException('请使用每行一项的 key=value 格式');
      c[line.substring(0, i).trim()] = line.substring(i + 1).trim();
    }
    return Profile.fromConfig(c);
  }
  factory Profile.fromConfig(Map<String, String> c) {
    int integer(String key, [int? fallback]) {
      if (!c.containsKey(key) && fallback != null) return fallback;
      return int.tryParse(c[key] ?? '') ?? (throw FormatException('$key 缺失或不是整数'));
    }

    bool flag(String key, int fallback) {
      final v = integer(key, fallback);
      if (v != 1 && v != 0) throw FormatException('$key 只能为 0 或 1');
      return v == 1;
    }

    if (integer('reliable_type', -1) != -1) throw const FormatException('仅支持 UDP 转发');
    final enc = integer('encrypt_type', 0);
    if (![0, -1].contains(enc) || enc == 0 && !flag('custom_agreed_key_gen', 0)) {
      throw const FormatException('请检查加密类型与自定义种子配置');
    }
    final lan = flag('ipv4_lan', 0);
    if (lan && flag('use_ipv6', 0)) throw const FormatException('局域网直连只适用于 IPv4');
    final manual = c['pair_key'] == 'not';
    final v4 = c['ipv4_addr_my'] ?? '', v6 = _strip(c['ipv6_addr_my'] ?? '');
    final p = Profile(
      ip: c['proxy_local_ip'] ?? '',
      port: integer('proxy_local_port'),
      server: flag('is_producer', 1),
      v6: flag('use_ipv6', 0),
      lan: lan,
      secure: enc == 0,
      manual: manual,
      hole: integer('local_hole_port', 0),
      idle: integer('udp_client_idle_ms', 60000),
      stun: c['stun_addr'] ?? (lan ? defaultStun : ''),
      ipv4: v4 == '0.0.0.0' ? '' : v4,
      ipv6: v6,
      api: c['ipv6_addr_api'] ?? '',
      v6Mode: v6.isNotEmpty
          ? 'manual'
          : c.containsKey('ipv6_addr_api')
          ? 'api'
          : 'nic',
      pass: manual ? '' : c['pair_key'] ?? '',
      mine: c['cryptor_seed_my'] ?? '',
      theirs: c['cryptor_seed_peer'] ?? '',
    );
    final issue = p.validate();
    if (issue != null) throw FormatException(issue);
    return p;
  }
}

class RatePoint {
  const RatePoint({this.tx = 0, this.rx = 0});
  final double tx, rx;
}

class SessionView {
  const SessionView({
    this.state = 'starting',
    this.error = '',
    this.localHole = '',
    this.peerHole = '',
    this.peerService = '',
    this.nat = '',
    this.localIp = '',
    this.code = '',
    this.txBytes = 0,
    this.rxBytes = 0,
    this.txPackets = 0,
    this.rxPackets = 0,
    this.attempt = 0,
    this.rates = const [],
  });
  final String state, error, localHole, peerHole, peerService, nat, localIp, code;
  final int txBytes, rxBytes, txPackets, rxPackets, attempt;
  final List<RatePoint> rates;
  factory SessionView.fromJson(Map<String, dynamic> v, List<RatePoint> samples) => SessionView(
    state: v['state'],
    error: v['error'] ?? '',
    localHole: v['local_hole'] ?? '',
    peerHole: v['peer_hole'] ?? '',
    peerService: v['peer_service'] ?? '',
    nat: v['nat'] ?? '',
    localIp: v['local_ip'] ?? '',
    code: v['code'] ?? '',
    txBytes: v['tx_bytes'] ?? 0,
    rxBytes: v['rx_bytes'] ?? 0,
    txPackets: v['tx_packets'] ?? 0,
    rxPackets: v['rx_packets'] ?? 0,
    attempt: v['stun_attempt'] ?? 0,
    rates: samples,
  );
}

class LogEntry {
  LogEntry({
    DateTime? time,
    this.title = '',
    this.detail = '',
    this.profileId = '',
    this.name = '',
    this.error = false,
  }) : time = time ?? DateTime.now();
  final DateTime time;
  final String title, detail, profileId, name;
  final bool error;
}
