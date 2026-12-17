import 'package:flutter/material.dart';
import 'package:package_info_plus/package_info_plus.dart';
import 'package:provider/provider.dart';
import 'package:shared_preferences/shared_preferences.dart';
import '../services/api_service.dart' show ApiException, ApiService;
import '../services/credential_store.dart';
import '../widgets/code_dialogs.dart';
import 'browse_screen.dart';

class ConnectionScreen extends StatefulWidget {
  final bool autoConnect;

  const ConnectionScreen({super.key, this.autoConnect = true});

  @override
  State<ConnectionScreen> createState() => _ConnectionScreenState();
}

class _ConnectionScreenState extends State<ConnectionScreen> {
  final _urlController = TextEditingController();
  final _localUrlController = TextEditingController();
  final _userController = TextEditingController();
  final _passController = TextEditingController();
  bool _connecting = false;

  /// Counts the attempts to connect, so that one given up with Cancel is
  /// ignored when it finishes
  int _attempt = 0;
  String? _error;
  String? _version;

  static const _buildDate = String.fromEnvironment(
    'BUILD_DATE',
    defaultValue: 'unknown',
  );

  @override
  void initState() {
    super.initState();
    _loadVersion();
    _loadSaved();
  }

  Future<void> _loadVersion() async {
    final info = await PackageInfo.fromPlatform();
    if (mounted) {
      setState(() => _version = info.version);
    }
  }

  Future<void> _loadSaved() async {
    final prefs = await SharedPreferences.getInstance();
    _urlController.text = prefs.getString('server_url') ?? '';
    _localUrlController.text = prefs.getString('local_url') ?? '';
    _userController.text = prefs.getString('username') ?? '';
    _passController.text = await CredentialStore().readPassword(prefs);
    // Auto-connect if we have a saved URL (unless returning from disconnect)
    if (widget.autoConnect &&
        (_urlController.text.isNotEmpty ||
            _localUrlController.text.isNotEmpty)) {
      _connect();
    }
  }

  void _connectDemo() {
    final api = context.read<ApiService>();
    api.enableDemo();
    Navigator.of(context).pushReplacement(
      MaterialPageRoute(builder: (_) => const BrowseScreen()),
    );
  }

  /// Tidy the URLs typed and give them, with the name and password, to
  /// the API.  Returns the server URL and the local one to save, or null
  /// if none was given, saying so
  (String, String)? _configure() {
    var url = _urlController.text.trim();
    var localUrl = _localUrlController.text.trim();
    if (url.isEmpty && localUrl.isEmpty) {
      setState(() => _error = 'Please enter a server URL or local URL');
      return null;
    }
    if (url.isNotEmpty &&
        !url.startsWith('http://') &&
        !url.startsWith('https://')) {
      url = 'https://$url';
      _urlController.text = url;
    }
    if (localUrl.isNotEmpty &&
        !localUrl.startsWith('http://') &&
        !localUrl.startsWith('https://')) {
      final scheme = url.isNotEmpty ? Uri.parse(url).scheme : 'https';
      localUrl = '$scheme://$localUrl';
      _localUrlController.text = localUrl;
    }
    // If no server URL, use the local URL as both so that
    // tryLocalUrl() creates a certificate-trusting client.
    if (url.isEmpty) {
      url = localUrl;
    }

    final user = _userController.text.trim();
    final pass = _passController.text;
    context.read<ApiService>().updateConfig(
      baseUrl: url,
      localBaseUrl: localUrl.isEmpty ? null : localUrl,
      username: user.isEmpty ? null : user,
      password: pass.isEmpty ? null : pass,
    );
    return (url, localUrl);
  }

  Future<void> _connect() async {
    final urls = _configure();
    if (urls == null) return;
    final (url, localUrl) = urls;

    final attempt = ++_attempt;
    setState(() {
      _connecting = true;
      _error = null;
    });

    final api = context.read<ApiService>();
    final user = _userController.text.trim();
    final pass = _passController.text;

    try {
      await api.tryLocalUrl();
      if (attempt != _attempt) return;
      await api.checkStatus();
      if (attempt != _attempt) return;

      // Save settings
      final prefs = await SharedPreferences.getInstance();
      await prefs.setString('server_url', url);
      await prefs.setString('local_url', localUrl);
      await prefs.setString('username', user);
      await CredentialStore().writePassword(pass);

      if (!mounted) return;
      Navigator.of(context).pushReplacement(
        MaterialPageRoute(builder: (_) => const BrowseScreen()),
      );
    } catch (e) {
      if (attempt != _attempt || !mounted) return;
      final message = e is ApiException ? e.message : '$e';
      setState(() {
        _connecting = false;
        _error = message;
      });
    }
  }

  /// Join a server which keeps the papers encrypted, with an invite code
  /// ([invite]) or the recovery code, choosing a password, then connect.
  /// The first to join is shown the recovery code, once
  Future<void> _joinWithCode({required bool invite}) async {
    if (_userController.text.trim().isEmpty) {
      setState(() => _error = 'Please enter your username');
      return;
    }
    if (_configure() == null) return;

    final login = await showDialog<CodeLogin>(
      context: context,
      builder: (_) => CodeLoginDialog(invite: invite),
    );
    if (login == null || !mounted) return;

    final attempt = ++_attempt;
    setState(() {
      _connecting = true;
      _error = null;
    });

    final api = context.read<ApiService>();
    final user = _userController.text.trim();
    String? recovery;
    try {
      await api.tryLocalUrl();
      if (attempt != _attempt) return;
      if (invite) {
        recovery = await api.acceptInvite(user, login.code, login.password);
      } else {
        await api.recover(user, login.code, login.password);
      }
    } catch (e) {
      if (attempt != _attempt || !mounted) return;
      setState(() {
        _connecting = false;
        _error = e is ApiException ? e.message : '$e';
      });
      return;
    }
    if (attempt != _attempt || !mounted) return;

    // the password is kept, as for any login, so the app logs in by itself
    _passController.text = login.password;
    await CredentialStore().writePassword(login.password);
    if (recovery != null && mounted) {
      await showDialog<void>(
        context: context,
        barrierDismissible: false,
        builder: (_) => RecoveryCodeDialog(code: recovery!),
      );
    }
    if (!mounted || attempt != _attempt) return;
    await _connect();
  }

  /// Give up connecting, leaving the details to be changed
  void _cancel() {
    _attempt++;
    context.read<ApiService>().cancelConnect();
    setState(() {
      _connecting = false;
      _error = null;
    });
  }

  @override
  void dispose() {
    _urlController.dispose();
    _localUrlController.dispose();
    _userController.dispose();
    _passController.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      appBar: AppBar(title: const Text('Paperman')),
      body: Padding(
        padding: const EdgeInsets.all(24.0),
        child: Column(
          mainAxisAlignment: MainAxisAlignment.center,
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            const Icon(Icons.description, size: 64, color: Colors.blue),
            const SizedBox(height: 24),
            TextField(
              controller: _urlController,
              decoration: const InputDecoration(
                labelText: 'Server URL',
                hintText: 'https://papers.example.com',
                border: OutlineInputBorder(),
                prefixIcon: Icon(Icons.link),
              ),
              keyboardType: TextInputType.url,
              textInputAction: TextInputAction.next,
            ),
            const SizedBox(height: 16),
            TextField(
              controller: _localUrlController,
              decoration: const InputDecoration(
                labelText: 'Local URL (optional)',
                hintText: '192.168.1.10',
                border: OutlineInputBorder(),
                prefixIcon: Icon(Icons.wifi),
              ),
              keyboardType: TextInputType.url,
              textInputAction: TextInputAction.next,
            ),
            const SizedBox(height: 16),
            TextField(
              controller: _userController,
              decoration: const InputDecoration(
                labelText: 'Username',
                border: OutlineInputBorder(),
                prefixIcon: Icon(Icons.person),
              ),
              textInputAction: TextInputAction.next,
            ),
            const SizedBox(height: 16),
            TextField(
              controller: _passController,
              decoration: const InputDecoration(
                labelText: 'Password',
                border: OutlineInputBorder(),
                prefixIcon: Icon(Icons.lock),
              ),
              obscureText: true,
              textInputAction: TextInputAction.done,
              onSubmitted: (_) => _connect(),
            ),
            const SizedBox(height: 24),
            if (_error != null)
              Padding(
                padding: const EdgeInsets.only(bottom: 16),
                child: Text(
                  _error!,
                  style: const TextStyle(color: Colors.red),
                  textAlign: TextAlign.center,
                ),
              ),
            ElevatedButton.icon(
              onPressed: _connecting ? null : _connect,
              icon:
                  _connecting
                      ? const SizedBox(
                        width: 20,
                        height: 20,
                        child: CircularProgressIndicator(strokeWidth: 2),
                      )
                      : const Icon(Icons.login),
              label: Text(_connecting ? 'Connecting...' : 'Connect'),
              style: ElevatedButton.styleFrom(
                padding: const EdgeInsets.symmetric(vertical: 16),
              ),
            ),
            // a server which keeps the papers encrypted is joined with an
            // invite code, and a forgotten password reset with the
            // recovery code
            Wrap(
              alignment: WrapAlignment.center,
              children: [
                TextButton(
                  key: const Key('invite'),
                  onPressed:
                      _connecting ? null : () => _joinWithCode(invite: true),
                  child: const Text('I have an invite code'),
                ),
                TextButton(
                  key: const Key('forgot'),
                  onPressed:
                      _connecting ? null : () => _joinWithCode(invite: false),
                  child: const Text('Forgot your password?'),
                ),
              ],
            ),
            const SizedBox(height: 4),
            // while connecting, the demo gives way to a way out
            OutlinedButton.icon(
              onPressed: _connecting ? _cancel : _connectDemo,
              icon: Icon(
                _connecting ? Icons.close : Icons.play_circle_outline,
              ),
              label: Text(_connecting ? 'Cancel' : 'Try Demo'),
              style: OutlinedButton.styleFrom(
                padding: const EdgeInsets.symmetric(vertical: 16),
              ),
            ),
            const Spacer(),
            if (_version != null)
              Text(
                'v$_version \u2014 Built $_buildDate',
                textAlign: TextAlign.center,
                style: Theme.of(context).textTheme.bodySmall?.copyWith(
                  color: Colors.grey,
                ),
              ),
          ],
        ),
      ),
    );
  }
}
