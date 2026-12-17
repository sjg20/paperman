import 'dart:async';
import 'dart:convert';
import 'dart:io' as io;
import 'dart:typed_data';
import 'package:http/http.dart' as http;
import 'package:http/io_client.dart';
import '../models/models.dart';
import 'demo_data.dart';

class ApiService {
  String _baseUrl;
  String? _localBaseUrl;
  String? _username;
  String? _password;
  String? _token;
  http.Client? _localClient;

  /// The client checking the server when connecting, so that the check
  /// can be given up
  http.Client? _statusClient;
  bool _statusCancelled = false;

  /// How long to wait for the server to answer when connecting
  static const connectTimeout = Duration(seconds: 10);

  ApiService({required String baseUrl, String? username, String? password})
    : _baseUrl = baseUrl.replaceAll(RegExp(r'/+$'), ''),
      _username = username,
      _password = password;

  bool _isDemo = false;
  bool get isDemo => _isDemo;

  void enableDemo() => _isDemo = true;
  void disableDemo() => _isDemo = false;

  String get baseUrl => _baseUrl;
  String? get localBaseUrl => _localBaseUrl;
  bool get isUsingLocalUrl =>
      _localBaseUrl != null && _baseUrl == _localBaseUrl;
  String? get username => _username;
  String? get password => _password;

  void updateConfig({
    required String baseUrl,
    String? localBaseUrl,
    String? username,
    String? password,
  }) {
    _baseUrl = baseUrl.replaceAll(RegExp(r'/+$'), '');
    _localBaseUrl = localBaseUrl?.replaceAll(RegExp(r'/+$'), '');
    if (_localBaseUrl != null && _localBaseUrl!.isEmpty) {
      _localBaseUrl = null;
    }
    _username = username;
    _password = password;
    _token = null;
  }

  /// Create an HTTP client that accepts TLS certificates for [host].
  ///
  /// When connecting to a local IP the server's certificate is issued
  /// for the domain name, not the IP address. This client accepts
  /// that mismatch for the specific local host only.
  http.Client _createTrustingClient(
    String host, {
    Duration? connectionTimeout,
  }) {
    final ioClient = io.HttpClient()
      ..badCertificateCallback =
          (io.X509Certificate cert, String h, int port) => h == host;
    if (connectionTimeout != null) {
      ioClient.connectionTimeout = connectionTimeout;
    }
    return IOClient(ioClient);
  }

  /// Try the local URL first; if it responds within [timeout], use it
  /// as the active base URL. Otherwise fall back to the main URL.
  Future<void> tryLocalUrl({
    Duration timeout = const Duration(milliseconds: 500),
  }) async {
    if (_localBaseUrl == null || _localBaseUrl!.isEmpty) return;
    final uri = Uri.parse('$_localBaseUrl/status');
    final client = _createTrustingClient(uri.host, connectionTimeout: timeout);
    try {
      final response = await client.get(uri, headers: _headers)
          .timeout(timeout);
      if (response.statusCode == 200) {
        _baseUrl = _localBaseUrl!;
        _localClient = client;
      } else {
        client.close();
      }
    } catch (_) {
      client.close();
      // Local URL unreachable — keep the main URL
    }
  }

  /// Create an HTTP client suitable for the current connection.
  ///
  /// Returns the certificate-trusting client when connected via the
  /// local URL, otherwise creates a default client.  Callers that
  /// need a dedicated client (e.g. for cancellation) should pass
  /// [forStreaming] = true and close it when done.
  http.Client createClient({bool forStreaming = false}) {
    if (_localClient != null && isUsingLocalUrl) {
      if (forStreaming) {
        return _createTrustingClient(Uri.parse(_baseUrl).host);
      }
      return _localClient!;
    }
    return http.Client();
  }

  /// GET [uri], logging in first if the server has accounts of its own
  /// and asks for credentials.
  Future<http.Response> _get(Uri uri, {http.Client? client}) async {
    client ??= createClient();
    var response = await client.get(uri, headers: _headers);

    if (response.statusCode == 401 && await _login(client: client)) {
      response = await client.get(uri, headers: _headers);
    }
    return response;
  }

  /// The Authorization header to send: the token from logging in to a
  /// server with accounts of its own, or else the username and password
  /// for a server behind a proxy which asks for them.
  String? get authHeader =>
      _token != null ? 'Bearer $_token' : _basicAuth;

  /// Log in to a server which has accounts of its own, with the username
  /// and password, keeping the token it gives for later requests.
  /// Returns true if it gave one.
  Future<bool> _login({http.Client? client}) async {
    if (_isDemo || _username == null || _username!.isEmpty) return false;
    final uri = Uri.parse('$_baseUrl/v1/auth/login');
    try {
      final response = await (client ?? createClient()).post(
        uri,
        headers: {'Content-Type': 'application/json'},
        body: jsonEncode({'user': _username, 'password': _password ?? ''}),
      );
      if (response.statusCode != 200) return false;
      final token = (jsonDecode(response.body) as Map<String, dynamic>)['token'];
      if (token is! String || token.isEmpty) return false;
      _token = token;
      return true;
    } catch (_) {
      return false;
    }
  }

  /// Join a server which keeps the papers encrypted, for [user] with the
  /// invite code [code], choosing [password].  Keeps the login, and the
  /// name and password for logging in again.  Returns the recovery code
  /// if the server made one, as it does for the first to join; it is
  /// never given again, so it must be shown.
  Future<String?> acceptInvite(
    String user,
    String code,
    String password,
  ) async {
    final reply = await _postLogin('/v1/auth/invite', {
      'user': user,
      'invite': code,
      'password': password,
    });
    _username = user;
    _password = password;
    final recovery = reply['recoveryCode'];
    return recovery is String && recovery.isNotEmpty ? recovery : null;
  }

  /// Set a new [password] for [user] with the recovery [code], on a server
  /// which keeps the papers encrypted, keeping the login, and the name and
  /// password for logging in again
  Future<void> recover(String user, String code, String password) async {
    await _postLogin('/v1/auth/recover', {
      'user': user,
      'recoveryCode': code,
      'password': password,
    });
    _username = user;
    _password = password;
  }

  /// Post [body] to [path], which logs in, keeping the token it gives;
  /// returns the reply, or throws an ApiException with the server's words
  Future<Map<String, dynamic>> _postLogin(
    String path,
    Map<String, String> body,
  ) async {
    final response = await createClient().post(
      Uri.parse('$_baseUrl$path'),
      headers: {
        'Content-Type': 'application/json',
        'Accept': 'application/json',
      },
      body: jsonEncode(body),
    );
    Map<String, dynamic> reply = {};
    try {
      reply = jsonDecode(response.body) as Map<String, dynamic>;
    } catch (_) {}
    if (response.statusCode == 404) {
      throw ApiException(
        404,
        'This server does not take invite or recovery codes',
      );
    }
    if (response.statusCode != 200) {
      throw ApiException(
        response.statusCode,
        reply['error'] as String? ?? 'Request failed',
      );
    }
    final token = reply['token'];
    if (token is! String || token.isEmpty) {
      throw ApiException(response.statusCode, 'The server gave no login');
    }
    _token = token;
    return reply;
  }

  String? get _basicAuth {
    if (_username != null && _username!.isNotEmpty) {
      final credentials = base64Encode(
        utf8.encode('$_username:${_password ?? ''}'),
      );
      return 'Basic $credentials';
    }
    return null;
  }

  Map<String, String> get _headers {
    final headers = <String, String>{'Accept': 'application/json'};
    final auth = authHeader;
    if (auth != null) {
      headers['Authorization'] = auth;
    }
    return headers;
  }

  Future<Map<String, dynamic>> _getJson(
    String endpoint, [
    Map<String, String>? params,
  ]) async {
    final uri = Uri.parse('$_baseUrl$endpoint').replace(
      queryParameters: params?.isNotEmpty == true ? params : null,
    );
    final response = await _get(uri);
    if (response.statusCode == 401) {
      throw ApiException(401, 'Invalid username or password');
    }
    if (response.statusCode != 200) {
      try {
        final body = jsonDecode(response.body) as Map<String, dynamic>;
        throw ApiException(
          response.statusCode,
          body['error'] as String? ?? 'Request failed',
        );
      } catch (e) {
        if (e is ApiException) rethrow;
        throw ApiException(response.statusCode, 'Request failed');
      }
    }
    return jsonDecode(response.body) as Map<String, dynamic>;
  }

  /// Upload [bytes] as a new stack called [name] in the folder [dir] of
  /// [repo], logging in first if need be. The server never overwrites a
  /// stack: one of that name already there leaves this one a new name,
  /// which is returned.
  Future<String> uploadStack({
    required String repo,
    required String dir,
    required String name,
    required List<int> bytes,
  }) async {
    final path = dir.isEmpty ? name : '$dir/$name';
    final stack = path.split('/').map(Uri.encodeComponent).join('/');
    final uri = Uri.parse(
      '$_baseUrl/v1/repos/${Uri.encodeComponent(repo)}/stacks/$stack/upload',
    );
    final client = createClient();

    Future<http.Response> post() => client.post(
      uri,
      headers: {..._headers, 'Content-Type': 'application/octet-stream'},
      body: bytes,
    );

    var response = await post();
    if (response.statusCode == 401 && await _login()) {
      response = await post();
    }

    Map<String, dynamic> body = {};
    try {
      body = jsonDecode(response.body) as Map<String, dynamic>;
    } catch (_) {}
    if (response.statusCode != 200 || body['success'] != true) {
      throw ApiException(
        response.statusCode,
        body['error'] as String? ?? 'Upload failed',
      );
    }
    return body['name'] as String? ?? name;
  }

  /// Check server status. Returns normally on success, throws on failure.
  ///
  /// A server which does not answer within [timeout], as when this device
  /// has no way to it, is given up on, as is one whose check is stopped
  /// with [cancelConnect].
  Future<void> checkStatus({Duration timeout = connectTimeout}) async {
    if (_isDemo) return;
    final uri = Uri.parse('$_baseUrl/status');
    final client = createClient(forStreaming: true);
    final http.Response response;

    _statusClient = client;
    _statusCancelled = false;
    try {
      response = await _get(uri, client: client).timeout(timeout);
    } on TimeoutException {
      throw ApiException(
        0,
        'No answer from the server in ${timeout.inSeconds} seconds: check '
        'the address, and that this device can reach it',
      );
    } catch (e) {
      if (_statusCancelled) throw ApiException(0, 'Cancelled');
      throw ApiException(0, 'Cannot reach server: $e');
    } finally {
      if (identical(_statusClient, client)) _statusClient = null;
      client.close();
    }
    if (response.statusCode == 401) {
      throw ApiException(401, 'Invalid username or password');
    }
    if (response.statusCode != 200) {
      throw ApiException(
        response.statusCode,
        'Server error ${response.statusCode}',
      );
    }
    final json = jsonDecode(response.body) as Map<String, dynamic>;
    if (json['status'] != 'running') {
      throw ApiException(0, 'Server not ready');
    }
  }

  /// Give up the check [checkStatus] is making, which then throws.
  void cancelConnect() {
    final client = _statusClient;

    if (client == null) return;
    _statusCancelled = true;
    _statusClient = null;
    client.close();
  }

  Future<List<Repository>> getRepos() async {
    if (_isDemo) return DemoData.getRepos();
    final json = await _getJson('/repos');
    return (json['repositories'] as List<dynamic>)
        .map((r) => Repository.fromJson(r as Map<String, dynamic>))
        .toList();
  }

  Future<BrowseResult> browse({String? path, String? repo}) async {
    if (_isDemo) return DemoData.browse(path: path);
    final params = <String, String>{};
    if (path != null && path.isNotEmpty) params['path'] = path;
    if (repo != null) params['repo'] = repo;
    final json = await _getJson('/browse', params);
    return BrowseResult.fromJson(json);
  }

  Future<SearchResult> search({
    required String query,
    String? repo,
    String? path,
  }) async {
    if (_isDemo) return DemoData.search(query: query);
    final params = <String, String>{'q': query};
    if (repo != null) params['repo'] = repo;
    if (path != null && path.isNotEmpty) params['path'] = path;
    final json = await _getJson('/search', params);
    return SearchResult.fromJson(json);
  }

  /// Search the text on the pages of a repository's stacks, through the
  /// server's index.  The server must be run with --index.
  Future<TextSearchResult> searchText({
    required String repo,
    required String text,
    String? path,
    int max = 100,
  }) async {
    if (_isDemo) return DemoData.searchText(text: text);
    final params = <String, String>{'text': text, 'max': max.toString()};
    if (path != null && path.isNotEmpty) params['path'] = path;
    final json = await _getJson(
      '/v1/repos/${Uri.encodeComponent(repo)}/search',
      params,
    );
    return TextSearchResult.fromJson(json);
  }

  /// Build a plain URL (no embedded credentials). Auth is handled
  /// via headers instead.
  Uri _buildUri(String endpoint, Map<String, String> params) {
    return Uri.parse('$_baseUrl$endpoint').replace(
      queryParameters: params,
    );
  }

  Uri getFileUrl({required String path, String? repo, bool asPdf = true}) {
    final params = <String, String>{'path': path};
    if (repo != null) params['repo'] = repo;
    if (asPdf) params['type'] = 'pdf';
    return _buildUri('/file', params);
  }

  Uri getThumbnailUrl({
    required String path,
    String? repo,
    int page = 1,
    String size = 'medium',
  }) {
    if (_isDemo) return Uri.parse('asset://${DemoData.thumbnailAsset(path)}');
    final params = <String, String>{
      'path': path,
      'page': page.toString(),
      'size': size,
    };
    if (repo != null) params['repo'] = repo;
    return _buildUri('/thumbnail', params);
  }

  /// Get page count for a PDF file.
  Future<int> getPageCount({required String path, String? repo}) async {
    if (_isDemo) return DemoData.getPageCount(path);
    final params = <String, String>{'path': path, 'pages': 'true'};
    if (repo != null) params['repo'] = repo;
    final json = await _getJson('/file', params);
    return json['pages'] as int;
  }

  /// Download a single page of a PDF file.
  Future<http.Response> downloadFilePage({
    required String path,
    required int page,
    String? repo,
  }) async {
    if (_isDemo) {
      final bytes = await DemoData.loadPageBytes(path);
      return http.Response.bytes(bytes, 200);
    }
    final params = <String, String>{
      'path': path,
      'page': page.toString(),
    };
    if (repo != null) params['repo'] = repo;
    final uri = Uri.parse('$_baseUrl/file').replace(queryParameters: params);
    final response = await _get(uri);
    if (response.statusCode != 200) {
      throw ApiException(response.statusCode, 'Failed to download page');
    }
    return response;
  }

  /// Download a single page with streaming progress.
  Future<Uint8List> downloadFilePageStreamed({
    required String path,
    required int page,
    String? repo,
    void Function(int received, int total)? onProgress,
  }) async {
    if (_isDemo) return DemoData.loadPageBytes(path);
    final params = <String, String>{
      'path': path,
      'page': page.toString(),
    };
    if (repo != null) params['repo'] = repo;
    final uri = Uri.parse('$_baseUrl/file').replace(queryParameters: params);

    final request = http.Request('GET', uri);
    final auth = authHeader;
    if (auth != null) {
      request.headers['Authorization'] = auth;
    }

    final client = createClient(forStreaming: true);
    try {
      final streamed = await client.send(request);
      if (streamed.statusCode != 200) {
        throw ApiException(streamed.statusCode, 'Failed to download page');
      }

      final total = streamed.contentLength ?? -1;
      final chunks = <List<int>>[];
      var received = 0;

      await for (final chunk in streamed.stream) {
        chunks.add(chunk);
        received += chunk.length;
        if (onProgress != null) {
          onProgress(received, total);
        }
      }

      final bytes = Uint8List(received);
      var offset = 0;
      for (final chunk in chunks) {
        bytes.setRange(offset, offset + chunk.length, chunk);
        offset += chunk.length;
      }
      return bytes;
    } finally {
      client.close();
    }
  }

  /// Download a file and return its bytes.
  Future<http.Response> downloadFile({
    required String path,
    String? repo,
    bool asPdf = true,
  }) async {
    if (_isDemo) {
      final bytes = await DemoData.loadPageBytes(path);
      return http.Response.bytes(bytes, 200);
    }
    final params = <String, String>{'path': path};
    if (repo != null) params['repo'] = repo;
    if (asPdf) params['type'] = 'pdf';
    final uri = Uri.parse('$_baseUrl/file').replace(queryParameters: params);
    final response = await _get(uri);
    if (response.statusCode != 200) {
      throw ApiException(response.statusCode, 'Failed to download file');
    }
    return response;
  }

  /// Download a complete file with streaming progress.
  ///
  /// If [client] is provided it is used for the request (and the
  /// caller is responsible for closing it).  Otherwise a new client
  /// is created and closed when the download finishes.
  Future<Uint8List> downloadFileStreamed({
    required String path,
    String? repo,
    bool asPdf = true,
    http.Client? client,
    void Function(int received, int total)? onProgress,
  }) async {
    if (_isDemo) return DemoData.loadPageBytes(path);
    final params = <String, String>{'path': path};
    if (repo != null) params['repo'] = repo;
    if (asPdf) params['type'] = 'pdf';
    final uri =
        Uri.parse('$_baseUrl/file').replace(queryParameters: params);

    final request = http.Request('GET', uri);
    final auth = authHeader;
    if (auth != null) {
      request.headers['Authorization'] = auth;
    }

    final ownClient = client == null;
    final c = client ?? createClient(forStreaming: true);
    try {
      final streamed = await c.send(request);
      if (streamed.statusCode != 200) {
        throw ApiException(
            streamed.statusCode, 'Failed to download file');
      }

      final total = streamed.contentLength ?? -1;
      final chunks = <List<int>>[];
      var received = 0;

      await for (final chunk in streamed.stream) {
        chunks.add(chunk);
        received += chunk.length;
        if (onProgress != null) {
          onProgress(received, total);
        }
      }

      final bytes = Uint8List(received);
      var offset = 0;
      for (final chunk in chunks) {
        bytes.setRange(offset, offset + chunk.length, chunk);
        offset += chunk.length;
      }
      return bytes;
    } finally {
      if (ownClient) c.close();
    }
  }

  /// Poll conversion progress for a file.
  ///
  /// Returns a map with `converting` (bool) and, when true,
  /// `page` and `total` (ints).  Returns null on error.
  Future<Map<String, dynamic>?> getConvertProgress({
    required String path,
    String? repo,
  }) async {
    if (_isDemo) return null;
    final params = <String, String>{
      'path': path,
      'type': 'pdf',
      'progress': 'true',
    };
    if (repo != null) params['repo'] = repo;
    final uri =
        Uri.parse('$_baseUrl/file').replace(queryParameters: params);
    try {
      final response = await _get(uri);
      if (response.statusCode != 200) return null;
      return jsonDecode(response.body) as Map<String, dynamic>;
    } catch (_) {
      return null;
    }
  }
}

class ApiException implements Exception {
  final int statusCode;
  final String message;

  ApiException(this.statusCode, this.message);

  @override
  String toString() => 'ApiException($statusCode): $message';
}
