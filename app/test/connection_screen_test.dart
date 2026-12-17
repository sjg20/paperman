import 'dart:async';

import 'package:flutter/material.dart';
import 'package:flutter_secure_storage/flutter_secure_storage.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:mocktail/mocktail.dart';
import 'package:package_info_plus/package_info_plus.dart';
import 'package:provider/provider.dart';
import 'package:shared_preferences/shared_preferences.dart';

import 'package:paperman/screens/connection_screen.dart';
import 'package:paperman/services/api_service.dart';

class MockApiService extends Mock implements ApiService {}

void main() {
  late MockApiService api;
  late Completer<void> status;

  setUp(() {
    SharedPreferences.setMockInitialValues({});
    FlutterSecureStorage.setMockInitialValues({});
    PackageInfo.setMockInitialValues(
      appName: 'Paperman',
      packageName: 'paperman',
      version: '1.0.0',
      buildNumber: '1',
      buildSignature: '',
    );

    api = MockApiService();
    when(() => api.updateConfig(
          baseUrl: any(named: 'baseUrl'),
          localBaseUrl: any(named: 'localBaseUrl'),
          username: any(named: 'username'),
          password: any(named: 'password'),
        )).thenReturn(null);
    when(() => api.tryLocalUrl()).thenAnswer((_) async {});
    when(() => api.checkStatus()).thenAnswer((_) => status.future);
    when(() => api.cancelConnect()).thenReturn(null);
  });

  Future<void> pumpScreen(WidgetTester tester) async {
    /* a server which never answers; made here, in the test's own zone,
       since an error is not passed from one zone to another */
    status = Completer<void>();

    // a phone's screen, upright
    tester.view.physicalSize = const Size(1200, 2700);
    tester.view.devicePixelRatio = 3.0;
    addTearDown(tester.view.reset);

    await tester.pumpWidget(
      MaterialApp(
        home: Provider<ApiService>.value(
          value: api,
          child: const ConnectionScreen(autoConnect: false),
        ),
      ),
    );
    await tester.pumpAndSettle();
  }

  testWidgets('Cancel gives up connecting', (tester) async {
    await pumpScreen(tester);
    expect(find.text('Try Demo'), findsOneWidget);

    await tester.enterText(
      find.widgetWithText(TextField, 'Server URL'),
      'http://192.0.2.1:8081',
    );
    await tester.tap(find.text('Connect'));
    await tester.pump();

    // while it waits there is a way out, in place of the demo
    expect(find.text('Connecting...'), findsOneWidget);
    expect(find.text('Try Demo'), findsNothing);

    await tester.tap(find.text('Cancel'));
    await tester.pump();
    verify(() => api.cancelConnect()).called(1);
    expect(find.text('Connect'), findsOneWidget);
    expect(find.text('Try Demo'), findsOneWidget);

    // the attempt given up says nothing when it fails after all
    status.completeError(ApiException(0, 'Cancelled'));
    await tester.pump();
    expect(find.text('Cancelled'), findsNothing);
    expect(find.text('Connect'), findsOneWidget);
  });

  testWidgets('an invite code joins, showing the recovery code once',
      (tester) async {
    when(() => api.acceptInvite(any(), any(), any()))
        .thenAnswer((_) async => 'AZBE-MY9M-SKJD-AJC8-B41F-TT1H-0PXH-QST2');
    await pumpScreen(tester);
    await tester.enterText(
      find.widgetWithText(TextField, 'Server URL'),
      'http://192.0.2.1:8081',
    );

    // a name is needed first
    await tester.tap(find.byKey(const Key('invite')));
    await tester.pumpAndSettle();
    expect(find.text('Please enter your username'), findsOneWidget);

    await tester.enterText(find.widgetWithText(TextField, 'Username'), 'alice');
    await tester.tap(find.byKey(const Key('invite')));
    await tester.pumpAndSettle();
    expect(find.text('Join with an invite code'), findsOneWidget);

    // passwords which differ are caught before anything is sent
    await tester.enterText(find.byKey(const Key('code')), 'k9fw-h7vz-279p');
    await tester.enterText(
        find.byKey(const Key('newPassword')), 'alice password');
    await tester.enterText(find.byKey(const Key('again')), 'alice passwrod');
    await tester.tap(find.text('Join'));
    await tester.pumpAndSettle();
    expect(find.byKey(const Key('problem')), findsOneWidget);
    verifyNever(() => api.acceptInvite(any(), any(), any()));

    await tester.enterText(find.byKey(const Key('again')), 'alice password');
    await tester.tap(find.text('Join'));
    // the spinner turns behind the recovery code, so it never settles
    await tester.pump();
    await tester.pump(const Duration(milliseconds: 500));
    verify(() => api.acceptInvite('alice', 'k9fw-h7vz-279p', 'alice password'))
        .called(1);

    // the recovery code is shown, and must be said to be kept
    expect(find.text('AZBE-MY9M-SKJD-AJC8-B41F-TT1H-0PXH-QST2'),
        findsOneWidget);
    final done = find.widgetWithText(FilledButton, 'Done');
    expect(tester.widget<FilledButton>(done).onPressed, isNull);
    await tester.tap(find.byKey(const Key('kept')));
    await tester.pump();
    expect(tester.widget<FilledButton>(done).onPressed, isNotNull);
    await tester.tap(done);
    // the spinner turns while it connects, so it never settles
    await tester.pump();
    await tester.pump(const Duration(milliseconds: 500));
    expect(find.text('Your recovery code'), findsNothing);

    // then it connects as usual, with the password chosen kept
    verify(() => api.checkStatus()).called(1);
    expect(find.text('Connecting...'), findsOneWidget);
    expect(
      tester
          .widget<TextField>(find.widgetWithText(TextField, 'Password'))
          .controller!
          .text,
      'alice password',
    );
  });

  testWidgets('the recovery code sets a new password', (tester) async {
    when(() => api.recover(any(), any(), any())).thenAnswer((_) async {});
    await pumpScreen(tester);
    await tester.enterText(
      find.widgetWithText(TextField, 'Server URL'),
      'http://192.0.2.1:8081',
    );
    await tester.enterText(find.widgetWithText(TextField, 'Username'), 'alice');
    await tester.tap(find.byKey(const Key('forgot')));
    await tester.pumpAndSettle();

    await tester.enterText(find.byKey(const Key('code')), 'AZBE MY9M');
    await tester.enterText(find.byKey(const Key('newPassword')), 'short');
    await tester.enterText(find.byKey(const Key('again')), 'short');
    await tester.tap(find.text('Set password'));
    await tester.pumpAndSettle();
    expect(find.textContaining('at least 8'), findsWidgets);

    await tester.enterText(find.byKey(const Key('newPassword')), 'new password');
    await tester.enterText(find.byKey(const Key('again')), 'new password');
    await tester.tap(find.text('Set password'));
    await tester.pump();
    await tester.pump(const Duration(milliseconds: 500));
    verify(() => api.recover('alice', 'AZBE MY9M', 'new password')).called(1);

    // no recovery code is shown again, and it connects
    expect(find.text('Your recovery code'), findsNothing);
    verify(() => api.checkStatus()).called(1);
  });

  testWidgets('a wrong code is reported', (tester) async {
    when(() => api.acceptInvite(any(), any(), any())).thenThrow(
        ApiException(401, 'That name and invite code do not match'));
    await pumpScreen(tester);
    await tester.enterText(
      find.widgetWithText(TextField, 'Server URL'),
      'http://192.0.2.1:8081',
    );
    await tester.enterText(find.widgetWithText(TextField, 'Username'), 'alice');
    await tester.tap(find.byKey(const Key('invite')));
    await tester.pumpAndSettle();
    await tester.enterText(find.byKey(const Key('code')), 'AAAA-AAAA-AAAA');
    await tester.enterText(
        find.byKey(const Key('newPassword')), 'alice password');
    await tester.enterText(find.byKey(const Key('again')), 'alice password');
    await tester.tap(find.text('Join'));
    await tester.pumpAndSettle();

    expect(find.text('That name and invite code do not match'), findsOneWidget);
    expect(find.text('Connect'), findsOneWidget);
    verifyNever(() => api.checkStatus());
  });

  testWidgets('a server which does not answer is reported', (tester) async {
    await pumpScreen(tester);
    await tester.enterText(
      find.widgetWithText(TextField, 'Server URL'),
      'http://192.0.2.1:8081',
    );
    await tester.tap(find.text('Connect'));
    await tester.pump();

    status.completeError(ApiException(0, 'No answer from the server'));
    await tester.pump();
    expect(find.text('No answer from the server'), findsOneWidget);
    expect(find.text('Try Demo'), findsOneWidget);
  });
}
