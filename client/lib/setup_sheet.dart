part of 'setup_page.dart';

class _EditSheet extends StatefulWidget {
  const _EditSheet({
    required this.original,
    required this.section,
    required this.network,
    required this.refresh,
    required this.initialError,
  });
  final _Draft original;
  final _Section section;
  final NetworkSnapshot network;
  final Future<void> Function() refresh;
  final _Issue? initialError;

  @override
  State<_EditSheet> createState() => _EditSheetState();
}

class _EditSheetState extends State<_EditSheet> {
  late final _Draft draft = widget.original.fork();
  NetworkSnapshot get network => widget.network;
  bool refreshing = false;
  bool get forNetwork => widget.section == _Section.network;

  @override
  void initState() {
    super.initState();
    final error = widget.initialError;
    if (error != null) draft.reveal(error);
  }

  @override
  void didUpdateWidget(_EditSheet oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (!forNetwork || widget.network == oldWidget.network) return;
    if (draft.issue?.field == _Field.ipv4 || draft.issue?.field == _Field.nic6) {
      draft.issue = draft.validate(_Section.network, network);
    }
  }

  @override
  void dispose() {
    draft.dispose();
    super.dispose();
  }

  Future<void> _refresh() async {
    if (!mounted || refreshing) return;
    setState(() => refreshing = true);
    try {
      await widget.refresh();
    } finally {
      if (mounted) setState(() => refreshing = false);
    }
  }

  void _apply() {
    final error = draft.validate(widget.section, network);
    if (error != null) {
      draft.reveal(error);
      return;
    }
    widget.original.apply(draft);
    Navigator.pop(context);
  }

  @override
  Widget build(BuildContext context) {
    return Padding(
      padding: EdgeInsets.only(bottom: MediaQuery.viewInsetsOf(context).bottom),
      child: SafeArea(
        top: false,
        child: Column(
          mainAxisSize: MainAxisSize.min,
          children: [
            Padding(
              padding: const EdgeInsets.fromLTRB(17, 10, 12, 7),
              child: _Heading(
                forNetwork ? '网络参数' : '配对与密钥',
                trailing: IconButton(
                  tooltip: '关闭',
                  style: IconButton.styleFrom(backgroundColor: _fill(context)),
                  onPressed: () => Navigator.pop(context),
                  icon: const Icon(Icons.close_rounded, size: 20),
                ),
              ),
            ),
            Divider(height: 1, color: _line(context)),
            Flexible(
              child: SingleChildScrollView(
                keyboardDismissBehavior: ScrollViewKeyboardDismissBehavior.onDrag,
                padding: const EdgeInsets.symmetric(horizontal: 17, vertical: 18),
                child: ListenableBuilder(
                  listenable: draft,
                  builder: (context, _) => forNetwork
                      ? _Network(draft, network, refreshing ? null : _refresh, sheet: true)
                      : _Pairing(draft, sheet: true),
                ),
              ),
            ),
            Divider(height: 1, color: _line(context)),
            Padding(
              padding: const EdgeInsets.fromLTRB(17, 12, 17, 14),
              child: Row(
                children: [
                  Expanded(
                    child: OutlinedButton(
                      onPressed: () => Navigator.pop(context),
                      style: OutlinedButton.styleFrom(
                        minimumSize: const Size(0, 48),
                        foregroundColor: _ink(context),
                        side: BorderSide(color: _line(context)),
                        shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(13)),
                      ),
                      child: const Text('取消'),
                    ),
                  ),
                  const SizedBox(width: 11),
                  Expanded(
                    child: FilledButton(
                      onPressed: refreshing ? null : _apply,
                      style: FilledButton.styleFrom(
                        minimumSize: const Size(0, 48),
                        padding: const EdgeInsets.symmetric(horizontal: 6),
                        shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(13)),
                      ),
                      child: const Text('应用设置', style: TextStyle(fontWeight: FontWeight.w600)),
                    ),
                  ),
                ],
              ),
            ),
          ],
        ),
      ),
    );
  }
}
