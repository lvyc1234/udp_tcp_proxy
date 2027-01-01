part of 'setup_page.dart';

enum _Section { local, network, pairing }

enum _Field { name, ip, port, ipv4, stun, nic6, ipv6, api, hole, idle, pass, mine, theirs }

typedef _Issue = ({_Field field, String message});

/// Keep partially typed numbers and inactive protocol fields across layout changes.
class _Draft extends ChangeNotifier {
  _Draft(Profile source) : value = source.copy(), customPort = source.id.isNotEmpty {
    final initial = {
      _Field.name: value.name,
      _Field.ip: value.ip,
      _Field.port: source.port.toString(),
      _Field.stun: value.stun,
      _Field.ipv6: value.v6Mode == 'manual' ? value.ipv6 : '',
      _Field.api: value.api,
      _Field.hole: source.hole.toString(),
      _Field.idle: source.idle.toString(),
      _Field.pass: value.pass,
      _Field.mine: value.mine,
      _Field.theirs: value.theirs,
    };
    for (final entry in initial.entries) {
      text[entry.key] = TextEditingController(text: entry.value);
    }
    if (value.v6Mode == 'nic') nic6 = value.ipv6;
  }

  final Profile value;
  final text = <_Field, TextEditingController>{};
  final focus = {for (final field in _Field.values) field: FocusNode()};
  bool customPort;
  String nic6 = '';
  _Issue? issue;

  // Sheet edits must remain isolated until the user applies them.
  _Draft fork() {
    final copy = _Draft(value);
    copy._copyControls(this);
    return copy;
  }

  void _copyControls(_Draft source) {
    value
      ..manual = source.value.manual
      ..secure = source.value.secure
      ..lan = source.value.lan
      ..v6Mode = source.value.v6Mode
      ..ipv4 = source.value.ipv4;
    nic6 = source.nic6;
    for (final entry in text.entries) {
      final next = source.text[entry.key]!.text;
      if (entry.value.text != next) entry.value.text = next;
    }
  }

  void apply(_Draft source) => change(() => _copyControls(source));

  List<Object> get snapshot => [
    value.server,
    value.v6,
    value.lan,
    value.ipv4,
    value.v6Mode,
    nic6,
    value.manual,
    value.secure,
    for (final c in text.values) c.text,
  ];

  void change(VoidCallback action) {
    action();
    issue = null;
    notifyListeners();
  }

  void edit(_Field field) {
    if (field == _Field.port) customPort = true;
    if (issue?.field == field) change(() {});
  }

  void setRole(bool server) {
    if (server == value.server) return;
    change(() {
      final port = text[_Field.port]!;
      if (!customPort && port.text == (value.server ? '8081' : '4567')) {
        port.text = server ? '8081' : '4567';
      }
      value.server = server;
    });
  }

  String _read(_Field field) => text[field]!.text.trim();

  // Pasting "-1" or "80.8" should produce an error, not a different port.
  int? _decimal(_Field field) {
    final raw = _read(field);
    return RegExp(r'^[0-9]+$').hasMatch(raw) ? int.tryParse(raw, radix: 10) : null;
  }

  Profile get profile => value.copy()
    ..name = _read(_Field.name)
    ..ip = _read(_Field.ip)
    ..port = _decimal(_Field.port) ?? -1
    ..stun = _read(_Field.stun)
    ..ipv6 = value.v6Mode == 'nic'
        ? nic6
        : _read(_Field.ipv6).replaceFirstMapped(RegExp(r'^\[([^\]]+)\]$'), (m) => m[1]!)
    ..api = _read(_Field.api)
    ..hole = _decimal(_Field.hole) ?? -1
    ..idle = _decimal(_Field.idle) ?? (value.server ? 60000 : -1)
    ..pass = _read(_Field.pass)
    ..mine = _read(_Field.mine)
    ..theirs = _read(_Field.theirs);

  void reveal(_Issue failure) {
    issue = failure;
    notifyListeners();
    WidgetsBinding.instance.addPostFrameCallback((_) {
      final node = focus[failure.field];
      final context = node?.context;
      if (context == null || !context.mounted) return;
      node!.requestFocus();
      Scrollable.ensureVisible(context, alignment: .4, duration: const Duration(milliseconds: 180));
    });
  }

  _Issue? validate(_Section section, NetworkSnapshot network) {
    final p = profile;
    switch (section) {
      case _Section.local:
        if (InternetAddress.tryParse(p.ip) == null) {
          return (field: _Field.ip, message: '请输入本机 IPv4 或 IPv6 地址');
        }
        if (p.port < 1 || p.port > 65535) {
          return (field: _Field.port, message: '端口范围为 1 到 65535');
        }
      case _Section.network:
        if (!p.v6) {
          if (p.ipv4.isNotEmpty && !network.v4.any((a) => a.ip == p.ipv4)) {
            return (field: _Field.ipv4, message: '指定网卡不可用，请刷新或重新选择');
          }
          if (!p.lan) {
            final stun = RegExp(r'^([^:/\s]+):([0-9]{1,5})$').firstMatch(p.stun);
            final port = int.tryParse(stun?.group(2) ?? '') ?? 0;
            if (port < 1 || port > 65535) {
              return (field: _Field.stun, message: '请输入主机名或 IPv4 地址及端口，例如 stun.example.org:3478');
            }
          }
        } else if (p.v6Mode == 'api') {
          final uri = Uri.tryParse(p.api);
          if (uri == null || uri.scheme != 'http' || uri.host.isEmpty || uri.userInfo.isNotEmpty) {
            return (field: _Field.api, message: '请输入有效的 HTTP 地址');
          }
        } else if (p.v6Mode == 'nic') {
          if (nic6 != '::1' && !network.v6.any((a) => a.ip == nic6)) {
            return (field: _Field.nic6, message: '请重新选择可用的本机 IPv6 地址');
          }
        } else {
          final ip = InternetAddress.tryParse(p.ipv6);
          if (ip == null || ip.type != InternetAddressType.IPv6 || ip == InternetAddress.anyIPv6) {
            return (field: _Field.ipv6, message: '请输入有效的本机 IPv6 地址');
          }
        }
        if (p.hole < 0 || p.hole > 65535) {
          return (
            field: _Field.hole,
            message: !p.v6 && p.lan ? '直连端口范围为 0 到 65535' : '打洞端口范围为 0 到 65535',
          );
        }
        if (!p.server && (p.idle < 1 || p.idle > 2147483647)) {
          return (field: _Field.idle, message: '请输入 1 到 2147483647 之间的毫秒数');
        }
      case _Section.pairing:
        if (!p.manual && (p.pass.isEmpty || p.pass == 'not')) {
          return (field: _Field.pass, message: p.pass == 'not' ? '如需免口令，请选择手动配对' : '请填写双方约定的配对口令');
        }
        if (p.secure && (p.mine.isEmpty || p.theirs.isEmpty)) {
          return (field: p.mine.isEmpty ? _Field.mine : _Field.theirs, message: '开启加密时须填写两项种子');
        }
    }
    return null;
  }

  @override
  void dispose() {
    for (final c in text.values) {
      c.dispose();
    }
    for (final node in focus.values) {
      node.dispose();
    }
    super.dispose();
  }
}
