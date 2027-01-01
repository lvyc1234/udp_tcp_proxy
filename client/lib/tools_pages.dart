import 'dart:io' show Platform;

import 'package:material_ui/material_ui.dart';
import 'package:flutter/services.dart';

import 'model.dart';

void showLogEntry(BuildContext context, LogEntry entry) {
  final content =
      '${entry.time.toLocal().toString().split('.').first}   ${entry.error ? 'ERROR' : 'INFO'}\n'
      '${entry.name}\n\n${entry.title}\n${entry.detail}';
  showDialog<void>(
    context: context,
    builder: (context) => AlertDialog(
      title: const Text('日志详情'),
      scrollable: true,
      content: SelectableText(content),
      actions: [
        TextButton(onPressed: () => Navigator.pop(context), child: const Text('返回')),
        FilledButton(
          onPressed: () {
            copyWithFeedback(context, content, '记录');
            Navigator.pop(context);
          },
          child: const Text('复制记录'),
        ),
      ],
    ),
  );
}

Future<void> copyWithFeedback(BuildContext context, String text, String description) async {
  final messenger = ScaffoldMessenger.of(context);
  String message;
  try {
    await Clipboard.setData(ClipboardData(text: text));
    message = '$description已复制';
  } on PlatformException {
    message = '无法访问剪贴板，请检查系统权限。';
  } on MissingPluginException {
    message = '当前设备不支持复制。';
  }
  if (!messenger.mounted) return;
  messenger
    ..hideCurrentSnackBar()
    ..showSnackBar(SnackBar(content: Text(message), duration: const Duration(seconds: 2)));
}

extension on BuildContext {
  bool get desktop => MediaQuery.sizeOf(this).width >= 760;
  ColorScheme get colors => Theme.of(this).colorScheme;
  Color get muted =>
      colors.brightness == Brightness.dark ? const Color(0xffafbeda) : const Color(0xff647695);
  Color get rule =>
      colors.brightness == Brightness.dark ? const Color(0xff324362) : const Color(0xffe5ebf6);
  double get pageTop => desktop && Platform.isWindows ? 6 : 21;
  FontWeight get emphasis => desktop ? FontWeight.w500 : FontWeight.w600;
  double get inset => MediaQuery.sizeOf(this).width >= 1040
      ? 36
      : desktop
      ? 22
      : 16;
}

class _Title extends StatelessWidget {
  const _Title(this.label, {this.actions = const [], this.onBack});
  final String label;
  final List<Widget> actions;
  final VoidCallback? onBack;
  @override
  Widget build(BuildContext context) => Padding(
    padding: const EdgeInsets.only(bottom: 20),
    child: Row(
      children: [
        if (onBack != null) ...[
          IconButton(
            onPressed: onBack,
            icon: const Icon(Icons.arrow_back_rounded),
            tooltip: '返回',
            style: IconButton.styleFrom(backgroundColor: context.colors.surface),
          ),
          const SizedBox(width: 8),
        ],
        Expanded(
          child: Text(
            label,
            style: TextStyle(
              fontWeight: context.desktop ? FontWeight.w600 : FontWeight.bold,
              fontSize: context.desktop ? 25 : 23,
            ),
          ),
        ),
        ...actions,
      ],
    ),
  );
}

class _Choice<T> extends StatelessWidget {
  const _Choice(this.labels, this.selected, this.onSelected);
  final Map<T, String> labels;
  final T selected;
  final ValueChanged<T> onSelected;
  @override
  Widget build(BuildContext context) {
    final corners = BorderRadius.circular(10);
    return DecoratedBox(
      decoration: BoxDecoration(
        color: Theme.of(context).scaffoldBackgroundColor,
        borderRadius: BorderRadius.circular(14),
      ),
      child: Padding(
        padding: const EdgeInsets.all(4),
        child: Wrap(
          spacing: 2,
          runSpacing: 2,
          children: [
            for (final entry in labels.entries)
              Semantics(
                selected: entry.key == selected,
                button: true,
                child: Material(
                  elevation: entry.key == selected ? 2 : 0,
                  shadowColor: Colors.black26,
                  borderRadius: corners,
                  color: entry.key == selected ? context.colors.surface : Colors.transparent,
                  child: InkWell(
                    onTap: () => onSelected(entry.key),
                    borderRadius: corners,
                    child: Padding(
                      padding: EdgeInsets.symmetric(
                        horizontal: context.desktop ? 14 : 10,
                        vertical: 8,
                      ),
                      child: Text(
                        entry.value,
                        style: TextStyle(
                          fontSize: 13,
                          color: entry.key == selected ? context.colors.primary : context.muted,
                          fontWeight: entry.key == selected ? context.emphasis : FontWeight.w400,
                        ),
                      ),
                    ),
                  ),
                ),
              ),
          ],
        ),
      ),
    );
  }
}

class _Card extends StatelessWidget {
  const _Card(this.children);
  final List<Widget> children;
  @override
  Widget build(BuildContext context) => Material(
    borderRadius: BorderRadius.circular(20),
    clipBehavior: Clip.antiAlias,
    color: context.colors.surface,
    elevation: 2,
    shadowColor: const Color(0x20304984),
    child: Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        for (final (i, child) in children.indexed) ...[
          if (i > 0) Divider(height: 1, thickness: 1, color: context.rule),
          child,
        ],
      ],
    ),
  );
}

class LogsPage extends StatefulWidget {
  const LogsPage({
    super.key,
    required this.entries,
    required this.filterName,
    required this.onBack,
    required this.onClear,
  });
  final List<LogEntry> entries;
  final String? filterName;
  final VoidCallback? onBack;
  final ValueChanged<bool> onClear;
  @override
  State<LogsPage> createState() => _LogsPageState();
}

class _LogsPageState extends State<LogsPage> {
  bool _onlyErrors = false;

  @override
  void didUpdateWidget(LogsPage oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (oldWidget.filterName != widget.filterName) _onlyErrors = false;
  }

  void _showPolicy() {
    showDialog<void>(
      context: context,
      builder: (context) => AlertDialog(
        title: const Text('日志来源与保留方式'),
        scrollable: true,
        content: const Text(
          '这里显示客户端的配对、打洞、转发和断开事件。'
          '所有连接合计保留最近 300 条记录，只保存在内存中，退出客户端后清空。\n\n'
          '清空日志只影响当前筛选范围。选择“异常”后清空会保留正常记录，已保存的连接不受影响。',
        ),
        actions: [FilledButton(onPressed: () => Navigator.pop(context), child: const Text('知道了'))],
      ),
    );
  }

  @override
  Widget build(BuildContext context) {
    final entries = _onlyErrors
        ? widget.entries.where((log) => log.error).toList(growable: false)
        : widget.entries;
    final actionStyle = IconButton.styleFrom(backgroundColor: context.colors.surface);
    final pad = context.inset;
    return CustomScrollView(
      key: ValueKey((widget.filterName, _onlyErrors)),
      slivers: [
        SliverPadding(
          padding: EdgeInsets.fromLTRB(pad, context.pageTop, pad, 16),
          sliver: SliverToBoxAdapter(
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                _Title(
                  '运行日志',
                  onBack: widget.onBack,
                  actions: [
                    IconButton(
                      tooltip: '日志来源与保留方式',
                      onPressed: _showPolicy,
                      style: actionStyle,
                      icon: const Icon(Icons.description_outlined, size: 20),
                    ),
                    const SizedBox(width: 4),
                    IconButton(
                      tooltip:
                          '清空${widget.filterName != null ? '当前连接' : '所有连接'}的${_onlyErrors ? '异常' : '全部'}日志',
                      onPressed: entries.isEmpty ? null : () => widget.onClear(_onlyErrors),
                      style: actionStyle,
                      icon: const Icon(Icons.delete_outline, size: 21),
                    ),
                  ],
                ),
                Wrap(
                  alignment: WrapAlignment.spaceBetween,
                  crossAxisAlignment: WrapCrossAlignment.center,
                  spacing: 8,
                  runSpacing: 7,
                  children: [
                    Text(
                      '${widget.filterName ?? '所有连接'} · ${entries.length} 条记录',
                      style: TextStyle(color: context.muted, fontSize: 13),
                    ),
                    _Choice(
                      const {false: '全部', true: '异常'},
                      _onlyErrors,
                      (value) => setState(() => _onlyErrors = value),
                    ),
                  ],
                ),
              ],
            ),
          ),
        ),
        SliverPadding(
          padding: EdgeInsets.fromLTRB(pad, 0, pad, 24),
          sliver: entries.isEmpty
              ? SliverToBoxAdapter(child: _empty(context))
              : SliverList.builder(
                  itemCount: entries.length,
                  itemBuilder: (context, index) => _row(
                    context,
                    entries[index],
                    first: index == 0,
                    last: index == entries.length - 1,
                  ),
                ),
        ),
      ],
    );
  }

  Widget _empty(BuildContext context) => _Card([
    Padding(
      padding: const EdgeInsets.symmetric(horizontal: 22, vertical: 42),
      child: Column(
        children: [
          Icon(Icons.receipt_long_outlined, size: 36, color: context.colors.primary),
          const SizedBox(height: 15),
          Text(
            _onlyErrors ? '暂无异常记录' : '暂无运行日志',
            style: const TextStyle(fontSize: 17, fontWeight: FontWeight.w600),
          ),
          const SizedBox(height: 7),
          Text(
            _onlyErrors ? '可切换至“全部”查看其他记录。' : '配对、启动与断开操作会记录在这里。',
            textAlign: TextAlign.center,
            style: TextStyle(color: context.muted),
          ),
        ],
      ),
    ),
  ]);

  Widget _row(BuildContext context, LogEntry log, {required bool first, required bool last}) {
    const rounded = Radius.circular(20);
    final desktop = context.desktop;
    return Material(
      color: context.colors.surface,
      clipBehavior: Clip.antiAlias,
      borderRadius: BorderRadius.vertical(
        top: first ? rounded : Radius.zero,
        bottom: last ? rounded : Radius.zero,
      ),
      child: InkWell(
        onTap: () => showLogEntry(context, log),
        child: Column(
          children: [
            Padding(
              padding: EdgeInsets.symmetric(
                horizontal: desktop ? 22 : 13,
                vertical: desktop ? 19 : 15,
              ),
              child: Row(
                children: [
                  Text(
                    log.time.toLocal().toString().substring(11, 19),
                    style: TextStyle(
                      color: context.muted,
                      fontSize: desktop ? 13 : 12,
                      fontFeatures: const [FontFeature.tabularFigures()],
                    ),
                  ),
                  const SizedBox(width: 12),
                  Expanded(
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.start,
                      children: [
                        Text(
                          log.title,
                          maxLines: 2,
                          overflow: TextOverflow.ellipsis,
                          style: TextStyle(
                            fontSize: 15,
                            fontWeight: context.emphasis,
                            color: log.error ? context.colors.error : context.colors.onSurface,
                          ),
                        ),
                        const SizedBox(height: 4),
                        Text(
                          log.name.isEmpty ? appName : log.name,
                          maxLines: 1,
                          overflow: TextOverflow.ellipsis,
                          style: TextStyle(fontSize: 13, color: context.muted),
                        ),
                      ],
                    ),
                  ),
                  Icon(Icons.chevron_right_rounded, size: 20, color: context.muted),
                ],
              ),
            ),
            if (!last) Divider(height: 1, thickness: 1, color: context.rule),
          ],
        ),
      ),
    );
  }
}

class SettingsPage extends StatelessWidget {
  const SettingsPage({
    super.key,
    required this.mode,
    required this.v6,
    required this.secure,
    required this.onMode,
    required this.onNetwork,
    required this.onSecure,
    required this.onImport,
    required this.onTest,
    required this.onGuide,
    required this.onAbout,
  });
  final ThemeMode mode;
  final bool v6, secure;
  final ValueChanged<ThemeMode> onMode;
  final ValueChanged<bool> onNetwork, onSecure;
  final VoidCallback onImport, onTest, onGuide, onAbout;

  @override
  Widget build(BuildContext context) => ListView(
    padding: EdgeInsets.fromLTRB(context.inset, context.pageTop, context.inset, 26),
    children: [
      const _Title('设置'),
      _group(context, '外观', [
        _item(
          context,
          Icons.wb_sunny_outlined,
          '主题',
          control: _Choice(
            const {ThemeMode.light: '浅色', ThemeMode.dark: '深色', ThemeMode.system: '跟随系统'},
            mode,
            onMode,
          ),
        ),
      ]),
      _group(context, '新建连接的默认选项', [
        _item(
          context,
          Icons.link_rounded,
          '网络',
          detail: '已有连接保持原设置',
          control: _Choice(const {false: 'IPv4', true: 'IPv6'}, v6, onNetwork),
        ),
        _item(
          context,
          Icons.verified_user_outlined,
          '数据加密',
          detail: '仅影响新建连接',
          control: Semantics(
            label: '默认数据加密',
            child: Switch(value: secure, onChanged: onSecure),
          ),
        ),
      ]),
      if (!context.desktop)
        _group(context, '工具', [
          _item(context, Icons.input_rounded, '导入配置', onTap: onImport),
          _item(context, Icons.science_outlined, '本机自测', onTap: onTest),
        ]),
      _group(context, '帮助', [
        _item(context, Icons.info_outline, '如何配对', onTap: onGuide, detail: '查看访问端和服务端的操作步骤'),
        _item(context, Icons.layers_outlined, '关于 $appName', onTap: onAbout),
      ]),
    ],
  );

  Widget _group(BuildContext context, String title, List<Widget> children) => Padding(
    padding: const EdgeInsets.only(bottom: 20),
    child: Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Padding(
          padding: const EdgeInsets.only(left: 4, bottom: 10),
          child: Text(
            title,
            style: TextStyle(color: context.muted, fontWeight: context.emphasis, fontSize: 14),
          ),
        ),
        _Card(children),
      ],
    ),
  );

  Widget _item(
    BuildContext context,
    IconData icon,
    String title, {
    String? detail,
    Widget? control,
    VoidCallback? onTap,
  }) {
    final heading = Row(
      children: [
        Icon(icon, color: context.colors.primary, size: 21),
        const SizedBox(width: 13),
        Flexible(
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              Text(title, style: TextStyle(fontSize: 15, fontWeight: context.emphasis)),
              if (detail != null) ...[
                const SizedBox(height: 4),
                Text(detail, style: TextStyle(color: context.muted, fontSize: 13)),
              ],
            ],
          ),
        ),
      ],
    );
    final trailing = control ?? Icon(Icons.chevron_right_rounded, size: 20, color: context.muted);
    return InkWell(
      onTap: onTap,
      child: Padding(
        padding: EdgeInsets.symmetric(
          horizontal: context.desktop ? 22 : 16,
          vertical: context.desktop ? 19 : 13,
        ),
        child: LayoutBuilder(
          builder: (context, box) {
            final scale = MediaQuery.textScalerOf(context).scale(14) / 14;
            if (control != null && box.maxWidth < 280 * scale) {
              return Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [heading, const SizedBox(height: 11), trailing],
              );
            }
            return Row(
              children: [
                Expanded(child: heading),
                const SizedBox(width: 8),
                trailing,
              ],
            );
          },
        ),
      ),
    );
  }
}
