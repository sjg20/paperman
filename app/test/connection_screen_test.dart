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
