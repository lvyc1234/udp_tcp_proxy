import 'dart:async';
import 'dart:io';

import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

/// On Windows the native runner handles drag and resize in the title area.
/// Other embedders retain their system title bar.
Widget desktopChrome(BuildContext context, Widget child) =>
    Platform.isWindows ? _WindowChrome(child: child) : child;

class _WindowChrome extends StatefulWidget {
  const _WindowChrome({required this.child});

  final Widget child;

  @override
  State<_WindowChrome> createState() => _WindowChromeState();
}

class _WindowChromeState extends State<_WindowChrome> with WidgetsBindingObserver {
  static const _channel = MethodChannel('udp_tcp_proxy/window');
  bool? _maximized;
  bool _hasRunner = true;

  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addObserver(this);
    unawaited(_readState());
  }

  @override
  void dispose() {
    WidgetsBinding.instance.removeObserver(this);
    super.dispose();
  }

  @override
  void didChangeMetrics() {
    if (_hasRunner) unawaited(_readState());
  }

  Future<void> _readState() async {
    try {
      final value = await _channel.invokeMethod<bool>('isMaximized');
      if (mounted && value != _maximized) setState(() => _maximized = value);
    } on MissingPluginException {
      // No runner under flutter_tester.
      _hasRunner = false;
    }
  }

  Widget button(String method, String label, IconData icon) {
    final close = method == 'close';
    final colors = Theme.of(context).colorScheme;
    return Semantics(
      label: label,
      child: SizedBox(
        width: 40,
        height: 28,
        child: TextButton(
          style: ButtonStyle(
            tapTargetSize: MaterialTapTargetSize.shrinkWrap,
            shape: const WidgetStatePropertyAll(LinearBorder()),
            padding: const WidgetStatePropertyAll(EdgeInsets.zero),
            foregroundColor: WidgetStateProperty.resolveWith(
              (states) => close && states.contains(WidgetState.hovered)
                  ? Colors.white
                  : colors.onSurfaceVariant,
            ),
            overlayColor: WidgetStateProperty.resolveWith((states) {
              if (states.contains(WidgetState.hovered) || states.contains(WidgetState.pressed)) {
                return close ? const Color(0xffc42b1c) : colors.onSurface.withValues(alpha: .08);
              }
              return null;
            }),
            splashFactory: NoSplash.splashFactory,
          ),
          onPressed: () => unawaited(_channel.invokeMethod<void>(method)),
          child: Icon(icon, size: 16),
        ),
      ),
    );
  }

  @override
  Widget build(BuildContext context) {
    final maximized = _maximized;
    // Keep the navigator at the same position while resolving the initial
    // native status. It must not lose its routes or recreate the workspace.
    return Stack(
      fit: StackFit.expand,
      children: [
        widget.child,
        if (maximized != null)
          Positioned(
            top: 0,
            right: 0,
            child: Material(
              type: MaterialType.transparency,
              child: Row(
                mainAxisSize: MainAxisSize.min,
                children: [
                  button('minimize', '最小化', Icons.remove),
                  button(
                    'toggleMaximize',
                    maximized ? '还原' : '最大化',
                    maximized ? Icons.filter_none : Icons.crop_square,
                  ),
                  button('close', '关闭', Icons.close),
                ],
              ),
            ),
          ),
      ],
    );
  }
}
