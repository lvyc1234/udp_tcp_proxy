part of 'setup_page.dart';

const _lanHint = '仅在两台设备可互通的局域网内使用。';

String _summary(_Draft draft, NetworkSnapshot network) {
  final p = draft.value;
  if (!p.v6) {
    if (p.ipv4.isEmpty) {
      if (p.lan) return '局域网 · 系统默认';
      final nic = network.defaultV4;
      return nic == null ? '系统默认' : '系统默认 · ${nic.name}';
    }
    for (final nic in network.v4) {
      if (nic.ip == p.ipv4) return p.lan ? '局域网 · ${nic.name}' : '网卡 · ${nic.name}';
    }
    return '网卡不可用';
  }
  if (p.v6Mode == 'api') return 'HTTP 查询';
  if (p.v6Mode == 'manual') return '手动填写';
  for (final nic in network.v6) {
    if (nic.ip == draft.nic6) return 'IPv6 · ${nic.name}';
  }
  return draft.nic6 == '::1' ? '本机回环' : '选择 IPv6 地址';
}

class _Network extends StatelessWidget {
  const _Network(this.draft, this.network, this.refresh, {this.sheet = false, this.stack = false});
  final _Draft draft;
  final NetworkSnapshot network;
  final VoidCallback? refresh;
  final bool sheet, stack;

  Widget _adapters(BuildContext context) {
    final p = draft.value;
    final v6 = p.v6;
    final field = v6 ? _Field.nic6 : _Field.ipv4;
    final selected = v6 ? (p.v6Mode == 'nic' ? draft.nic6 : p.v6Mode) : p.ipv4;
    final def = network.defaultV4;
    final entries = <String, String>{
      if (!v6) '': def == null ? '系统默认' : '系统默认 · ${def.name}',
      if (v6 && selected.isEmpty) '': '请选择本机 IPv6 地址',
      for (final a in (v6 ? network.v6 : network.v4)) a.ip: '${a.name} · ${a.ip}',
      if (v6) ...{'::1': '本机回环 · ::1', 'manual': '手动填写', 'api': 'HTTP 查询'},
    };
    entries.putIfAbsent(selected, () => '不可用 · $selected');
    final error = draft.issue?.field == field ? draft.issue!.message : null;
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        _Label(
          v6 ? 'IPv6 地址来源' : 'IPv4 网卡',
          action: IconButton(
            tooltip: '刷新本机网卡',
            onPressed: refresh,
            icon: const Icon(Icons.refresh_rounded, size: 17),
            color: _muted(context),
            padding: EdgeInsets.zero,
            constraints: const BoxConstraints.tightFor(width: 30, height: 22),
            style: IconButton.styleFrom(tapTargetSize: MaterialTapTargetSize.shrinkWrap),
          ),
        ),
        const SizedBox(height: 5),
        InputDecorator(
          decoration: _inputDecoration(context, '', error),
          child: DropdownButtonHideUnderline(
            child: DropdownButton<String>(
              key: ValueKey('setup.${field.name}'),
              focusNode: draft.focus[field],
              value: selected,
              isDense: true,
              isExpanded: true,
              itemHeight: null,
              icon: const Icon(Icons.keyboard_arrow_down_rounded, size: 19),
              style: Theme.of(context).textTheme.bodyMedium
                  ?.copyWith(fontSize: 14, color: _ink(context), height: 1.3),
              borderRadius: BorderRadius.circular(13),
              dropdownColor: _surface(context),
              menuMaxHeight: 340,
              items: [
                for (final entry in entries.entries)
                  DropdownMenuItem<String>(
                    value: entry.key,
                    enabled: !(v6 && entry.key.isEmpty),
                    child: Padding(
                      padding: const EdgeInsets.symmetric(vertical: 10),
                      child: Text(entry.value),
                    ),
                  ),
              ],
              selectedItemBuilder: (context) => [
                for (final entry in entries.entries)
                  Align(
                    alignment: Alignment.centerLeft,
                    child: Text(entry.value, maxLines: 1, overflow: TextOverflow.ellipsis),
                  ),
              ],
              onChanged: (key) {
                if (key == null || key == selected) return;
                draft.change(() {
                  if (!v6) {
                    p.ipv4 = key;
                  } else if (key == 'manual' || key == 'api') {
                    p.v6Mode = key;
                  } else {
                    p.v6Mode = 'nic';
                    draft.nic6 = key;
                  }
                });
              },
            ),
          ),
        ),
        if (sheet && !v6) ...[
          const SizedBox(height: 5),
          _caption(context, p.lan ? _lanHint : '用于 STUN 探测和打洞。默认跟随系统路由。'),
        ],
      ],
    );
  }

  Widget _mode() {
    final p = draft.value;
    return _Choice('公网打洞', '局域网直连', p.lan, (lan) {
      if (lan) draft.focus[_Field.stun]?.unfocus();
      draft.change(() => p.lan = lan);
    }, wide: sheet || stack);
  }

  Widget _desktopHeading() {
    if (draft.value.v6 || stack) {
      return _Heading('网络设置', icon: Icons.language_rounded, trailing: _Protocol(draft));
    }
    return Row(
      children: [
        const SizedBox(width: 104, child: _Heading('网络设置', icon: Icons.language_rounded)),
        Expanded(
          child: FittedBox(
            fit: BoxFit.scaleDown,
            alignment: Alignment.centerRight,
            child: Row(
              mainAxisSize: MainAxisSize.min,
              children: [_Protocol(draft), const SizedBox(width: 10), _mode()],
            ),
          ),
        ),
      ],
    );
  }

  Widget? _addressDetails() {
    final p = draft.value;
    if (!p.v6) {
      if (p.lan) return sheet ? null : const _Hint(_lanHint);
      return _Input(
        draft,
        _Field.stun,
        'STUN 服务器',
        fontSize: sheet ? null : 13,
        hint: '主机名:端口',
        help: sheet ? '用于探测 IPv4 映射地址。' : '',
      );
    }
    return p.v6Mode == 'api'
        ? _Input(
            draft,
            _Field.api,
            'IPv6 查询接口',
            hint: 'http://…',
            help: sheet ? '接口需以纯文本返回本机公网 IPv6 地址。' : '',
          )
        : p.v6Mode == 'manual'
        ? _Input(
            draft,
            _Field.ipv6,
            '本机 IPv6 地址',
            hint: '本机地址或 ::1',
            help: sheet ? '可带方括号，请使用本机已配置的地址。' : '',
          )
        : null;
  }

  @override
  Widget build(BuildContext context) {
    final p = draft.value;
    final nic = _adapters(context);
    final details = _addressDetails();
    final expandStun = !sheet && !p.v6 && !p.lan;
    final portLabel = !p.v6 && p.lan ? '直连端口' : '打洞端口';
    final hole = _Input(
      draft,
      _Field.hole,
      sheet ? '本机$portLabel' : portLabel,
      note: sheet ? '' : '0 自动分配',
      help: sheet ? '填 0 自动分配' : '',
    );
    final idle = _Input(
      draft,
      _Field.idle,
      sheet ? '空闲超时（毫秒）' : '空闲超时',
      note: sheet ? '' : '毫秒',
      help: sheet ? '默认 60000 毫秒' : '',
    );
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        if (!sheet) ...[_desktopHeading(), const SizedBox(height: 10)],
        if (!p.v6 && (sheet || stack)) ...[_mode(), SizedBox(height: sheet ? 13 : 8)],
        if (details == null)
          nic
        else
          _Split(
            nic,
            details,
            stack: sheet || stack,
            firstFlex: expandStun ? 43 : 1,
            secondFlex: expandStun ? 57 : 1,
          ),
        const SizedBox(height: 13),
        if (p.server)
          hole
        else
          _Split(hole, idle, stack: MediaQuery.textScalerOf(context).scale(14) > 18),
        if (sheet && !p.server) ...[
          const SizedBox(height: 15),
          const _Hint('同时只接收一个来源的请求。双向流量都会刷新计时，超时后仅释放客户端映射，连接仍然保留。'),
        ],
      ],
    );
  }
}

class _Protocol extends StatelessWidget {
  const _Protocol(this.draft);
  final _Draft draft;
  @override
  Widget build(BuildContext context) =>
      _Choice('IPv4', 'IPv6', draft.value.v6, (v6) => draft.change(() => draft.value.v6 = v6));
}
