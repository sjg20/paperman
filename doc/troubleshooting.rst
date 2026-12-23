Troubleshooting
===============

Scanning
--------

**No scanner is listed.** Paperman uses the scanner drivers of the
platform it runs on, so the scanner must work there first:

- On Linux, check that ``scanimage -L`` lists it. The snap carries its
  own drivers, so use ``paperman.scanimage -L`` instead.
- On Windows, install the scanner's 64-bit TWAIN driver, then sign out
  and in again, as some drivers only make the scanner known at login.

See :doc:`install` and :doc:`scanning` for each platform, and for
giving a network scanner's address.

**The scanner was turned off or unplugged.** Paperman connects to it
again when the next scan starts, so turning it back on is enough. If it
cannot reach the scanner, it asks whether the scanner is turned on and
connected: put that right and press **Retry**.

**The scanner stops answering after it has slept.** Use **Tools >
Reconnect Scanner**, which closes the connection to the scanner and
opens it again.

**"Sorry, you cannot do this while scanning".** While a scan is going
into a folder, the stacks there cannot be lined up with **Tools >
Arrange**. Wait for the scan to finish.

Finding
-------

**Searching for words finds nothing.** The text must be read from the
pages first (see :doc:`finding`):

- Check that ``tesseract`` is installed (see :doc:`install`).
- Check that **Read the text of scanned pages (OCR)** is ticked in
  **File > Options**.
- Stacks scanned before then need **Read text (OCR)**, under
  **Process...** in a stack's right-click menu.
- After a lot of scanning the reading can be some way behind: the status
  bar says how many pages are left.
- In a folder on a server, the server must be run with ``--index``, and
  with ``--read-pages`` to read the pages itself (see :doc:`server`).

**"Only Paperman's own (.max) stacks can keep the text read from their
pages".** A PDF or a JPEG cannot hold the text Paperman reads. Copy it
as a ``.max`` stack with **Duplicate... > as Max** (Ctrl+Shift+D), then
read that.

**A stack is missing.** It may be in another folder: search for its
name from the top of the repository (see :doc:`finding`). In its own
folder, type part of its name in the **Find** box above the stack pane.

Filing
------

**A stack was deleted by mistake.** Use **Edit > Undo** (Ctrl+Z). Deleted
stacks go to a folder named ``.maxview-trash`` at the top of the
repository, so one can be fetched back from there with your file manager
too.

Stacks deleted from a folder which is not in a repository on the computer,
such as **Downloads** shown with **File > Import** when the papers are on a
server, go to ``paperman/trash`` in the user's own data instead, which is
``~/.local/share/paperman/trash`` on Linux. So do those which are moved from
there to the server.

**A folder cannot be deleted.** Paperman leaves deleting folders to your
file manager. Delete it there, then use **Refresh** in the folder's
right-click menu.

**Changes made outside Paperman do not show.** Use **Refresh**, or
**Refresh cache**, in the folder's right-click menu.

**A folder or a stack is slow to show.** Start Paperman with
``PAPERMAN_IOSTATS=1`` set to have it log what each folder opened and
each stack shown has read from the disk and written to it: in all, then
for the stacks which were read most and took longest. For example::

   PAPERMAN_IOSTATS=1 paperman

   io: folder /home/me/papers/books: 12 files in 9310 ms: read 41.2 MB in 9812 reads, 37 opens, 9204 ms
     most read:
       manual.max: read 8.1 MB in 1934 reads, 3 opens, 1876 ms
     ...

Clicking a stack logs a line once its page is drawn, and another once
the strip of its pages is full. Many reads for few bytes point to the
time going on the disk, or the network for a network share, answering
each one.

Servers
-------

**"Failed to connect to …" or "Some configured servers are
unavailable".** Paperman could not reach a server, which may be down,
or behind a firewall, or listed with the wrong address. Paperman carries
on without it. Use ``paperman-client probe`` with the server's host to
see where Paperman looks for it, and see the server's own
`Troubleshooting <server.html#troubleshooting>`_ section.

**The server status light is red.** The server has stopped answering, or
the news of changes made by others has stopped arriving. Click the light
for the details (see :doc:`network`).

.. _when-paperman-crashes:

When Paperman crashes
---------------------

If Paperman or Paperman Viewer crashes, it notes where it stopped. The
next time it starts, it says so and shows the report, exactly as it would
be sent:

- **Send** sends it to getpaperman.com, which answers with a reference.
  Quote that if you report the problem, so that the two can be matched
- **Don't send** sends nothing; the report is not offered again

The report gives the version of Paperman and of Qt, the operating system,
what went wrong and where, as places in the program, and the last few
warnings Paperman gave, which may name a file. It holds nothing from your
documents, and nothing which identifies you or your machine.

On Windows there is also a memory dump, which helps find the cause. It is
only sent if you tick the box for it. It holds the stack of each of
Paperman's threads, not your documents, but may have small pieces of
what Paperman was working on, such as file names or a few words of a
page.

Tick **Do the same next time, without asking** to stop being asked:
with **Send**, later reports are sent as soon as Paperman starts, and
the status bar gives the reference; with **Don't send**, they are not
sent at all. The memory dump goes too if its box was ticked. To change
this, choose under *After a crash* in **Updates and reports** in the
options:

- **Ask whether to send a report**, as at first
- **Send the report without asking**
- **Do not send reports**

With **Send the report without asking**, tick **Include the memory dump
when sending without asking** to send the memory dump as well.

A report which cannot be sent, perhaps because the computer is offline,
is kept and tried again the next time Paperman starts.

The reports are kept in a ``paperman/crashes`` folder in your data
folder: ``~/.local/share`` on Linux, ``~/Library/Application Support`` on
macOS and ``%LOCALAPPDATA%`` on Windows. Each one which has been dealt
with ends in ``.done``; the last five are kept.

Reporting a problem
-------------------

Report problems at https://github.com/sjg20/paperman/issues, saying
what you did, what you expected and what happened instead. A log helps:
start Paperman with ``--log`` and the name of a file, and it writes all
its messages there, with diagnostics which a normal run keeps quiet. For
a problem with a scanner, add ``--sane-debug 15`` to log every command
sent to the scanner and its answer:

.. code:: bash

   paperman --log paperman.log --sane-debug 15
