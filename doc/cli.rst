Command-line Interface
======================

Paperman provides command-line tools for converting between file formats and
performing batch operations without the GUI.

Basic Usage
-----------

.. code:: bash

   paperman [options] <file-or-directory>

Conversion Options
------------------

``-m, --max <file>``
   Convert the given file to .max format. For PDFs with 8 or more pages, the
   conversion runs in parallel using multiple processes for faster rendering.

``-p, --pdf <file>``
   Convert the given file to .pdf format.

``-j, --jpeg <file>``
   Convert the given file to .jpg format.

``--output <file>``
   Write the converted output to the specified path instead of the current
   directory. Works with ``-m``, ``-p`` and ``-j``.

:doc:`file-types` says what each conversion keeps and what it loses.

``--page-range S:E``
   Convert only pages S to E (1-based, inclusive). For example,
   ``--page-range 1:10`` converts the first ten pages.

``--jobs N``
   Set the number of parallel worker processes for ``-m`` conversion. The
   default (0) auto-detects the CPU count, limited so that each worker gets
   at least 10 pages. Use ``--jobs 1`` to force single-process conversion.

Other Options
-------------

``-s, --sum <dir>``
   Compute an MD5 checksum of every page of every .max file in a directory,
   writing them to ``checksums.md5`` in the current directory (see
   `Checksums`_).

``-o, --ocr <dir>``
   Run OCR on all .max files in a directory (recursive). Each page not
   already read is read, so an interrupted run carries on where it stopped,
   and its words are kept with the page, then the text is indexed in
   ``.paperindex`` in the directory, with that of any PDFs.

``-q, --search <query> [dir]``
   Search the OCR index of a directory, by default the current one, for a
   query in SQLite's FTS5 syntax, with porter stemming. Run ``--ocr`` on
   the directory first to make the index (see `Searching`_).

``--mcp [dir]``
   Let an AI app search and read the papers in a repository, by default the
   first one set up which is on this computer. The app runs this itself, and
   talks to it on stdin and stdout with the Model Context Protocol (see
   :doc:`mcp`).

``-t, --test``
   Run the built-in unit tests.

``-h, --help``
   Display usage information.

Scanning
--------

``--scan`` scans into a repository without the window, with the settings
saved from the scan panel (see :doc:`scanning`). Progress goes to stdout
and the exit code is 0 if at least one page was scanned.

.. code:: bash

   paperman --scan --repo ~/paper --dir inbox --pages 2 --set mode=Color

.. list-table::
   :header-rows: 1
   :widths: 30 70

   * - Option
     - Description
   * - ``--repo DIR``
     - Repository to scan into (default: the first configured). A
       directory given here is used for that scan only, which suits a
       test scan into a throwaway directory
   * - ``--dir SUBDIR``
     - Directory within the repository, which must exist (default: its
       top)
   * - ``--device NAME``
     - Scanner, e.g. ``fujitsu:fi-8950:1933`` or, on Windows,
       ``twain:PaperStream IP fi-8950`` (default: the last one used)
   * - ``--pages N``
     - Stop after N sides (default: when the feeder is empty)
   * - ``--set NAME=VALUE``
     - Set a scanner option by its SANE name, e.g. ``resolution=200`` or
       ``source="ADF Duplex"``, with fixed-point values in their units as
       in ``page-height=355.6``; may be repeated
   * - ``--auto-colour``
     - Store pages without colour as grey, or mono if they have no
       shading either
   * - ``--sideways SIDE``
     - Sheets are fed sideways with the top of the page at the ``left``
       or ``right``: turn them upright
   * - ``--blank WHICH``
     - Which blank pages to leave out: ``none``, ``backs`` (the backs of
       sheets) or ``all`` (default: as set in the Options dialog)

Before every scan Paperman turns on the fast-transfer settings a back end
offers: ``buffermode=On``, so a scanner with memory scans ahead instead
of stopping after each sheet, and in colour ``compression=JPEG``, so a
side arrives as under 1 MB rather than 25 MB. A Fujitsu scanner on USB
needs these to run at full speed. A ``None`` chosen for compression in
the scan panel is respected, and ``--set`` overrides either.

For a benchmark, or a test scan which should not end up in a real
repository, scan into a throwaway directory:

.. code:: bash

   mkdir -p /tmp/bench && paperman --scan --repo /tmp/bench --pages 50

Diagnostics
-----------

.. list-table::
   :header-rows: 1
   :widths: 30 70

   * - Option
     - Description
   * - ``--log FILE``
     - Append everything normally written to stderr to FILE: Qt's
       messages, the scanner back end's debugging and the dialogs shown,
       with diagnostics a normal run keeps quiet
   * - ``--sane-debug LEVEL``
     - How much the SANE back ends say, 1 to 35; 15 shows every command
       and what the scanner answered
   * - ``--kind FILE``
     - Show what the auto-colour test makes of each page of a stack
   * - ``-l``, ``--list FILE``
     - List the pages of a stack with their size, depth and compressed
       size
   * - ``--snap DIR``
     - Save a snapshot of the window as it appears on screen every second
       into DIR, as ``snap-NNNN-<seconds>s.jpg``, to set what was on screen
       against a log; ``--clean-snaps`` first empties DIR. The same as
       ``PAPERMAN_SNAP=DIR`` and ``PAPERMAN_SNAP_CLEAN=1``. It misses the
       moments Paperman is busy and needs X11: on Wayland the snapshots
       come out empty
   * - ``--fake-scanner DIR``
     - Linux only: offer a fake Fujitsu scanner fed from pictures in
       ``DIR/hopper`` (see :doc:`testing`)

Checksums
---------

``paperman -s /paper`` writes a line for each page to ``checksums.md5``,
with these fields separated by spaces:

- the length of the file name in characters
- the file name
- the page number
- the image size in bytes
- the MD5 checksum, grouped by 32-bit words

For example::

   14 power bill.max 0 1093872 a3eb8cd8 b0cffff0 b845833c e370368e
   14 power bill.max 1 1093872 40f34c34 ae5f9549 158f97ab d6c1e6a8

Searching
---------

``paperman --ocr`` makes the index which ``paperman --search`` reads. The
desktop keeps its own, at the top of each repository, up to date each time
it searches.

.. code:: bash

   paperman --ocr /paper/2024
   paperman --search "invoice" /paper/2024

The matches are ranked, each with its file, page and a snippet of the text
around the words found::

   Found 2 results:

   [1] expenses-jan.max (page 2)
       Path: /paper/2024/01jan/expenses-jan.max
       ...payment details for <b>invoice</b> #12345...

   [2] receipts.max (page 1)
       Path: /paper/2024/02feb/receipts.max
       ...<b>invoice</b> dated February 15th...

Parallel PDF-to-max Conversion
------------------------------

Converting large PDFs to .max format is CPU-intensive because each page must
be rendered via Poppler's ``renderToImage()``, which takes roughly 55 ms per
page. Since Poppler serialises rendering within a single process, threads do
not help.

Paperman works around this by spawning multiple child processes, each with its
own Poppler ``Document`` instance, so rendering happens truly in parallel.

How it works
~~~~~~~~~~~~

When ``paperman -m big.pdf`` detects 8 or more pages:

1. The parent determines the worker count:
   ``min(cpu_count, page_count / 10)``, overridable with ``--jobs``
2. Pages are split into roughly-equal ranges across N workers
3. Each worker runs as a separate process:
   ``paperman -m big.pdf --page-range S:E --output /tmp/.../partN.max``
4. Workers run with ``QT_QPA_PLATFORM=offscreen`` so no display is needed
5. Once all workers finish, the parent merges the partial .max files using
   ``stackStack()``, which copies compressed chunks directly — no
   decompression or re-encoding
6. Temporary files are cleaned up automatically

Each worker gets at least 10 pages to avoid process-spawn overhead dominating
on high-core machines. Each page renders in ~55 ms, so a 100-page PDF uses
up to 10 workers and completes in under a second of wall time rather than
~5.5 seconds sequentially.

Examples
~~~~~~~~

Convert a PDF using automatic parallelism:

.. code:: bash

   paperman -m document.pdf

Force sequential (single-process) conversion:

.. code:: bash

   paperman -m document.pdf --jobs 1

Convert with 4 workers, output to a specific path:

.. code:: bash

   paperman -m document.pdf --jobs 4 --output /path/to/output.max

Convert only pages 20-30:

.. code:: bash

   paperman -m document.pdf --page-range 20:30 --output pages20-30.max

Convert a .max file to PDF at a specific path:

.. code:: bash

   paperman -p document.max --output /path/to/output.pdf

Testing
~~~~~~~

.. code:: bash

   # Run integration tests
   make test-parallel

   # Run unit tests (includes testImageDepth)
   paperman -t

Remote Servers
--------------

``paperman-client`` is a small command-line client for a
``paperman-server``. It shares its configuration and cached login tokens
with the GUI, so a server configured for one is available to the other.
See :doc:`server` for the ``client.conf`` format.

``servers``
   List the servers configured in ``client.conf``, marking the one the
   next command would use.

``add-server <url> [name]``
   Add a server to ``client.conf``, optionally under a friendly name. A
   server that is already listed is left alone. A host (or ``host:port``)
   can be given instead of a URL, and is looked for as with ``probe``.

``probe <host>``
   Look for a server on a host and print its URL. A host alone is tried
   on ports 8080 and 8081, then over https; ``host:port`` is tried on
   that port over http, then https.

``login <user>`` / ``logout``
   Log in to the selected server (prompting for the password) and cache
   the bearer token, or forget the cached token.

``status`` / ``repos``
   Show the server's status, or list the repositories it serves.

``ls <repo> [path]``
   List the files in a repository directory.

``cat <repo> <path> [-o OUT]``
   Fetch a file, writing it to stdout or to ``OUT``.

``info <repo> <stack> [--text|--json]``
   Show the pages of a stack (size, depth, compressed size, title) and
   its annotations without fetching any of them; ``--text`` adds each
   page's text and ``--json`` prints the server's reply as is.
   Needs a server that serves stacks a page at a time.

``page <repo> <stack> <n> [-o OUT]``
   Fetch page ``n`` of a stack as a one-page ``.max`` file, to stdout or
   to ``OUT``.

``--server <url-or-name>`` picks the server, which can also be given as a
host to look for a server on; without it the client uses
``$PAPERMAN_SERVER``, else the first entry in ``client.conf``, else
``http://localhost:8080``.

.. code:: bash

   paperman-client add-server https://paper.office.example.com Office
   paperman-client --server Office login simon
   paperman-client --server Office ls docs Invoices
