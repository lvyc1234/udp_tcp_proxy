part of 'pair_page.dart';

/// Accept the punctuation also accepted by the CLI on Chinese keyboards.
String _normalize(String input) => String.fromCharCodes(
  input.runes.map((c) {
    if (c >= 0xff01 && c <= 0xff5e) return c - 0xfee0;
    return switch (c) {
      0x3002 => 46,
      0x3010 => 91,
      0x3011 => 93,
      _ => c,
    };
  }),
).trim();

String? _endpoint(String input, bool v6) {
  if (input.length > 128) return null;
  final pattern = v6
      ? RegExp(r'^\[([0-9a-fA-F:]+)\]:(\d{1,5})$')
      : RegExp(r'^([0-9.]+):(\d{1,5})$');
  final parts = pattern.firstMatch(_normalize(input));
  if (parts == null) return null;
  final ip = InternetAddress.tryParse(parts[1]!);
  final port = int.parse(parts[2]!);
  if (ip == null ||
      (ip.type == InternetAddressType.IPv6) != v6 ||
      ip.rawAddress.every((byte) => byte == 0) ||
      ip.isMulticast ||
      port < 1 ||
      port > 65535) {
    return null;
  }
  final host = InternetAddress.fromRawAddress(ip.rawAddress).address;
  return v6 ? '[$host]:$port' : '$host:$port';
}

String? _hexCode(String raw) {
  if (raw.length > 65536) return null;
  var text = _normalize(raw).replaceAll(RegExp(r'\s'), '').toUpperCase();
  if (text.startsWith('BEGIN') && text.endsWith('END')) {
    text = text.substring(5, text.length - 3);
  }
  return text.length.isEven && RegExp(r'^[0-9A-F]+$').hasMatch(text) ? text : null;
}

class _PasteDialog extends StatefulWidget {
  const _PasteDialog({required this.initial});
  final String initial;

  @override
  State<_PasteDialog> createState() => _PasteDialogState();
}

class _PasteDialogState extends State<_PasteDialog> {
  late final _text = TextEditingController(text: widget.initial);
  String? _error;

  @override
  void dispose() {
    _text.dispose();
    super.dispose();
  }

  void _submit() {
    final code = _hexCode(_text.text);
    if (code == null) {
      setState(() => _error = '请粘贴完整的十六进制配对码。');
    } else {
      Navigator.pop(context, code);
    }
  }

  @override
  Widget build(BuildContext context) => AlertDialog(
    title: const Text('粘贴对方的配对码'),
    scrollable: true,
    content: SizedBox(
      width: 430,
      child: TextField(
        controller: _text,
        autofocus: widget.initial.isEmpty,
        autocorrect: false,
        enableSuggestions: false,
        enableIMEPersonalizedLearning: false,
        minLines: 3,
        maxLines: 7,
        style: const TextStyle(fontFamily: 'monospace', fontSize: 14),
        decoration: InputDecoration(
          border: const OutlineInputBorder(),
          hintText: '请输入对方的码，或粘贴命令行中 begin 与 end 之间的内容',
          errorText: _error,
          errorMaxLines: 2,
        ),
      ),
    ),
    actions: [
      TextButton(onPressed: () => Navigator.pop(context), child: const Text('取消')),
      FilledButton(onPressed: _submit, child: const Text('校验配对码')),
    ],
  );
}

class _ShareQr extends StatelessWidget {
  const _ShareQr({required this.text, required this.size});
  final String text;
  final double size;

  @override
  Widget build(BuildContext context) => Semantics(
    button: true,
    label: '点按放大我的配对码',
    child: InkWell(
      borderRadius: BorderRadius.circular(16),
      onTap: () => showDialog<void>(
        context: context,
        builder: (context) {
          final extent = (MediaQuery.sizeOf(context).shortestSide - 32)
              .clamp(100.0, 640.0)
              .toDouble();
          return Dialog(
            insetPadding: const EdgeInsets.all(12),
            backgroundColor: Colors.white,
            child: SizedBox(
              width: extent,
              child: SingleChildScrollView(
                child: Column(
                  mainAxisSize: MainAxisSize.min,
                  children: [
                    _qr(extent),
                    TextButton(onPressed: () => Navigator.pop(context), child: const Text('关闭')),
                  ],
                ),
              ),
            ),
          );
        },
      ),
      child: _qr(size),
    ),
  );

  Widget _qr(double extent) {
    final fallback = SizedBox.square(
      dimension: extent,
      child: const Center(
        child: Text(
          '无法生成二维码，请复制配对码。',
          textAlign: TextAlign.center,
          style: TextStyle(color: Color(0xff14213d)),
        ),
      ),
    );
    // Keep a quiet zone and do not obscure the dense payload with a logo.
    if (text.length > 2331) return fallback;
    return RepaintBoundary(
      child: ClipRRect(
        borderRadius: BorderRadius.circular(16),
        child: QrImageView(
          data: text,
          size: extent,
          padding: EdgeInsets.all(extent * .055),
          backgroundColor: Colors.white,
          errorCorrectionLevel: QrErrorCorrectLevel.M,
          errorStateBuilder: (_, error) => fallback,
          eyeStyle: const QrEyeStyle(eyeShape: QrEyeShape.square, color: Color(0xff14213d)),
          dataModuleStyle: const QrDataModuleStyle(
            dataModuleShape: QrDataModuleShape.square,
            color: Color(0xff14213d),
          ),
        ),
      ),
    );
  }
}
