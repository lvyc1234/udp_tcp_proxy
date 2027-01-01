import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:ui' show AppExitResponse;

import 'package:flutter/foundation.dart' show LicenseEntryWithLineBreaks, LicenseRegistry;
import 'package:flutter/services.dart' show rootBundle;
import 'package:material_ui/material_ui.dart';

import 'package:flutter_secure_storage/flutter_secure_storage.dart';

import 'art.dart';
import 'dashboard.dart';
import 'dialogs.dart';
import 'model.dart';
import 'pair_page.dart';
import 'setup_page.dart';
import 'tools_pages.dart';
import 'tunnel.dart';
import 'window_chrome.dart';

void main() {
  WidgetsFlutterBinding.ensureInitialized();
  LicenseRegistry.addLicense(() async* {
    yield LicenseEntryWithLineBreaks(const [
      'Proxy UI SC (Noto Sans SC subset)',
    ], await rootBundle.loadString('assets/fonts/OFL.txt'));
  });
  runApp(const ProxyApp());
}

abstract interface class LocalVault {
  Future<String?> load();
  Future<void> store(String value);
}

class SecureVault implements LocalVault {
  const SecureVault();
  static const storage = FlutterSecureStorage();
  static const key = 'udp_tcp_proxy.profiles.v1';
  @override
  Future<String?> load() => storage.read(key: key);
  @override
  Future<void> store(String value) => storage.write(key: key, value: value);
}

ThemeData proxyTheme(Brightness light) {
  final dark = light == Brightness.dark;
  final colors = ColorScheme.fromSeed(seedColor: const Color(0xff4759ff), brightness: light)
      .copyWith(
        primary: Color(dark ? 0xffa7b2ff : 0xff4759ff),
        surface: Color(dark ? 0xff19243d : 0xffffffff),
        onSurface: Color(dark ? 0xffeef2ff : 0xff122142),
        onSurfaceVariant: Color(dark ? 0xffafbdd9 : 0xff647596),
      );
  final theme = ThemeData(
    useMaterial3: true,
    colorScheme: colors,
    brightness: light,
    scaffoldBackgroundColor: Color(dark ? 0xff10192e : 0xfff3f6fd),
    fontFamily: Platform.isWindows || Platform.isLinux ? 'Proxy UI SC' : null,
    fontFamilyFallback: Platform.isWindows ? const ['Microsoft YaHei UI', 'Segoe UI'] : null,
    dividerColor: dark ? const Color(0xff2d3954) : const Color(0xffe8edf8),
  );
  return theme.copyWith(
    filledButtonTheme: FilledButtonThemeData(
      style: FilledButton.styleFrom(
        minimumSize: const Size(80, 44),
        shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(13)),
      ),
    ),
    dialogTheme: DialogThemeData(backgroundColor: colors.surface),
    snackBarTheme: const SnackBarThemeData(behavior: SnackBarBehavior.floating),
  );
}

class ProxyApp extends StatefulWidget {
  const ProxyApp({super.key, this.vault = const SecureVault()});
  final LocalVault vault;
  @override
  State<ProxyApp> createState() => _AppState();
}

class _AppState extends State<ProxyApp> {
  ThemeMode mode = ThemeMode.system;
  @override
  Widget build(BuildContext context) => MaterialApp(
    title: appName,
    builder: (context, child) => desktopChrome(context, child!),
    debugShowCheckedModeBanner: false,
    locale: const Locale('zh', 'CN'),
    supportedLocales: const [Locale('zh', 'CN')],
    localizationsDelegates: GlobalMaterialLocalizations.delegates,
    theme: proxyTheme(Brightness.light),
    darkTheme: proxyTheme(Brightness.dark),
    themeMode: mode,
    home: Workspace(vault: widget.vault, mode: mode, onMode: (v) => setState(() => mode = v)),
  );
}

enum _Page { home, logs, settings, detail, edit, pair }

class Workspace extends StatefulWidget {
  const Workspace({super.key, required this.vault, required this.mode, required this.onMode});
  final LocalVault vault;
  final ThemeMode mode;
  final ValueChanged<ThemeMode> onMode;
  @override
  State<Workspace> createState() => _WorkspaceState();
}

class _WorkspaceState extends State<Workspace> {
  var editorKey = GlobalKey<SetupPageState>();
  final profiles = <Profile>[], logs = <LogEntry>[];
  _Page page = _Page.home, entry = _Page.home;
  bool v6 = false, secure = true, loading = true, blocked = false, lock = false;
  Profile? current, draft, active, logFilter;
  NetworkSnapshot net = const NetworkSnapshot();
  Future<NetworkSnapshot>? refreshing;
  bool unsaved = false;
  Tunnel? tunnel;
  SessionView? status;
  Timer? ticker;
  late final AppLifecycleListener lifecycle;
  Future<void> writes = Future.value();
  bool get running => tunnel != null;
  @override
  void initState() {
    super.initState();
    lifecycle = AppLifecycleListener(
      onResume: () => unawaited(refresh()),
      onExitRequested: () async {
        if (!await leave()) return AppExitResponse.cancel;
        await stop();
        await writes;
        return AppExitResponse.exit;
      },
    );
    unawaited(restore());
  }

  @override
  void dispose() {
    lifecycle.dispose();
    ticker?.cancel();
    unawaited(tunnel?.close());
    super.dispose();
  }

  Future<void> restore() async {
    String? issue;
    try {
      final data = await widget.vault.load();
      if (data != null) {
        final json = jsonDecode(data) as Map<String, dynamic>;
        final decoded = (json['profiles'] as List).map((p) => Profile.fromJson(p)).toList();
        v6 = json['v6'] ?? false;
        secure = json['secure'] ?? true;
        final mode = ThemeMode.values.byName(json['theme'] as String);
        profiles.addAll(decoded);
        if (mounted) widget.onMode(mode);
      }
    } catch (_) {
      blocked = true;
      issue = '无法读取安全存储，为保护原有数据，本次仅在内存中保存。';
    }
    if (!mounted) return;
    setState(() => loading = false);
    if (issue != null) notice(context, issue);
    unawaited(refresh());
  }

  Future<NetworkSnapshot> refresh() => refreshing ??= _readNetwork().whenComplete(() {
    refreshing = null;
  });
  Future<NetworkSnapshot> _readNetwork() async {
    final result = await NetworkSnapshot.read(defaultIpv4);
    if (mounted) setState(() => net = result);
    return result;
  }

  Future<void> persist({ThemeMode? mode}) {
    if (blocked) return Future.value();
    final data = jsonEncode({
      'profiles': profiles,
      'v6': v6,
      'secure': secure,
      'theme': (mode ?? widget.mode).name,
    });
    return writes = writes.then((_) async {
      try {
        await widget.vault.store(data);
      } catch (_) {
        if (mounted) notice(context, '安全存储写入失败，本次更改仅在内存中生效。');
      }
    });
  }

  void record(Profile p, String title, [String detail = '', bool error = false]) {
    logs.insert(
      0,
      LogEntry(profileId: p.id, name: p.title, title: title, detail: detail, error: error),
    );
    if (logs.length > 300) logs.removeLast();
  }

  SessionView? forProfile(Profile p) => p.id == active?.id ? status : null;
  Future<bool> leave() async {
    if (lock) return false;
    if (page == _Page.edit) return await editorKey.currentState?.canLeave() ?? true;
    if (page == _Page.pair) {
      if (!await confirm(context, '取消配对？', '本次打洞地址会失效。尚未保存的修改将被丢弃。', '取消配对')) return false;
      lock = true;
      try {
        await stop();
      } finally {
        lock = false;
      }
    }
    return mounted;
  }

  Future<void> navigate(_Page to, {Profile? profile}) async {
    if (!await leave() || !mounted) return;
    setState(() {
      page = to;
      draft = null;
      logFilter = null;
      if (profile != null) current = profile;
    });
  }

  void open(Profile p) => unawaited(navigate(_Page.detail, profile: p));
  void showLogs(Profile p) => setState(() {
    page = _Page.logs;
    logFilter = p;
  });
  void back() {
    setState(() {
      if (page == _Page.logs && logFilter != null) {
        page = _Page.detail;
        logFilter = null;
      } else {
        page = _Page.home;
      }
    });
  }

  Future<void> importFile() async {
    if (!await leave() || !mounted) return;
    if (page == _Page.pair || page == _Page.edit) {
      setState(() {
        page = entry;
        draft = null;
      });
    }
    final p = await panel<Profile>(context, '导入配置', const ImportForm());
    if (p != null && mounted) await edit(p);
  }

  Future<void> edit([Profile? p]) async {
    if (!await leave() || !mounted) return;
    if (p != null && active?.id == p.id && running) {
      if (!await confirm(context, '断开并编辑？', '编辑前将先停止这条连接。', '继续编辑')) return;
      await stop();
    }
    if (!mounted) return;
    setState(() {
      if (page != _Page.pair && page != _Page.edit) entry = page;
      // A new edit session must not inherit the prior draft's controllers or profile ID.
      editorKey = GlobalKey<SetupPageState>();
      draft = p?.copy() ?? Profile(v6: v6, secure: secure);
      unsaved = p != null && p.id.isEmpty;
      page = _Page.edit;
    });
    unawaited(refresh());
  }

  void save(Profile p) {
    if (!running && active?.id == p.id) {
      active = null;
      status = null;
    }
    unsaved = false;
    logFilter = null;
    if (p.id.isEmpty) p.id = '${DateTime.now().microsecondsSinceEpoch}';
    final index = profiles.indexWhere((e) => e.id == p.id);
    if (index == -1) {
      profiles.add(p);
    } else {
      profiles[index] = p;
    }
    record(p, index == -1 ? '已添加连接' : '已更新配置', '${p.role} · ${p.endpoint}');
    current = p;
    draft = null;
    unawaited(persist());
  }

  Future<void> submit(Profile p, bool connect) async {
    if (connect) {
      await pair(p);
      return;
    }
    setState(() {
      save(p);
      page = _Page.detail;
    });
  }

  Future<void> stop() async {
    ticker?.cancel();
    ticker = null;
    final t = tunnel;
    if (active != null && t != null) record(active!, '已断开', '已停止代理，释放本次会话。');
    tunnel = null;
    active = null;
    status = null;
    if (t != null) await t.close();
    if (mounted) setState(() {});
  }

  Future<void> disconnect(Profile p) async {
    if (lock || !await confirm(context, '断开当前连接？', '「${p.title}」将停止转发，已保存的设置会保留。', '确认断开')) return;
    lock = true;
    try {
      await stop();
    } finally {
      lock = false;
    }
  }

  Future<void> remove(Profile p) async {
    if (!await confirm(
      context,
      '删除连接？',
      '将删除「${p.title}」及其保存的配置。${active?.id == p.id && running ? '当前转发也会停止。' : ''}',
      '删除',
    )) {
      return;
    }
    if (active?.id == p.id) await stop();
    if (!mounted) return;
    setState(() {
      profiles.removeWhere((e) => e.id == p.id);
      logs.removeWhere((e) => e.profileId == p.id);
      page = _Page.home;
      current = null;
    });
    await persist();
  }

  void sample() {
    final t = tunnel, p = active;
    if (t == null || p == null || !mounted) return;
    final previous = status;
    final s = t.poll();
    if (s.state != previous?.state) {
      switch (s.state) {
        case 'pair':
          record(p, '本机打洞地址就绪', s.localHole);
        case 'ready':
          record(p, '已核对配对信息', s.peerHole);
        case 'opening':
          record(p, '正在打洞', '正在等待对端握手。');
        case 'waiting':
          record(p, '本机代理已启动', '打洞成功，等待服务响应。');
        case 'live':
          record(p, '已收到服务响应', '已验证双向 UDP 转发。');
        case 'error':
          record(p, '连接失败', s.error, true);
      }
    } else if (s.error.isNotEmpty && s.error != previous?.error) {
      record(p, '配对失败', s.error, true);
    }
    if (s.state == 'error' || s.state == 'stopped') {
      ticker?.cancel();
      tunnel = null;
      unawaited(t.close());
    }
    if (s.state != previous?.state ||
        s.error != previous?.error ||
        s.attempt != previous?.attempt ||
        s.localIp != previous?.localIp ||
        s.peerHole != previous?.peerHole ||
        s.txBytes != previous?.txBytes ||
        s.rxBytes != previous?.rxBytes ||
        s.rates.length != previous?.rates.length ||
        (s.rates.isNotEmpty && s.rates.last != previous?.rates.last)) {
      setState(() => status = s);
    } else {
      status = s;
    }
  }

  Future<void> pair(Profile p) async {
    if (lock) return;
    lock = true;
    try {
      final devices = await refresh();
      if (!mounted) return;
      final unavailable = !p.v6
          ? p.ipv4.isNotEmpty && !devices.v4.any((a) => a.ip == p.ipv4)
          : p.v6Mode == 'nic' && p.ipv6 != '::1' && !devices.v6.any((a) => a.ip == p.ipv6);
      if (unavailable) {
        notice(context, '选择的网卡已不可用，请在连接设置里重新选择。');
        return;
      }
      if (running &&
          page != _Page.pair &&
          !await confirm(context, '切换连接？', '将先断开「${active!.title}」，再准备新的配对。', '继续')) {
        return;
      }
      if (!mounted) return;
      if (page != _Page.pair) {
        final original = profiles.where((e) => e.id == p.id).firstOrNull;
        unsaved = original == null || jsonEncode(original) != jsonEncode(p);
      }
      if (page != _Page.pair && page != _Page.edit) entry = page;
      await stop();
      if (!mounted) return;
      draft = p.copy();
      if (draft!.id.isEmpty) draft!.id = '${DateTime.now().microsecondsSinceEpoch}';
      active = draft;
      page = _Page.pair;
      try {
        tunnel = Tunnel(draft!);
        status = const SessionView();
        ticker = Timer.periodic(const Duration(milliseconds: 250), (_) => sample());
        sample();
      } catch (_) {
        status = const SessionView(state: 'error', error: '原生代理库加载失败，请检查客户端安装文件。');
      }
      setState(() {});
    } finally {
      lock = false;
    }
  }

  void connect() {
    if (tunnel?.connect() != true) {
      notice(context, '请重新核对对端信息');
      return;
    }
    final p = draft!;
    setState(() {
      save(p);
      page = _Page.detail;
      active = p;
      status = const SessionView(state: 'opening');
      record(p, '正在打洞', '已确认对端，等待 UDP 握手。');
    });
    sample();
  }

  Future<void> cancelPair(bool previous) async {
    if (lock) return;
    if (!previous &&
        !await confirm(
          context,
          '取消配对？',
          unsaved ? '未保存的连接配置将被丢弃。' : '本次打洞地址会失效，已保存的配置会保留。',
          '确认取消',
        )) {
      return;
    }
    if (!mounted) return;
    lock = true;
    final old = draft!.copy();
    if (!profiles.any((p) => p.id == old.id)) old.id = '';
    await stop();
    if (mounted) {
      setState(() {
        draft = previous ? old : null;
        page = previous ? _Page.edit : entry;
      });
    }
    lock = false;
  }

  void diagnose(Profile p) =>
      panel<void>(context, '网络诊断', Diagnostics(p: p, read: () => forProfile(p)));
  void selfTest() => panel<void>(context, '本机自测', const SelfTestPanel());
  void about() => showAboutDialog(
    context: context,
    applicationName: appName,
    applicationIcon: const BrandMark(),
    applicationVersion: '0.1.0',
    applicationLegalese: 'MIT + NO CLAUDE License',
    children: const [SizedBox(height: 12), Text('在两台设备间转发 UDP 数据，支持 IPv4 和 IPv6 打洞。')],
  );
  void clearLogs(bool onlyErrors) async {
    final scope = logFilter == null ? '所有连接' : '当前连接';
    if (!await confirm(context, '清空日志？', '将清空$scope 的${onlyErrors ? '异常' : '全部'}日志。', '清空')) {
      return;
    }
    if (mounted) {
      setState(
        () => logs.removeWhere(
          (e) => (!onlyErrors || e.error) && (logFilter == null || e.profileId == logFilter!.id),
        ),
      );
    }
  }

  Widget content() {
    final p = current;
    switch (page) {
      case _Page.home:
        return HomePage(
          profiles: profiles,
          activeId: running ? active?.id : null,
          activeState: running ? status?.state : null,
          onNew: edit,
          onImport: importFile,
          onGuide: () => guide(context),
          onTest: selfTest,
          onOpen: open,
        );
      case _Page.detail:
        return DetailPage(
          key: ValueKey(p!.id),
          profile: p,
          session: forProfile(p),
          logs: logs.where((e) => e.profileId == p.id).toList(),
          onBack: back,
          onConnect: () => pair(p),
          onDisconnect: () => disconnect(p),
          onEdit: () => edit(p),
          onDelete: () => remove(p),
          onDiagnose: () => diagnose(p),
          onLogs: () => showLogs(p),
          onInfo: () => showInfo(context, p, forProfile(p), net),
        );
      case _Page.edit:
        return SetupPage(
          key: editorKey,
          unsaved: unsaved,
          initial: draft!,
          network: net,
          refreshNetwork: refresh,
          duplicate: (v) => profiles.any((e) => e.id != v.id && e.title == v.title),
          onSave: submit,
          onCancel: () => setState(() {
            page = entry;
            draft = null;
          }),
        );
      case _Page.pair:
        return PairPage(
          profile: draft!,
          session: status ?? const SessionView(),
          onBack: () => cancelPair(true),
          onCancel: () => cancelPair(false),
          onDiagnose: () => diagnose(draft!),
          network: net,
          onRetry: () => pair(draft!),
          onUseDefaultStun: () {
            if (lock || draft == null || draft!.v6 || draft!.lan) return;
            final retry = draft!.copy()..stun = defaultStun;
            unsaved = true;
            unawaited(pair(retry));
          },
          onUseLan: () {
            if (lock || draft == null || draft!.v6) return;
            final local = draft!.copy()..lan = true;
            unsaved = true;
            unawaited(pair(local));
          },
          onPair: (code) {
            if (tunnel?.pair(code) != true) notice(context, '请稍候再试');
          },
          onReset: () => tunnel?.pair(''),
          onConnect: connect,
          onScan: Platform.isAndroid || Platform.isIOS || Platform.isMacOS
              ? () => Navigator.push<String>(
                  context,
                  MaterialPageRoute(builder: (_) => const ScanScreen()),
                )
              : null,
        );
      case _Page.logs:
        return LogsPage(
          entries: logs.where((e) => logFilter == null || e.profileId == logFilter!.id).toList(),
          filterName: logFilter?.title,
          onBack: logFilter == null ? null : back,
          onClear: clearLogs,
        );
      case _Page.settings:
        return SettingsPage(
          mode: widget.mode,
          v6: v6,
          secure: secure,
          onMode: (v) {
            widget.onMode(v);
            unawaited(persist(mode: v));
          },
          onNetwork: (v) {
            setState(() => v6 = v);
            unawaited(persist());
          },
          onSecure: (v) {
            setState(() => secure = v);
            unawaited(persist());
          },
          onImport: importFile,
          onTest: selfTest,
          onGuide: () => guide(context),
          onAbout: about,
        );
    }
  }

  Widget side(BuildContext context) => DesktopSidebar(
    page: page.name,
    profiles: profiles,
    currentId: current?.id,
    activeId: running ? active?.id : null,
    activeState: status?.state,
    onNew: edit,
    onHome: () => navigate(_Page.home),
    onLogs: () => navigate(_Page.logs),
    onSettings: () => navigate(_Page.settings),
    onImport: importFile,
    onOpen: open,
  );

  @override
  Widget build(BuildContext context) {
    if (loading) return const Scaffold(body: Center(child: CircularProgressIndicator()));
    final desktop = MediaQuery.sizeOf(context).width >= 760;
    final tabs = [_Page.home, _Page.logs, _Page.settings];
    final nav = !desktop && tabs.contains(page) && (page != _Page.logs || logFilter == null);
    return PopScope(
      canPop: page == _Page.home,
      onPopInvokedWithResult: (didPop, result) {
        if (!didPop && page != _Page.edit && page != _Page.pair) back();
      },
      child: Scaffold(
        body: SafeArea(
          child: Row(
            children: [
              if (desktop) side(context),
              Expanded(
                key: const ValueKey('workspace'),
                child: DecoratedBox(
                  decoration: BoxDecoration(
                    gradient: !desktop || Theme.of(context).brightness == Brightness.dark
                        ? null
                        : const LinearGradient(
                            begin: Alignment.topLeft,
                            end: Alignment.bottomRight,
                            colors: [Color(0xffeaf0ff), Color(0xfff3f6fc), Color(0xfff5f7fd)],
                          ),
                  ),
                  child: Padding(
                    padding: EdgeInsets.only(top: Platform.isWindows ? 28 : 0),
                    child: content(),
                  ),
                ),
              ),
            ],
          ),
        ),
        bottomNavigationBar: nav
            ? NavigationBar(
                selectedIndex: tabs.indexOf(page),
                onDestinationSelected: (i) => navigate(tabs[i]),
                height: 69,
                backgroundColor: Theme.of(context).colorScheme.surface,
                destinations: const [
                  NavigationDestination(
                    icon: Icon(Icons.home_outlined),
                    selectedIcon: Icon(Icons.home_rounded),
                    label: '连接',
                  ),
                  NavigationDestination(icon: Icon(Icons.show_chart_rounded), label: '日志'),
                  NavigationDestination(icon: Icon(Icons.settings_outlined), label: '设置'),
                ],
              )
            : null,
      ),
    );
  }
}
