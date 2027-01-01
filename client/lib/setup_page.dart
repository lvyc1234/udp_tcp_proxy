import 'dart:io';

import 'package:flutter/foundation.dart' show listEquals;
import 'package:material_ui/material_ui.dart';
import 'package:flutter/services.dart';

import 'art.dart';
import 'model.dart';

part 'setup_draft.dart';
part 'setup_fields.dart';
part 'setup_layout.dart';
part 'setup_network.dart';
part 'setup_pairing.dart';
part 'setup_sheet.dart';

class SetupPage extends StatefulWidget {
  const SetupPage({
    super.key,
    required this.initial,
    this.unsaved = false,
    required this.network,
    required this.refreshNetwork,
    required this.duplicate,
    required this.onSave,
    required this.onCancel,
  });
  final Profile initial;
  final bool unsaved;
  final NetworkSnapshot network;
  final Future<NetworkSnapshot> Function() refreshNetwork;
  final bool Function(Profile) duplicate;
  final Future<void> Function(Profile, bool) onSave;
  final VoidCallback onCancel;

  @override
  State<SetupPage> createState() => SetupPageState();
}

class SetupPageState extends State<SetupPage> {
  late final _Draft _draft = _Draft(widget.initial);
  late final List<Object> _original;
  late NetworkSnapshot network = widget.network;
  late final _sheetNetwork = ValueNotifier<NetworkSnapshot>(network);
  bool saving = false, refreshing = false, leaving = false;

  @override
  void initState() {
    super.initState();
    _original = _draft.snapshot;
  }

  @override
  void didUpdateWidget(SetupPage oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (widget.network != oldWidget.network) {
      _updateNetwork(widget.network);
      // The workspace already refreshed on resume. Deliver that snapshot to
      // the separate modal route after its sibling finishes building.
      WidgetsBinding.instance.addPostFrameCallback((_) {
        if (mounted) _sheetNetwork.value = network;
      });
    }
  }

  void _updateNetwork(NetworkSnapshot snapshot) {
    network = snapshot;
    if (_draft.issue?.field == _Field.ipv4 || _draft.issue?.field == _Field.nic6) {
      _draft.issue = _draft.validate(_Section.network, network);
    }
  }

  @override
  void dispose() {
    _sheetNetwork.dispose();
    _draft.dispose();
    super.dispose();
  }

  void _message(String text) {
    ScaffoldMessenger.of(context)
      ..hideCurrentSnackBar()
      ..showSnackBar(SnackBar(content: Text(text)));
  }

  Future<void> _refresh() async {
    if (!mounted || refreshing) return;
    setState(() => refreshing = true);
    try {
      final result = await widget.refreshNetwork();
      if (!mounted) return;
      setState(() => _updateNetwork(result));
      _sheetNetwork.value = result;
    } catch (_) {
      if (mounted) _message('未能刷新网卡，请检查网络连接后重试');
    } finally {
      if (mounted) setState(() => refreshing = false);
    }
  }

  Future<void> _sheet(_Section section, [_Issue? failure]) async {
    FocusScope.of(context).unfocus();
    await showModalBottomSheet<void>(
      context: context,
      isScrollControlled: true,
      useSafeArea: true,
      backgroundColor: _surface(context),
      shape: const RoundedRectangleBorder(
        borderRadius: BorderRadius.vertical(top: Radius.circular(24)),
      ),
      clipBehavior: Clip.antiAlias,
      builder: (context) => ValueListenableBuilder<NetworkSnapshot>(
        valueListenable: _sheetNetwork,
        builder: (context, snapshot, _) => _EditSheet(
          original: _draft,
          section: section,
          network: snapshot,
          refresh: _refresh,
          initialError: failure,
        ),
      ),
    );
  }

  Future<bool> canLeave() async {
    if (!mounted || saving || leaving) return false;
    leaving = true;
    try {
      if (!widget.unsaved && listEquals(_draft.snapshot, _original)) {
        return true;
      }
      return await _discard(context) && mounted;
    } finally {
      leaving = false;
    }
  }

  Future<void> _cancel() async {
    if (await canLeave() && mounted) widget.onCancel();
  }

  Future<void> _save(bool connect) async {
    if (saving || leaving) return;
    final desktop = MediaQuery.sizeOf(context).width >= 760;
    for (final section in _Section.values) {
      final issue = _draft.validate(section, network);
      if (issue == null) continue;
      if (desktop || section == _Section.local) {
        _draft.reveal(issue);
      } else {
        await _sheet(section, issue);
      }
      return;
    }
    final p = _draft.profile;
    if (widget.duplicate(p)) {
      _draft.reveal((field: _Field.name, message: '已有同名连接，请换一个名称'));
      return;
    }
    final error = p.validate();
    if (error != null) {
      _message(error);
      return;
    }
    if (!mounted) return;
    FocusScope.of(context).unfocus();
    setState(() => saving = true);
    try {
      await widget.onSave(p, connect);
    } catch (_) {
      if (mounted) _message('未能提交连接设置，请重试');
    } finally {
      if (mounted) setState(() => saving = false);
    }
  }

  @override
  Widget build(BuildContext context) {
    final desktop = MediaQuery.sizeOf(context).width >= 760;
    return PopScope(
      canPop: false,
      onPopInvokedWithResult: (didPop, _) {
        if (!didPop) _cancel();
      },
      child: CallbackShortcuts(
        bindings: {const SingleActivator(LogicalKeyboardKey.escape): _cancel},
        child: LayoutBuilder(
          builder: (context, size) {
            final wider =
                desktop && size.maxWidth >= 720 && MediaQuery.textScalerOf(context).scale(14) <= 17;
            final short = size.maxHeight < (desktop ? 830 : 750);
            final padding = desktop && size.maxWidth >= 850
                ? 32.0
                : size.maxWidth < 360
                ? 14.0
                : 20.0;
            final panelWidth = (size.maxWidth - 2 * padding - (wider ? 18 : 0)) / (wider ? 2 : 1);
            final title = widget.initial.id.isEmpty ? '新建连接' : '编辑连接';
            final save = TextButton(
              key: const ValueKey('setup.save'),
              onPressed: saving ? null : () => _save(false),
              style: TextButton.styleFrom(
                minimumSize: Size(desktop ? 104 : 64, 44),
                padding: const EdgeInsets.symmetric(horizontal: 6),
                foregroundColor: desktop ? _ink(context) : _accent(context),
                backgroundColor: desktop ? _surface(context) : null,
                shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(12)),
              ),
              child: const Text('仅保存', style: TextStyle(fontWeight: FontWeight.w600)),
            );
            return ListenableBuilder(
              listenable: _draft,
              builder: (context, _) {
                final body = desktop
                    ? _DesktopEditor(
                        _draft,
                        network,
                        refreshing ? null : _refresh,
                        dual: wider,
                        compact: size.maxHeight < 740 || panelWidth < 410,
                        stack: panelWidth < 380,
                      )
                    : _MobileEditor(_draft, network, _sheet, short: short);
                final next = FilledButton(
                  key: const ValueKey('setup.next'),
                  onPressed: saving ? null : () => _save(true),
                  style: FilledButton.styleFrom(
                    minimumSize: Size(desktop ? 108 : 0, desktop ? 44 : 52),
                    padding: const EdgeInsets.symmetric(horizontal: 18),
                    shape: RoundedRectangleBorder(
                      borderRadius: BorderRadius.circular(desktop ? 12 : 16),
                    ),
                  ),
                  child: Row(
                    mainAxisSize: MainAxisSize.min,
                    children: [
                      Text(
                        '下一步',
                        style: TextStyle(fontWeight: FontWeight.w600, fontSize: desktop ? 15 : 17),
                      ),
                      const SizedBox(width: 9),
                      const Icon(Icons.arrow_forward_rounded, size: 20),
                    ],
                  ),
                );
                final back = IconButton.filled(
                  key: const ValueKey('setup.back'),
                  tooltip: '返回',
                  onPressed: saving ? null : _cancel,
                  style: IconButton.styleFrom(
                    backgroundColor: _surface(context),
                    foregroundColor: _ink(context),
                  ),
                  icon: Icon(desktop ? Icons.arrow_back_rounded : Icons.chevron_left_rounded),
                );
                return Column(
                  children: [
                    Padding(
                      padding: EdgeInsets.fromLTRB(
                        padding,
                        desktop && !short ? 20 : 8,
                        padding,
                        desktop && !short ? 14 : 9,
                      ),
                      child: desktop
                          ? Row(
                              children: [
                                back,
                                const SizedBox(width: 12),
                                Expanded(
                                  child: Text(
                                    title,
                                    style: TextStyle(
                                      fontSize: 25,
                                      fontWeight: FontWeight.w700,
                                      color: _ink(context),
                                    ),
                                  ),
                                ),
                                if (size.maxWidth >= 640 &&
                                    MediaQuery.textScalerOf(context).scale(14) < 19)
                                  const _Progress(),
                              ],
                            )
                          : Row(
                              children: [
                                SizedBox(
                                  width: 68,
                                  child: Align(alignment: Alignment.centerLeft, child: back),
                                ),
                                Expanded(
                                  child: Text(
                                    title,
                                    style: TextStyle(
                                      fontSize: 18,
                                      fontWeight: FontWeight.w700,
                                      color: _ink(context),
                                    ),
                                    textAlign: TextAlign.center,
                                  ),
                                ),
                                SizedBox(width: 68, child: save),
                              ],
                            ),
                    ),
                    Expanded(
                      child: SingleChildScrollView(
                        padding: EdgeInsets.symmetric(horizontal: padding, vertical: 5),
                        keyboardDismissBehavior: ScrollViewKeyboardDismissBehavior.onDrag,
                        child: body,
                      ),
                    ),
                    Padding(
                      padding: EdgeInsets.fromLTRB(
                        padding,
                        short ? 7 : 13,
                        padding,
                        short ? 9 : 19,
                      ),
                      child: desktop
                          ? Row(
                              children: [
                                Expanded(
                                  child: _draft.value.secure
                                      ? const SizedBox.shrink()
                                      : _caption(context, '数据加密已关闭，UDP 数据将以明文转发。'),
                                ),
                                const SizedBox(width: 12),
                                save,
                                const SizedBox(width: 11),
                                next,
                              ],
                            )
                          : SizedBox(width: double.infinity, child: next),
                    ),
                  ],
                );
              },
            );
          },
        ),
      ),
    );
  }
}

class _Progress extends StatelessWidget {
  const _Progress();
  @override
  Widget build(BuildContext context) {
    final accent = _accent(context), muted = _muted(context);
    return Row(
      children: [
        CircleAvatar(
          backgroundColor: accent,
          radius: 11,
          child: Text(
            '1',
            style: TextStyle(
              color: Theme.of(context).colorScheme.onPrimary,
              fontSize: 13,
              fontWeight: FontWeight.w700,
            ),
          ),
        ),
        const SizedBox(width: 6),
        Text(
          '连接设置',
          style: TextStyle(color: accent, fontWeight: FontWeight.w600, fontSize: 14),
        ),
        Container(
          margin: const EdgeInsets.symmetric(horizontal: 12),
          width: 28,
          height: 1,
          color: _line(context),
        ),
        Text('② 交换配对信息', style: TextStyle(color: muted, fontSize: 14)),
      ],
    );
  }
}

Future<bool> _discard(BuildContext context) async =>
    await showDialog<bool>(
      context: context,
      builder: (context) => AlertDialog(
        title: const Text('放弃本次修改？'),
        content: const Text('尚未保存的输入将丢失，已保存的配置不受影响。'),
        actions: [
          TextButton(onPressed: () => Navigator.pop(context, false), child: const Text('继续编辑')),
          TextButton(
            onPressed: () => Navigator.pop(context, true),
            style: TextButton.styleFrom(foregroundColor: Theme.of(context).colorScheme.error),
            child: const Text('放弃修改'),
          ),
        ],
      ),
    ) ??
    false;
