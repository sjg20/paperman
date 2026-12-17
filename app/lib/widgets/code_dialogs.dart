import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

/// A password chosen with an invite or recovery code is at least this long
const minPasswordLength = 8;

/// What someone typed to join a server, or to recover their password
class CodeLogin {
  final String code;
  final String password;

  const CodeLogin(this.code, this.password);
}

/// Asks for an invite code, or the recovery code, and a new password
/// typed twice, which are checked before it closes.  Returns null if
/// cancelled.
class CodeLoginDialog extends StatefulWidget {
  /// true for an invite code, false for the recovery code
  final bool invite;

  const CodeLoginDialog({super.key, required this.invite});

  @override
  State<CodeLoginDialog> createState() => _CodeLoginDialogState();
}

class _CodeLoginDialogState extends State<CodeLoginDialog> {
  final _code = TextEditingController();
  final _password = TextEditingController();
  final _again = TextEditingController();
  String? _problem;

  @override
  void dispose() {
    _code.dispose();
    _password.dispose();
    _again.dispose();
    super.dispose();
  }

  void _submit() {
    String? why;

    if (_code.text.trim().isEmpty) {
      why = 'Please enter the code.';
    } else if (_password.text.length < minPasswordLength) {
      why = 'The password needs at least $minPasswordLength characters.';
    } else if (_password.text != _again.text) {
      why = 'The two passwords are not the same.';
    }
    if (why != null) {
      setState(() => _problem = why);
      return;
    }
    Navigator.of(context).pop(CodeLogin(_code.text.trim(), _password.text));
  }

  @override
  Widget build(BuildContext context) {
    final invite = widget.invite;

    return AlertDialog(
      title: Text(invite ? 'Join with an invite code' : 'Forgot your password?'),
      content: SingleChildScrollView(
        child: Column(
          mainAxisSize: MainAxisSize.min,
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            Text(
              invite
                  ? 'Enter the invite code you were given, and choose a '
                      'password. No one else is told it.'
                  : 'Enter the recovery code you were given when you '
                      'joined, and choose a new password. Other devices '
                      'will need the new password.',
            ),
            const SizedBox(height: 16),
            TextField(
              key: const Key('code'),
              controller: _code,
              decoration: InputDecoration(
                labelText: invite ? 'Invite code' : 'Recovery code',
                border: const OutlineInputBorder(),
              ),
              textCapitalization: TextCapitalization.characters,
              autocorrect: false,
              textInputAction: TextInputAction.next,
            ),
            const SizedBox(height: 12),
            TextField(
              key: const Key('newPassword'),
              controller: _password,
              decoration: InputDecoration(
                labelText: invite ? 'Password' : 'New password',
                helperText: 'At least $minPasswordLength characters',
                border: const OutlineInputBorder(),
              ),
              obscureText: true,
              textInputAction: TextInputAction.next,
            ),
            const SizedBox(height: 12),
            TextField(
              key: const Key('again'),
              controller: _again,
              decoration: const InputDecoration(
                labelText: 'Password again',
                border: OutlineInputBorder(),
              ),
              obscureText: true,
              textInputAction: TextInputAction.done,
              onSubmitted: (_) => _submit(),
            ),
            if (_problem != null)
              Padding(
                padding: const EdgeInsets.only(top: 12),
                child: Text(
                  _problem!,
                  key: const Key('problem'),
                  style: const TextStyle(color: Colors.red),
                ),
              ),
          ],
        ),
      ),
      actions: [
        TextButton(
          onPressed: () => Navigator.of(context).pop(),
          child: const Text('Cancel'),
        ),
        FilledButton(
          onPressed: _submit,
          child: Text(invite ? 'Join' : 'Set password'),
        ),
      ],
    );
  }
}

/// Shows the recovery code a server has just made, which is the only time
/// it is shown, and closes only once the person says they have kept it
class RecoveryCodeDialog extends StatefulWidget {
  final String code;

  const RecoveryCodeDialog({super.key, required this.code});

  @override
  State<RecoveryCodeDialog> createState() => _RecoveryCodeDialogState();
}

class _RecoveryCodeDialogState extends State<RecoveryCodeDialog> {
  bool _kept = false;

  @override
  Widget build(BuildContext context) {
    return PopScope(
      canPop: false,
      child: AlertDialog(
        title: const Text('Your recovery code'),
        content: SingleChildScrollView(
          child: Column(
            mainAxisSize: MainAxisSize.min,
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              const Text(
                'Your papers are kept encrypted, and only your password '
                'opens them. If you forget it, this code is the only way '
                'back: no one else can reset your password, not even whoever '
                'runs the server.\n\nKeep it somewhere safe, such as in a '
                'password manager or written down. It is not shown again.',
              ),
              const SizedBox(height: 16),
              SelectableText(
                widget.code,
                key: const Key('recoveryCode'),
                textAlign: TextAlign.center,
                style: const TextStyle(
                  fontFamily: 'monospace',
                  fontSize: 18,
                  fontWeight: FontWeight.bold,
                ),
              ),
              const SizedBox(height: 8),
              Center(
                child: TextButton.icon(
                  onPressed: () {
                    Clipboard.setData(ClipboardData(text: widget.code));
                    ScaffoldMessenger.maybeOf(context)?.showSnackBar(
                      const SnackBar(content: Text('Recovery code copied')),
                    );
                  },
                  icon: const Icon(Icons.copy),
                  label: const Text('Copy'),
                ),
              ),
              CheckboxListTile(
                key: const Key('kept'),
                value: _kept,
                onChanged: (v) => setState(() => _kept = v ?? false),
                title: const Text('I have kept my recovery code safe'),
                controlAffinity: ListTileControlAffinity.leading,
                contentPadding: EdgeInsets.zero,
              ),
            ],
          ),
        ),
        actions: [
          FilledButton(
            onPressed: _kept ? () => Navigator.of(context).pop() : null,
            child: const Text('Done'),
          ),
        ],
      ),
    );
  }
}
