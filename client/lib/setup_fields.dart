part of 'setup_page.dart';

Color _ink(BuildContext context) => Theme.of(context).colorScheme.onSurface;
Color _muted(BuildContext context) => Theme.of(context).colorScheme.onSurfaceVariant;
Color _accent(BuildContext context) => Theme.of(context).colorScheme.primary;
Color _surface(BuildContext context) => Theme.of(context).colorScheme.surface;
bool _dark(BuildContext context) => Theme.of(context).brightness == Brightness.dark;
Color _fill(BuildContext context) => _dark(context)
    ? Color.alphaBlend(Colors.white.withValues(alpha: .055), _surface(context))
    : const Color(0xfff5f7fc);
Color _line(BuildContext context) => _dark(context) ? Colors.white12 : const Color(0xffe4eafa);

class _Panel extends StatelessWidget {
  const _Panel(this.child, {this.padding = const EdgeInsets.all(20)});
  final Widget child;
  final EdgeInsets padding;
  @override
  Widget build(BuildContext context) => DecoratedBox(
    decoration: BoxDecoration(
      color: _surface(context),
      borderRadius: BorderRadius.circular(20),
      boxShadow: const [BoxShadow(color: Color(0x09314a86), offset: Offset(0, 7), blurRadius: 22)],
    ),
    child: Padding(padding: padding, child: child),
  );
}

class _Heading extends StatelessWidget {
  const _Heading(this.title, {this.icon, this.trailing});
  final String title;
  final IconData? icon;
  final Widget? trailing;

  @override
  Widget build(BuildContext context) => Row(
    children: [
      if (icon != null) ...[
        Icon(icon, color: _accent(context), size: 20),
        const SizedBox(width: 8),
      ],
      Expanded(
        child: Text(
          title,
          style: TextStyle(fontSize: 17, color: _ink(context), fontWeight: FontWeight.w700),
        ),
      ),
      ?trailing,
    ],
  );
}

class _Hint extends StatelessWidget {
  const _Hint(this.text, {this.warning = false});
  final String text;
  final bool warning;
  @override
  Widget build(BuildContext context) => Container(
    padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 12),
    decoration: BoxDecoration(
      borderRadius: BorderRadius.circular(12),
      color: warning ? const Color(0x15e98718) : _accent(context).withValues(alpha: .06),
    ),
    child: Row(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Icon(
          warning ? Icons.warning_amber_rounded : Icons.info_outline_rounded,
          size: 17,
          color: warning ? Colors.orange : _accent(context),
        ),
        const SizedBox(width: 8),
        Expanded(
          child: Text(text, style: TextStyle(fontSize: 13, color: _muted(context), height: 1.55)),
        ),
      ],
    ),
  );
}

class _Choice extends StatelessWidget {
  const _Choice(this.first, this.second, this.isSecond, this.onChanged, {this.wide = false});
  final String first, second;
  final bool isSecond, wide;
  final ValueChanged<bool> onChanged;

  @override
  Widget build(BuildContext context) {
    Widget option(bool secondOption) {
      final active = secondOption == isSecond;
      final name = secondOption ? second : first;
      final control = Semantics(
        button: true,
        selected: active,
        child: Material(
          color: active ? _surface(context) : Colors.transparent,
          borderRadius: BorderRadius.circular(9),
          elevation: active ? 1.2 : 0,
          shadowColor: const Color(0x48344489),
          child: InkWell(
            borderRadius: BorderRadius.circular(9),
            onTap: () {
              if (!active) onChanged(secondOption);
            },
            child: Container(
              alignment: wide ? Alignment.center : null,
              padding: EdgeInsets.symmetric(horizontal: wide ? 6 : 11, vertical: wide ? 8 : 6),
              child: Text(
                name,
                textAlign: TextAlign.center,
                style: TextStyle(
                  color: active ? _accent(context) : _muted(context),
                  fontSize: 13,
                  fontWeight: active ? FontWeight.w700 : FontWeight.w500,
                ),
              ),
            ),
          ),
        ),
      );
      return wide ? Expanded(child: control) : control;
    }

    return Container(
      padding: const EdgeInsets.all(3),
      decoration: BoxDecoration(color: _fill(context), borderRadius: BorderRadius.circular(12)),
      child: Row(
        mainAxisSize: wide ? MainAxisSize.max : MainAxisSize.min,
        children: [option(false), option(true)],
      ),
    );
  }
}

class _Label extends StatelessWidget {
  const _Label(this.title, {this.note = '', this.action});
  final String title, note;
  final Widget? action;
  @override
  Widget build(BuildContext context) => Row(
    children: [
      Expanded(
        child: Wrap(
          spacing: 5,
          crossAxisAlignment: WrapCrossAlignment.center,
          children: [
            Text(
              title,
              style: TextStyle(color: _ink(context), fontWeight: FontWeight.w600, fontSize: 14),
            ),
            if (note.isNotEmpty) Text(note, style: TextStyle(color: _muted(context), fontSize: 12)),
          ],
        ),
      ),
      ?action,
    ],
  );
}

Widget _caption(BuildContext context, String text) =>
    Text(text, style: TextStyle(color: _muted(context), fontSize: 12.5, height: 1.5));

InputDecoration _inputDecoration(
  BuildContext context,
  String hint,
  String? error, {
  bool inline = false,
  Widget? eye,
}) {
  OutlineInputBorder line(Color color) => OutlineInputBorder(
    borderRadius: BorderRadius.circular(11),
    borderSide: BorderSide(color: color),
  );
  return InputDecoration(
    hintText: hint,
    hintStyle: TextStyle(color: _muted(context).withValues(alpha: .82), fontSize: 14),
    filled: !inline,
    fillColor: _fill(context),
    isDense: true,
    contentPadding: EdgeInsets.symmetric(vertical: 12, horizontal: inline ? 0 : 12),
    border: inline ? InputBorder.none : line(_line(context)),
    enabledBorder: inline ? InputBorder.none : line(_line(context)),
    focusedBorder: inline
        ? UnderlineInputBorder(borderSide: BorderSide(color: _accent(context)))
        : line(_accent(context)),
    errorBorder: line(Theme.of(context).colorScheme.error),
    errorText: error,
    errorMaxLines: 4,
    suffixIcon: eye,
    suffixIconConstraints: const BoxConstraints(minHeight: 38, minWidth: 38),
  );
}

class _Input extends StatefulWidget {
  const _Input(
    this.draft,
    this.field,
    this.label, {
    this.note = '',
    this.hint = '',
    this.inline = false,
    this.help = '',
    this.fontSize,
  });
  final _Draft draft;
  final _Field field;
  final String label, note, hint, help;
  final bool inline;
  final double? fontSize;
  @override
  State<_Input> createState() => _InputState();
}

class _InputState extends State<_Input> {
  bool visible = false;
  @override
  void didUpdateWidget(_Input oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (oldWidget.field != widget.field) visible = false;
  }

  @override
  Widget build(BuildContext context) {
    final d = widget.draft;
    final f = widget.field;
    final inline = widget.inline;
    final number = f == _Field.port || f == _Field.hole || f == _Field.idle;
    final secret = f == _Field.pass || f == _Field.mine || f == _Field.theirs;
    final eye = secret
        ? IconButton(
            icon: Icon(
              visible ? Icons.visibility_off_outlined : Icons.visibility_outlined,
              size: 19,
              color: _muted(context),
            ),
            tooltip: (visible ? '隐藏' : '显示') + widget.label,
            onPressed: () => setState(() => visible = !visible),
          )
        : null;
    final error = d.issue?.field == f ? d.issue!.message : null;
    final input = Semantics(
      label: widget.label,
      child: TextField(
        key: ValueKey('setup.${f.name}'),
        controller: d.text[f],
        focusNode: d.focus[f],
        onChanged: (_) => d.edit(f),
        obscureText: secret && !visible,
        enableSuggestions: false,
        autocorrect: false,
        enableIMEPersonalizedLearning: !secret,
        textAlign: inline ? TextAlign.end : TextAlign.start,
        textInputAction: TextInputAction.next,
        keyboardType: number
            ? TextInputType.number
            : f == _Field.api
            ? TextInputType.url
            : secret
            ? TextInputType.visiblePassword
            : TextInputType.text,
        inputFormatters: [if (f == _Field.name) LengthLimitingTextInputFormatter(28)],
        style: TextStyle(
          fontSize: widget.fontSize ?? (inline ? 16 : 14.5),
          color: _ink(context),
          height: 1.3,
        ),
        decoration: _inputDecoration(
          context,
          widget.hint,
          inline ? null : error,
          inline: inline,
          eye: eye,
        ),
      ),
    );
    if (inline) {
      return Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          ConstrainedBox(
            constraints: const BoxConstraints(minHeight: 52),
            child: Row(
              children: [
                Expanded(
                  flex: 4,
                  child: Text(widget.label, style: TextStyle(fontSize: 15, color: _ink(context))),
                ),
                const SizedBox(width: 8),
                Expanded(flex: 6, child: input),
              ],
            ),
          ),
          if (error != null)
            Padding(
              padding: const EdgeInsets.only(bottom: 7),
              child: Text(
                error,
                style: TextStyle(color: Theme.of(context).colorScheme.error, fontSize: 12),
              ),
            ),
        ],
      );
    }
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        _Label(widget.label, note: widget.note),
        const SizedBox(height: 6),
        input,
        if (widget.help.isNotEmpty) ...[const SizedBox(height: 5), _caption(context, widget.help)],
      ],
    );
  }
}

class _Split extends StatelessWidget {
  const _Split(
    this.first,
    this.second, {
    this.stack = false,
    this.firstFlex = 1,
    this.secondFlex = 1,
  });
  final Widget first, second;
  final bool stack;
  final int firstFlex, secondFlex;
  @override
  Widget build(BuildContext context) => stack
      ? Column(
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [first, const SizedBox(height: 13), second],
        )
      : Row(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Expanded(flex: firstFlex, child: first),
            const SizedBox(width: 12),
            Expanded(flex: secondFlex, child: second),
          ],
        );
}
