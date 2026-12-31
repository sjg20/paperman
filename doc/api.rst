Paperman Search Server API Documentation
========================================

Overview
--------

The Paperman Search Server provides a REST API for searching, listing,
and retrieving files from paper repositories. It supports on-the-fly PDF
conversion from various formats.

**Base URL**: ``http://localhost:8080``

**Version**: 1.0

All endpoints use the ``GET`` HTTP method and return JSON responses
(except file downloads which return the file content).

Authentication
--------------

The server supports **optional API key authentication** via the
``X-API-Key`` header.

Enabling Authentication
~~~~~~~~~~~~~~~~~~~~~~~

Set the ``PAPERMAN_API_KEY`` environment variable when starting the
server:

.. code:: bash

   export PAPERMAN_API_KEY="your-secret-key-here"
   ./paperman-server /path/to/repository

Or with systemd:

.. code:: bash

   # Edit /etc/systemd/system/paperman-server.service
   [Service]
   Environment="PAPERMAN_API_KEY=your-secret-key-here"

Using Authentication
~~~~~~~~~~~~~~~~~~~~

Once enabled, all endpoints (except ``/status``) require the API key:

.. code:: bash

   # Without API key - fails
   curl http://localhost:8080/search?q=test
   # Response: {"error":"Invalid or missing API key...","success":false}

   # With API key - works
   curl -H "X-API-Key: your-secret-key-here" http://localhost:8080/search?q=test

Authentication Behavior
~~~~~~~~~~~~~~~~~~~~~~~

-  **Disabled by default**: If ``PAPERMAN_API_KEY`` is not set, no
   authentication is required
-  **Status endpoint exempt**: ``/status`` always works without
   authentication (for health checks)
-  **All other endpoints protected**: When enabled, ``/search``,
   ``/list``, ``/file``, ``/repos`` require valid API key
-  **401 Unauthorized**: Invalid or missing API key returns HTTP 401
   with JSON error

**Security Note**: Always use HTTPS (SSL/TLS) when accessing the server
over a network to prevent API key interception.

Per-User Accounts (v1)
~~~~~~~~~~~~~~~~~~~~~~

The server also supports per-user accounts managed via the
``paperman-server`` CLI.  Once any user is registered, authentication is
enforced for non-status endpoints even if ``PAPERMAN_API_KEY`` is unset.

Manage users:

.. code:: bash

   paperman-server useradd alice            # prompts for password
   paperman-server passwd alice             # change password
   paperman-server userdel alice
   paperman-server usermod alice --repos work,personal   # 'all' for unrestricted
   paperman-server userlist

Accounts live in ``~/.config/paperman-server/users.json`` (0600).  The
CLI subcommands above are the supported way to edit it, but the format
is plain JSON so it can also be read or restored from a backup:

.. code:: json

   {
     "alice": {
       "hash": "pbkdf2-sha256$200000$<salt-b64>$<hash-b64>",
       "repos": [],
       "admin": false
     },
     "bob": {
       "hash": "pbkdf2-sha256$200000$<salt-b64>$<hash-b64>",
       "repos": ["work", "personal"],
       "admin": false
     }
   }

Top-level keys are user names.  Each record has:

-  ``hash`` — ``pbkdf2-sha256$<iters>$<salt-b64>$<hash-b64>``.  The
   salt is 16 random bytes; the derived key is 32 bytes; both are
   standard base64.  ``<iters>`` is the PBKDF2 iteration count used
   when the password was set, so old hashes keep verifying after the
   default is bumped.
-  ``repos`` — list of repository names this user may access.  Match
   is exact against the repository directory's basename.  An empty
   list means "all repositories".
-  ``admin`` — reserved for future use; currently ignored.

The server reads the file again whenever it changes, so ``useradd``,
``passwd``, ``userdel`` and edits by hand take effect at the next request,
without a restart.  A file which cannot be read is reported in the log
and ignored: the server keeps the users it read before, rather than
taking a broken file as having no users and turning authentication off.

To obtain a bearer token, POST to ``/v1/auth/login``:

.. code:: bash

   curl -X POST -H "Content-Type: application/json" \
        -d '{"user":"alice","password":"s3cret"}' \
        http://localhost:8080/v1/auth/login
   # {"token":"...","user":"alice","expiry":"2026-07-01T..."}

Then pass the token in subsequent requests:

.. code:: bash

   curl -H "Authorization: Bearer <token>" http://localhost:8080/repos

Tokens last 30 days and survive a restart of the server: they are kept
in ``tokens.json`` beside ``users.json``, readable only by the server's
user, which holds a SHA-256 hash of each token rather than the token
itself.  Changing a user's password with ``passwd``, or deleting the user,
ends that user's logins at once; other users stay logged in.
``X-API-Key`` continues to work in parallel and bypasses per-user repo
gating.

Common Response Format
----------------------

Success Response
~~~~~~~~~~~~~~~~

.. code:: json

   {
     "success": true,
     "data": "...",
     "count": 0
   }

Error Response
~~~~~~~~~~~~~~

.. code:: json

   {
     "success": false,
     "error": "Error message description"
   }

Endpoints
---------

1. Server Status
~~~~~~~~~~~~~~~~

Get the current server status and repository information.

**Endpoint**: ``GET /status``

**Parameters**: None

**Response**:

.. code:: json

   {
     "status": "running",
     "repository": "/path/to/repository"
   }

**Example**:

.. code:: bash

   curl http://localhost:8080/status

--------------

1a. Server Status (v1)
~~~~~~~~~~~~~~~~~~~~~~

Versioned status endpoint for the new ``/v1/`` API.  Returns the API
version, a stable per-server UUID (``serverId``) that clients should use
to key their local caches, and a list of optional features the server
supports.  Auth-free so clients can probe before they have a token.

**Endpoint**: ``GET /v1/status``

**Parameters**: None

**Response**:

.. code:: json

   {
     "status": "running",
     "apiVersion": "1",
     "serverId": "f6a8e7c4-2c4b-4d5e-9aab-23a1b9d0e7f0",
     "version": "<server build version>",
     "features": [],
     "thumbnails": 2
   }

``thumbnails`` is raised whenever the server makes its thumbnails
differently, so that a client which keeps them does not use those made
before.

When the server reads the pages of its stacks (``--read-pages``), a
``reading`` object shows how far it has got with each repository:

.. code:: json

   "reading": {
     "papers": {"scanning": false, "pending": 120, "stacks": 4031,
                "pages": 9233, "written": 3870}
   }

``scanning`` is true while the server looks through the repository for
stacks to read, ``pending`` counts the stacks waiting to be read or
being read, and ``stacks``, ``pages`` and ``written`` count the stacks
looked at, the pages read and the stacks given words since the server
started. Each stack given words is announced on the event stream as an
``annotations`` change.

When the server indexes the text on the pages (``--index``), an
``indexing`` object shows how far it has got:

.. code:: json

   "indexing": {
     "papers": {"syncing": true, "ready": false, "done": 12000,
                "total": 49661}
   }

``syncing`` is true while the server looks through the repository for
stacks which have changed, ``done`` and ``total`` count the stacks
looked at so far and to look at, and ``ready`` is true once it has
looked through the whole repository.  Such a server lists
``textSearch`` in ``features``; see *Text Search (v1)* below.

**Example**:

.. code:: bash

   curl http://localhost:8080/v1/status

--------------

1b. Login (v1)
~~~~~~~~~~~~~~

Exchange a username and password for a bearer token.  See the
*Per-User Accounts (v1)* section above for how to manage accounts.

**Endpoint**: ``POST /v1/auth/login``

**Body** (JSON):

.. code:: json

   {"user": "alice", "password": "s3cret"}

**Response** (200):

.. code:: json

   {
     "token": "<opaque bearer token>",
     "user": "alice",
     "expiry": "2026-07-01T12:34:56"
   }

**Errors**: 400 (missing fields), 401 (bad credentials).  Tokens
survive a restart of the server, but not a change of the user's password.

--------------

1c. Joining and Recovering (encrypted papers)
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

A server run with ``--vault`` keeps the papers encrypted (see the server
guide). Its ``/v1/status`` lists ``encrypted``, ``invite``, ``recover``
and ``password`` among the features, and says ``"locked": true`` while
the papers are locked. Logging in is as above, and also unlocks them;
so does any request with a token, apart from an event stream. These log
in too, answering as ``/v1/auth/login`` does:

``POST /v1/auth/invite`` - join with an invite code, choosing a password:

.. code:: json

   {"user": "alice", "invite": "K9FW-H7VZ-279P", "password": "a new password"}

The first to join is also given ``"recoveryCode"``, which is never shown
again.

``POST /v1/auth/recover`` - set a new password with the recovery code,
ending the user's other logins:

.. code:: json

   {"user": "alice", "recoveryCode": "AZBE-MY9M-...", "password": "a new password"}

``POST /v1/auth/password`` - change the password, with a token; this
ends the user's other logins, and returns a new token:

.. code:: json

   {"password": "the old password", "newPassword": "a new password"}

**Errors**: 400 (a password of fewer than 8 characters), 401 (the wrong
code or password), 409 (someone invited later joining while the papers
are locked: someone who has joined must connect first).

--------------

2. List Repositories
~~~~~~~~~~~~~~~~~~~~

Get a list of all configured repositories.

**Endpoint**: ``GET /repos``

**Parameters**: None

**Response**:

.. code:: json

   {
     "success": true,
     "count": 2,
     "repositories": [
       {
         "path": "/home/user/papers",
         "name": "papers",
         "exists": true
       },
       {
         "path": "/home/user/archive",
         "name": "archive",
         "exists": true
       }
     ]
   }

**Example**:

.. code:: bash

   curl http://localhost:8080/repos

--------------

3. Search Files
~~~~~~~~~~~~~~~

Search for files matching a pattern in the repository.

**Endpoint**: ``GET /search``

**Parameters**:

+---------+------+-------+------+-------------------------------------+
| Pa      | Type | Req   | Def  | Description                         |
| rameter |      | uired | ault |                                     |
+=========+======+=======+======+=====================================+
| ``q``   | st   | Yes   | -    | Search pattern (partial filename    |
|         | ring |       |      | match)                              |
+---------+------+-------+------+-------------------------------------+
| `       | st   | No    | F    | Repository name to search in        |
| `repo`` | ring |       | irst |                                     |
+---------+------+-------+------+-------------------------------------+
| `       | st   | No    | Root | Directory path to search in         |
| `path`` | ring |       |      | (relative to root)                  |
+---------+------+-------+------+-------------------------------------+
| ``recu  | boo  | No    | f    | Search subdirectories               |
| rsive`` | lean |       | alse |                                     |
+---------+------+-------+------+-------------------------------------+

**Response**:

.. code:: json

   {
     "success": true,
     "pattern": "invoice",
     "path": "/home/user/papers",
     "count": 3,
     "files": [
       {
         "name": "invoice-2023-01.pdf",
         "path": "invoices/invoice-2023-01.pdf",
         "size": 45632,
         "modified": "2023-01-15T10:30:00"
       },
       {
         "name": "invoice-2023-02.pdf",
         "path": "invoices/invoice-2023-02.pdf",
         "size": 52441,
         "modified": "2023-02-12T14:22:00"
       }
     ]
   }

**Examples**:

.. code:: bash

   # Basic search
   curl "http://localhost:8080/search?q=invoice"

   # Search in specific repository
   curl "http://localhost:8080/search?q=invoice&repo=papers"

   # Search in subdirectory
   curl "http://localhost:8080/search?q=report&path=2023"

   # Recursive search
   curl "http://localhost:8080/search?q=contract&recursive=true"

**Notes**: - Pattern matching is case-insensitive - Searches for partial
filename matches - Only returns files with supported extensions (.max,
.pdf, .jpg, .tiff)

--------------

4. List Directory Contents
~~~~~~~~~~~~~~~~~~~~~~~~~~

List all files in a specific directory.

**Endpoint**: ``GET /list``

**Parameters**:

+--------+------+--------+-------+------------------------------------+
| Par    | Type | Re     | De    | Description                        |
| ameter |      | quired | fault |                                    |
+========+======+========+=======+====================================+
| ``     | st   | No     | Root  | Directory path (relative to        |
| path`` | ring |        |       | repository)                        |
+--------+------+--------+-------+------------------------------------+
| ``     | st   | No     | First | Repository name                    |
| repo`` | ring |        |       |                                    |
+--------+------+--------+-------+------------------------------------+

**Response**:

.. code:: json

   {
     "success": true,
     "path": "invoices",
     "count": 5,
     "files": [
       {
         "name": "invoice-2023-01.pdf",
         "path": "invoices/invoice-2023-01.pdf",
         "size": 45632,
         "modified": "2023-01-15T10:30:00"
       },
       {
         "name": "invoice-2023-02.pdf",
         "path": "invoices/invoice-2023-02.pdf",
         "size": 52441,
         "modified": "2023-02-12T14:22:00"
       }
     ]
   }

**Examples**:

.. code:: bash

   # List root directory
   curl "http://localhost:8080/list"

   # List subdirectory
   curl "http://localhost:8080/list?path=invoices"

   # List in specific repository
   curl "http://localhost:8080/list?path=2023&repo=archive"

--------------

5. Get File Content
~~~~~~~~~~~~~~~~~~~

Retrieve a file’s content, optionally converting it to PDF.

**Endpoint**: ``GET /file``

**Parameters**:

+-----------+------+-------+-----------+------------------------------------+
| Parameter | Type | Req   | Default   | Description                        |
|           |      | uired |           |                                    |
+===========+======+=======+===========+====================================+
| ``path``  | str  | Yes   | -         | File path (relative to repository) |
|           | ing  |       |           |                                    |
+-----------+------+-------+-----------+------------------------------------+
| ``repo``  | str  | No    | First     | Repository name                    |
|           | ing  |       |           |                                    |
+-----------+------+-------+-----------+------------------------------------+
| ``type``  | str  | No    | ``orig    | Output type: ``original`` or       |
|           | ing  |       | inal``    | ``pdf``                            |
+-----------+------+-------+-----------+------------------------------------+
| ``page``  | int  | No    | 0         | Extract a single page from a PDF   |
|           |      |       |           | (1-based). Returns a standalone    |
|           |      |       |           | single-page PDF.                   |
+-----------+------+-------+-----------+------------------------------------+
| ``pages`` | str  | No    | -         | Set to ``true`` to return the page |
|           | ing  |       |           | count as JSON instead of file      |
|           |      |       |           | content. PDF files only.           |
+-----------+------+-------+-----------+------------------------------------+

**Response**: - **Success**: Binary file content with appropriate
``Content-Type`` header - **Error**: JSON error response

When ``pages=true`` is given, the response is JSON:

.. code:: json

   {
     "success": true,
     "pages": 5
   }

When ``page=N`` is given, the response is a single-page PDF
(``application/pdf``). Extracted pages are cached in
``/tmp/paperman-pages/`` with the same 7-day expiry as thumbnails.

**Content-Type Headers**: - ``.pdf`` → ``application/pdf`` - ``.jpg``,
``.jpeg`` → ``image/jpeg`` - ``.tif``, ``.tiff`` → ``image/tiff`` -
``.max`` → ``application/octet-stream`` - PDF conversion →
``application/pdf``

**Examples**:

.. code:: bash

   # Download original file
   curl "http://localhost:8080/file?path=invoice.pdf" -o invoice.pdf

   # Download from specific repository
   curl "http://localhost:8080/file?path=document.pdf&repo=archive" -o document.pdf

   # Convert JPEG to PDF on-the-fly
   curl "http://localhost:8080/file?path=scan.jpg&type=pdf" -o scan.pdf

   # Convert .max file to PDF
   curl "http://localhost:8080/file?path=document.max&type=pdf" -o document.pdf

   # Get page count for a PDF
   curl "http://localhost:8080/file?path=document.pdf&pages=true"

   # Download just page 1 (for fast initial display)
   curl "http://localhost:8080/file?path=document.pdf&page=1" -o page1.pdf

**PDF Conversion**: - Supports: ``.max``, ``.jpg``, ``.jpeg``, ``.tif``,
``.tiff`` - Conversion timeout: 30 seconds - Uses paperman’s built-in
conversion engine - Maintains image quality and metadata

**Error Responses**:

.. code:: json

   // File not found
   {
     "success": false,
     "error": "File not found"
   }

   // Invalid path (directory traversal attempt)
   {
     "success": false,
     "error": "Invalid file path"
   }

   // Conversion failed
   {
     "success": false,
     "error": "PDF conversion failed: <error details>"
   }

   // Conversion timeout
   {
     "success": false,
     "error": "PDF conversion timed out (30s limit)"
   }

--------------

Supported File Types
--------------------

The server handles the following file types:

+----------------+-------------------------+---------------+------------+
| Extension      | Description             | PDF           | Direct     |
|                |                         | Conversion    | View       |
+================+=========================+===============+============+
| ``.max``       | Paperman format         | ✅            | ❌         |
+----------------+-------------------------+---------------+------------+
| ``.pdf``       | PDF document            | N/A           | ✅         |
+----------------+-------------------------+---------------+------------+
| ``.jpg``,      | JPEG image              | ✅            | ✅         |
| ``.jpeg``      |                         |               |            |
+----------------+-------------------------+---------------+------------+
| ``.tif``,      | TIFF image              | ✅            | ✅         |
| ``.tiff``      |                         |               |            |
+----------------+-------------------------+---------------+------------+

--------------

Error Codes
-----------

+--------+------------------------+-----------------------------------+
| HTTP   | Description            | Common Causes                     |
| Code   |                        |                                   |
+========+========================+===================================+
| 200    | OK                     | Request successful                |
+--------+------------------------+-----------------------------------+
| 400    | Bad Request            | Invalid path, missing parameters  |
+--------+------------------------+-----------------------------------+
| 401    | Unauthorized           | Invalid or missing API key        |
+--------+------------------------+-----------------------------------+
| 404    | Not Found              | File/endpoint not found           |
+--------+------------------------+-----------------------------------+
| 405    | Method Not Allowed     | Non-GET request                   |
+--------+------------------------+-----------------------------------+
| 500    | Internal Server Error  | Conversion failed, file read      |
|        |                        | error                             |
+--------+------------------------+-----------------------------------+
| 501    | Not Implemented        | Unsupported conversion            |
|        |                        | (deprecated)                      |
+--------+------------------------+-----------------------------------+

--------------

CORS
----

All endpoints include CORS headers:

::

   Access-Control-Allow-Origin: *

This allows web applications from any origin to access the API.

--------------

Compression
-----------

A JSON or text response of more than a few hundred bytes, such as a
folder's listing, is compressed with gzip when the request accepts that,
with an ``Accept-Encoding`` header which includes ``gzip``. The response
then has ``Content-Encoding: gzip``. Qt's and Dart's HTTP clients send
that header and undo the compression themselves. Images and stacks are
compressed already, so are sent as they are.

--------------

Rate Limiting
-------------

Currently, no rate limiting is implemented. The server is designed for
trusted local or network use.

--------------

Examples
--------

JavaScript/Fetch API
~~~~~~~~~~~~~~~~~~~~

.. code:: javascript

   const API_KEY = 'your-secret-key-here';  // Set if authentication is enabled

   // Search for files
   fetch('http://localhost:8080/search?q=invoice', {
     headers: {
       'X-API-Key': API_KEY  // Include if auth enabled
     }
   })
     .then(response => response.json())
     .then(data => {
       console.log(`Found ${data.count} files`);
       data.files.forEach(file => {
         console.log(`- ${file.name} (${file.size} bytes)`);
       });
     });

   // Download a file
   fetch('http://localhost:8080/file?path=document.pdf', {
     headers: {
       'X-API-Key': API_KEY
     }
   })
     .then(response => response.blob())
     .then(blob => {
       const url = URL.createObjectURL(blob);
       const a = document.createElement('a');
       a.href = url;
       a.download = 'document.pdf';
       a.click();
     });

   // Convert to PDF
   fetch('http://localhost:8080/file?path=scan.jpg&type=pdf', {
     headers: {
       'X-API-Key': API_KEY
     }
   })
     .then(response => response.blob())
     .then(blob => {
       const url = URL.createObjectURL(blob);
       window.open(url, '_blank');
     });

Python
~~~~~~

.. code:: python

   import requests

   API_KEY = 'your-secret-key-here'  # Set if authentication is enabled
   headers = {'X-API-Key': API_KEY}  # Include if auth enabled

   # Search for files
   response = requests.get('http://localhost:8080/search',
                          params={'q': 'invoice'},
                          headers=headers)
   data = response.json()
   print(f"Found {data['count']} files")

   # Download a file
   response = requests.get('http://localhost:8080/file',
                          params={'path': 'document.pdf'},
                          headers=headers)
   with open('document.pdf', 'wb') as f:
       f.write(response.content)

   # Convert to PDF
   response = requests.get('http://localhost:8080/file',
                          params={'path': 'scan.jpg', 'type': 'pdf'},
                          headers=headers)
   with open('scan.pdf', 'wb') as f:
       f.write(response.content)

cURL
~~~~

.. code:: bash

   # Set API key if authentication is enabled
   API_KEY="your-secret-key-here"

   # Get server status (no auth required)
   curl http://localhost:8080/status

   # Search files (with auth)
   curl -H "X-API-Key: $API_KEY" "http://localhost:8080/search?q=invoice" | jq

   # List directory (with auth)
   curl -H "X-API-Key: $API_KEY" "http://localhost:8080/list?path=2023" | jq

   # Download file (with auth)
   curl -H "X-API-Key: $API_KEY" "http://localhost:8080/file?path=document.pdf" -o document.pdf

   # Convert to PDF (with auth)
   curl -H "X-API-Key: $API_KEY" "http://localhost:8080/file?path=scan.jpg&type=pdf" -o scan.pdf

   # Pretty print JSON response (with auth)
   curl -s -H "X-API-Key: $API_KEY" http://localhost:8080/repos | jq .

--------------

6. Mutation API (v1)
~~~~~~~~~~~~~~~~~~~~

The ``/v1/`` namespace adds write operations, used by the desktop
client when a repository is remote.  All are ``POST`` requests with a
JSON body (unless noted) to paths of the form::

   /v1/repos/{repo}/stacks/{path}{verb}

where ``{path}`` is the stack's percent-encoded repo-relative path.
Authentication follows the same rules as the read API; the per-user
repository allowlist is enforced.  Every response carries
``{"success": true|false}`` plus the fields shown.

``/rename``
   Body ``{"newName": ..., "autoRename": true}``.  Renames the stack
   within its directory; with ``autoRename`` a colliding name gets
   ``_1``, ``_2``... appended.  Returns ``{"name"}`` with the final
   name.

``/pages/{n}/rename``
   Body ``{"newName": ...}``.  Renames 1-based page ``n``.

``/move``
   Body ``{"destDir": ..., "copy": false}``.  Moves (or copies) the
   stack to another directory in the same repository; ``destDir`` is
   repo-relative and ``""`` means the root.  The shared trash
   directory ``.maxview-trash`` is created on demand; any other
   destination must exist.  Returns ``{"name"}``.

``/delete``
   Removes the file outright (no trash).

``/annotations``
   Body with any subset of ``author``/``title``/``keywords``/
   ``notes``/``ocr``.  Writes the fields into the stack's annotation
   block.

``/crop``
   Body ``{"page": n, "area": [left, top, width, height]}``.  Crops
   the page (1-based), or every page if ``page`` is absent or below
   1.  ``area`` gives the part to keep, each value a proportion of
   the page from 0 to 1, as the page is shown.  Without ``area``,
   each page is fitted to what is printed on it.  A PDF has its
   ``/CropBox`` set, and a ``.max`` page keeps the part to show, both
   leaving the whole page in the file.  With ``"whole": true`` the
   area is of the whole page, as it is in the file, and replaces the
   crop a ``.max`` page has, which may show more of it than before;
   without ``area`` all of it is shown, which uncrops it.  A server
   which takes ``whole`` lists ``recrop`` in ``features``.  Returns
   ``{"undoId"}``, an opaque token for ``/uncrop``, which like the
   one from ``/pages/delete`` does not survive a server restart.

``/uncrop``
   Body ``{"undoId": ...}``.  Puts back the pages changed by the
   matching ``/crop``.  An unknown or already-redeemed token is
   ``410 Gone``.

``/pages/delete``
   Body ``{"pages": [n, ...]}`` (1-based).  Removes the pages and
   keeps the recovery data server-side.  Returns ``{"undoId"}``, an
   opaque token for ``/pages/undelete``.  Tokens do not survive a
   server restart, so treat the undo as best-effort.

``/pages/undelete``
   Body ``{"undoId": ...}``.  Restores the pages removed by the
   matching ``/pages/delete``.  An unknown or already-redeemed token
   is ``410 Gone``.

``/unstack``
   Body ``{"pagenum": n, "pagecount": k, "remove": true,
   "newName": ...}``.  Splits ``k`` pages starting at 1-based ``n``
   into a new stack in the same directory, removing them from the
   source when ``remove`` is set.  Returns ``{"name"}``.

``/stack``
   Body ``{"sources": [path, ...], "insertPage": n}``.  Appends the
   pages of each source stack into the target at 1-based
   ``insertPage`` (absent means the end) and deletes the source
   files.  All stacks must be the same type.

``/duplicate``
   Copies the stack's file within its directory under a fresh name.
   With a body of ``{"type", "oddEven"}``, it instead makes a new stack
   of that type (``pdf``, ``max`` or ``jpeg``; the stack's own type if
   absent) from the odd (``1``), even (``2``) or all (``3``) pages,
   beside the original and named after it with ``_copy``.  Returns
   ``{"name"}``.

``/unfold``
   Unfolds a booklet: each page is split down the middle and the halves
   put in reading order, in a new ``.max`` stack beside it, named after
   it with ``_unfold``.  Returns ``{"name"}``.

A server which does these lists ``convert`` in ``features``.

``/upload``
   The raw request body is the whole file's bytes (e.g. a stack
   scanned on a client).  Never overwrites unless ``?overwrite=true``
   is given (used for the shared ``.paperdesk`` desk file): a name
   clash gets a fresh name.  Returns ``{"name", "etag"}``.  A
   ``.paperdesk`` is merged with the server's, as described in *Stack
   Layout (v1)* below.

``/pages/{n}/ocr``
   Renders 1-based page ``n``, runs the server's OCR engine
   (tesseract) over it and returns ``{"text"}``.  A ``.max`` stack keeps
   the page's words, with where each is, with the page, and the reply
   also has them as ``"words"``: ``{"v": 1, "w", "h", "words": [[left,
   top, width, height, conf, line, para, text], ...]}``, in the image's
   pixels.  Other stacks have the text stored in their ``ocr``
   annotation.  ``501`` when no engine is installed on the server.

``/read``
   Asks the server's background reader (``--read-pages``) to read the
   pages of the stack which have not been read, before its other
   stacks, and returns ``202`` at once; the words arrive as a change to
   the stack.  ``501`` when the server does not read pages.  Such a
   server lists ``readPages`` in ``features``.

PDFs which the server makes of a stack or a page have the words read
from each page as an invisible layer of text, so they can be searched.

Whole-file downloads via ``/file`` carry an ``ETag`` header (size and
mtime).  A request with ``If-None-Match`` returns ``304 Not Modified``
when the tag still matches, so clients can revalidate cached copies
cheaply.

7. Change Events (v1)
~~~~~~~~~~~~~~~~~~~~~

**Endpoint**: ``GET /v1/repos/{repo}/events``

A long-lived ``text/event-stream`` response.  Every successful
mutation in the repository sends a frame::

   event: stackChanged
   data: {"repo": ..., "op": ..., "path": ..., "name": ..., "origin": ...}

``op`` is the operation (``rename``, ``move``, ``delete``,
``transform``, ``crop``, ``annotations``, ``pagesDeleted``, ``pagesRestored``,
``unstack``, ``stack``, ``duplicate``, ``upload``), ``name`` the
resulting name where one exists, and ``origin`` echoes the
``X-Client-Id`` header of the originating request so a client can
ignore its own changes.  Moves on a folder's desk send a
``layoutChanged`` frame instead; see *Stack Layout (v1)* below.  Behind
nginx the events path needs
``proxy_buffering off`` and a long ``proxy_read_timeout``.

8. Pages (v1)
~~~~~~~~~~~~~

A stack can be fetched a page at a time instead of as a whole file, so
a client that wants to look at one page of a large stack need not
download all of it.  Servers that support this list ``pages`` in the
``features`` array of ``GET /v1/status``; a client should check for it
rather than probe the routes, since an older server answers them with
the same 404 it gives any unknown path.

**Endpoint**: ``GET /v1/repos/{repo}/stacks/{path}/info``

The stack's structure without any pixels: the page count, the file's
size, its annotations (keyed as for the annotations mutation) and, per
page, the image size, the size it decodes to (``trueWidth`` and
``trueHeight``, which tiling can pad beyond the image), depth, bytes,
compressed size, modification time, preview size and title.  With
``?text=1`` each page also carries its text, which is omitted by default
because it can be large: the words read from the page by OCR, or else
the text the file itself has for it, and an empty string for a page with
neither (see :doc:`text-search`).

.. code:: json

   {
     "success": true,
     "pagecount": 276,
     "size": 75133216,
     "annotations": {"author": "Simon", "keywords": "tax"},
     "pages": [
       {"page": 1, "width": 2200, "height": 2544,
        "trueWidth": 2200, "trueHeight": 2544, "bpp": 24,
        "bytes": 22387200, "compressed": 829408,
        "modified": "2026-09-10T20:50:04",
        "previewWidth": 91, "previewHeight": 106,
        "title": "10_September_2026"}
     ]
   }

**Endpoint**: ``GET /v1/repos/{repo}/stacks/{path}/pages/{n}``

Page ``n`` (1-based) of the stack as a ``.max`` file holding just that
page, with the compression it has on disk, as ``application/octet-
stream``.  A page past the end is a 404.  The page is extracted into a
temporary file and removed once sent; the stack on disk is untouched.

Together these let a client lay a stack out from ``/info`` alone (the
desktop draws its thumbnails from ``/thumbnail``) and fetch each page
only when it is shown.  Opening the stack above and viewing its first
ten pages costs about 1 MB rather than 75 MB.

9. Text Search (v1)
~~~~~~~~~~~~~~~~~~~

A server started with ``--index`` keeps an index of the text on the
pages of its stacks (what OCR read, or a PDF's own text) and lists
``textSearch`` in the ``features`` array of ``GET /v1/status``.

**Endpoint**: ``GET /v1/repos/{repo}/search?text=...``

**Parameters**:

-  ``text`` (required): the words to find, as a user types them.  Each
   word must be on the page; the last may be the start of a longer
   word.  Nothing in it is taken as query syntax
-  ``path`` (optional): a folder in the repository to search in,
   including its subfolders
-  ``max`` (optional): the most stacks to return, 100 by default and
   at most 1000

The stacks with all the words on a page, best first, each once, at
the page (1-based) which matches best, with the words around the match
(each match in ``<b>`` and ``</b>``):

.. code:: json

   {
     "success": true,
     "complete": true,
     "results": [
       {"path": "bills/water.max", "page": 3,
        "snippet": "...quarterly <b>water</b> bill for the..."}
     ]
   }

``complete`` is false while the index is first being built, when it may
lack some stacks.  The trash and hidden folders are left out.  A
repository the server does not index is a 404.

10. Stack Layout (v1)
~~~~~~~~~~~~~~~~~~~~~

Where each stack sits on a folder's desk is kept in the folder's
``.paperdesk`` file, the same file a desktop keeps for a folder on its own
disk.  A server which keeps it up to date lists ``layout`` in
``features``:

- A stack which arrives in a folder, by an upload, a move or copy, a
  duplicate or an unstacked page, is placed after the others there, as a
  desktop places one.  The server cannot measure names as a desktop does,
  so it estimates how wide each is.
- A renamed stack keeps its place, and one which leaves the folder leaves
  the layout.
- A stack put in the folder without the server, such as on its disk, is
  placed when the folder is next listed.

``GET /browse`` gives each stack's position, in the desk's pixels, as
``x`` and ``y``:

.. code:: json

   {"name": "water.max", "path": "bills/water.max", "size": 81234,
    "modified": "2026-10-01T09:12:00", "x": 165, "y": 35}

Each folder it lists says, as ``folders``, whether there are folders in
it, so that a desktop's folder tree shows an arrow only on a folder which
can be opened. An older server leaves it out:

.. code:: json

   {"name": "2026", "path": "bills/2026", "count": 12, "folders": false}

Each stack it lists gives, once the server has read it, ``pages``, how
many pages it has, and ``titles``, the title of each page which has one,
keyed by the page's number from 1. A page not in ``titles`` has no title
of its own, and a desktop shows it as ``Page`` and its number, so a
stack can show the title of the page it is turned to before any of it is
fetched. The server reads its stacks in the background, so a listing
leaves both out for a stack not read yet. An older server leaves out
``titles``:

.. code:: json

   {"name": "minutes.max", "path": "club/minutes.max", "size": 92310,
    "modified": "2026-02-08T12:47:33", "pages": 2,
    "titles": {"1": "Annual meeting"}}

A desktop uploads the whole ``.paperdesk`` with ``/upload?overwrite=true``
as it last read it.  The server takes the position of each stack the
upload mentions and keeps the stacks it does not, such as one which
arrived after the desktop read the layout, and leaves out any stack no
longer in the folder.  The reply has an ``etag`` only when the upload
holds the whole layout, so a desktop which missed something fetches the
layout again rather than keep its own copy.

**Endpoint**: ``POST /v1/repos/{repo}/layout``

Puts the stacks named where the body says on the desk of the folder
``dir``, relative to the repository, leaving the others where they are.
A stack no longer in the folder, such as one another client has just
moved away, is left out:

.. code:: json

   {"dir": "bills", "stacks": [{"name": "water.max", "x": 305, "y": 35}]}

The reply is ``{"success": true, "moved": [name, ...]}``, naming the
stacks put in place.  A folder which is not there is a 404.  Each client
following the repository, other than the one which asked, hears of the
change as a frame of its own::

   event: layoutChanged
   data: {"repo": ..., "op": "layout", "path": "bills/.paperdesk",
          "dir": "bills", "stacks": [{"name": ..., "x": ..., "y": ...}],
          "origin": ...}

so a client can move the stacks itself.  ``op`` and ``path`` are there for
a client which takes every frame as a ``stackChanged``: it sees the
folder's ``.paperdesk`` change, and fetches it again.

11. Activity (v1)
~~~~~~~~~~~~~~~~~

The server keeps a record of what is done to the stacks of each
repository through it: renames, moves, deletes, stacking and unstacking,
pages turned, cropped, removed and named, uploads, copies, and text being
read. It lists ``activity`` in the ``features`` array of
``GET /v1/status``.

**Endpoint**: ``GET /v1/repos/{repo}/activity``

**Parameters**:

-  ``max`` (optional): how many entries to return, counted from the
   newest; 100 by default and at most 5000

The entries, oldest first, each as it is kept in the record (see
:doc:`activity-log` for what each key means):

.. code:: json

   {
     "success": true,
     "entries": [
       {"id": 1795732200123000, "t": "2026-11-26T22:30:00.123Z",
        "who": "user", "do": "rename",
        "path": "bills/power bill.max", "from": "bills/scan1.max"}
     ]
   }

A stack's ``path`` is as it was when the entry was made. To find where
the stack is now, follow the entries after it, as the page above
describes. A repository which the server does not hold is a 404.

A change is recorded as the user's (``who``), unless the request for it has the
header ``X-Paperman-Who: assistant``. A client sends this for a change which
its AI assistant suggested and the user agreed to.

12. Asking about Papers (v1)
~~~~~~~~~~~~~~~~~~~~~~~~~~~~

A client which answers questions about the papers, such as one which uses
an AI model, needs more than a user does who looks through a folder. A
server with ``ask`` in the ``features`` array of ``GET /v1/status`` has the
requests below. The server itself sends nothing to any model.

Each is for a user who may see the repository, else it is a 403. A
repository which the server does not hold is a 404, and something in a
request which makes no sense, such as a date which is not one, is a 400. The
trash and hidden folders are left out.

These parameters mean the same in each search:

-  ``text``: the words to find, whatever their case
-  ``path`` (optional): a folder in the repository to search in,
   including its subfolders
-  ``max`` (optional): the most stacks to return, 100 by default and at
   most 1000. If there are others, ``more`` is true in the reply

**Endpoint**: ``GET /v1/repos/{repo}/stacks``

The path of every stack. Use ``GET /v1/repos/{repo}/folders`` for the
folders, some of which may be empty:

.. code:: json

   {"success": true, "stacks": ["bills/water.max", "letters/school.max"]}

The reply has an ``ETag``, and a request with that in ``If-None-Match``
gets a 304 if the stacks are still the same. A server started with
``--no-cache`` has not looked for its stacks. It starts to when it is first
asked, and replies with a 503 until it has. This goes for ``names`` as well.

**Endpoint**: ``GET /v1/repos/{repo}/names?text=...``

The stacks with every word somewhere in their paths. If there are none,
``some`` is true and these are the ones with the most of the words. They
come newest first, unless there are too many to put in order.
``date_from`` and ``date_to`` (optional, such as ``2026-03-14``) give the
first and last day on which the file may have changed:

.. code:: json

   {
     "success": true, "more": false, "some": false,
     "results": [
       {"path": "bills/water.max", "modified": "2026-03-20T12:00:00",
        "facts": {"type": "bill", "from": "Clearwater",
                  "date": "2026-03-14", "amount": "84.20",
                  "currency": "NZD"}}
     ]
   }

``facts`` holds what is kept about the stack's document, and is left out if
there is nothing, or the server has no index.

**Endpoint**: ``GET /v1/repos/{repo}/search?loose=1&text=...``

The stacks with the words on their pages. The plain search in *Text Search
(v1)* gives what was typed and no more, while this makes the best of words
which do not all match, as a person who asks a question seldom has the
exact ones. A word which is on no page is taken to be misread, so ones like
it are looked for, and are given in ``likes``. Failing that, pages with only
some of the words are found, and ``some`` is true. It takes ``date_from``
and ``date_to`` as above:

.. code:: json

   {
     "success": true, "complete": true, "more": false, "some": false,
     "likes": [],
     "results": [
       {"path": "bills/water.max", "pages": [3, 1],
        "snippet": "...quarterly <b>water</b> bill for the...",
        "facts": {"type": "bill"}}
     ]
   }

``pages`` has the pages which match, from 1, best first. A server with no
index gives a 404, and ``complete`` is false while the index is first being
built.

**Endpoint**: ``GET /v1/repos/{repo}/facts``

The stacks with facts which match, the latest document first. Each of
these is optional, and all of those given must match:

-  ``type``: the kind of document, such as ``bill``
-  ``from``: part of the name of who it is from
-  ``currency``: the currency of its amount, such as ``NZD``
-  ``date_from`` and ``date_to``: the document's own date, as a year, a
   month or a day (``2025``, ``2025-03`` or ``2025-03-14``)
-  ``min_amount`` and ``max_amount``: the least and the most it is for
-  ``text``: words which are each somewhere in the facts

.. code:: json

   {
     "success": true, "complete": true, "more": false,
     "results": [
       {"path": "bills/water.max", "facts": {"type": "bill"}}
     ]
   }

This takes an index too.

**Endpoint**: ``GET /v1/repos/{repo}/stacks/{path}/text?pages=1,3``

What some of a stack's pages say. ``pages`` lists up to 20 pages, from 1,
and is just the first page if left out. Those the stack does not have are
left out of the reply:

.. code:: json

   {"success": true, "pagecount": 4,
    "pages": [{"page": 1, "text": "Quarterly water bill"},
              {"page": 3, "text": ""}]}

A page which has not been read by OCR is read for this, which can take
several seconds. What is read is not kept: see ``/ocr`` for that.

**Endpoints**: ``GET`` and ``POST /v1/repos/{repo}/guide``

What the user has written about how the papers are filed, which is kept
in ``.paperguide`` at the top of the repository. The body to change it is
as the reply is, but for ``success``. Empty text removes it, and it can
have at most 65536 characters:

.. code:: json

   {"success": true, "guide": "Bills go in a folder for each year"}

--------------

Security Considerations
-----------------------

Path Traversal Prevention
~~~~~~~~~~~~~~~~~~~~~~~~~

The server prevents directory traversal attacks: - Paths containing
``..`` are rejected - Absolute paths starting with ``/`` are rejected -
All paths are resolved relative to the repository root

Network Security
~~~~~~~~~~~~~~~~

For production use, consider: 1. **Firewall**: Restrict access to
trusted IPs 2. **Reverse Proxy**: Use nginx/apache with SSL/TLS 3.
**Authentication**: Add authentication layer via reverse proxy 4.
**Private Network**: Run on private network only

File Access
~~~~~~~~~~~

-  Server runs with limited user permissions
-  Only configured repository paths are accessible
-  Write operations exist only under ``/v1/`` and require
   authentication when it is enabled

--------------

Performance
-----------

Response Times
~~~~~~~~~~~~~~

Typical response times on local network:

=========== ============= ===============================
Endpoint    Response Time Notes
=========== ============= ===============================
``/status`` < 1ms         Cached information
``/repos``  < 5ms         Directory metadata
``/search`` 10-100ms      Depends on directory size
``/list``   5-50ms        Depends on directory size
``/file``   10-500ms      Depends on file size
PDF convert 1-30s         Depends on file size/complexity
=========== ============= ===============================

Caching
~~~~~~~

Three disk caches are maintained under ``/tmp/``, or in ``cache/`` in
the folder given with ``--data-dir`` (as ``cache/thumbnails/`` and so
on), all keyed by an MD5 hash of the file path and modification time. Entries expire after 7
days and are cleaned on server start.

``/tmp/paperman-thumbnails/``
   JPEG thumbnails, made by ``pdftocairo`` for a PDF.  A ``small``
   thumbnail of a ``.max`` stack is the preview held in the file, at its
   own size, as a desktop shows a stack on its own disk; larger ones come
   from the page itself.  They are made in the background, so a server
   making one goes on answering other requests meanwhile.

``/tmp/paperman-pages/``
   Single-page PDFs extracted from multi-page documents via
   ``page=N``.

``/tmp/paperman-converted/``
   Full-document PDFs converted from non-PDF formats (e.g. ``.max``)
   via ``type=pdf``. Conversion uses the File class directly, so no
   external binary is needed. Page images are extracted sequentially,
   then compressed in parallel across all available CPU cores using
   ``QtConcurrent``, then merged into the final PDF. If the
   requesting client disconnects mid-extraction the partial file is
   removed.

--------------

Troubleshooting
---------------

PDF Conversion Issues
~~~~~~~~~~~~~~~~~~~~~

**Problem**: Conversion returns error - **Solution**: Check journalctl
logs for detailed error messages:
``sudo journalctl -u paperman-server -f``

**Problem**: Conversion is slow for large files - **Solution**: The
first request converts and caches the result; subsequent requests are
served from ``/tmp/paperman-converted/``. Compression runs in
parallel across all CPU cores. If the client disconnects before
conversion finishes, the server aborts and cleans up.

File Access Issues
~~~~~~~~~~~~~~~~~~

**Problem**: “File not found” but file exists - **Solution**: Check file
path is relative to repository root, not absolute

**Problem**: “Invalid file path” error - **Solution**: Path contains
``..`` or starts with ``/``. Use relative paths only.

--------------

Changelog
---------

Version 1.3 (Current)
~~~~~~~~~~~~~~~~~~~~~

-  Parallel PDF compression using ``QtConcurrent`` across all CPU cores
-  Streamed file responses (512 KB chunks with flow control)
-  Conversion progress reporting via ``progress=true``
-  Optional local URL for fast LAN downloads (app)
-  Stacks served a page at a time: ``/info`` and ``/pages/{n}``,
   advertised as the ``pages`` feature

Version 1.2
~~~~~~~~~~~~

-  PDF conversion uses the File class directly instead of spawning
   a ``paperman`` subprocess
-  Conversion cache (``/tmp/paperman-converted/``) with 7-day expiry
-  Server aborts conversion when the client disconnects
-  Return 500 error instead of raw file on conversion failure

Version 1.1
~~~~~~~~~~~~

-  Single-page PDF extraction via ``page=N`` parameter
-  Page count query via ``pages=true`` parameter
-  Page cache with 7-day expiry (``/tmp/paperman-pages/``)

Version 1.0
~~~~~~~~~~~

-  Initial release
-  Basic search, list, and file retrieval
-  Multi-repository support
-  On-the-fly PDF conversion
-  Binary file download support
-  Security: Path traversal prevention
-  CORS enabled for web applications

--------------

Support
-------

For issues, feature requests, or contributions: - **GitHub**:
https://github.com/sjg20/paperman - **Email**: sjg@chromium.org

--------------

License
-------

GPL-2 - See LICENSE file for details
