Using papers from an AI app
===========================

An AI app such as Claude Code or Claude Desktop can look in your papers
itself, as part of whatever you are doing there: *find what the plumber
charged us last year and draft a letter to ask why it has gone up*. This
does not use Paperman's window, which need not be open.

To ask only about the papers, use **Edit > Ask about papers** instead (see
:doc:`finding`). :doc:`claude` compares the two and says how to set that up.

The app does this with the Model Context Protocol (MCP), which many AI apps
have for reaching other programs. It runs ``paperman --mcp`` when it starts
and stops it when it finishes, so there is nothing for you to run, and
nothing is open to the network.

.. warning::

   Whatever the app looks for goes to its AI model: the names of folders and
   stacks, the text of pages and the facts kept about papers, from anywhere
   in the repository. The app decides what to look for, and Paperman does
   not show it. To keep some of it out, first list the folders under
   **Never look in** in the **Assistant** tab of the options (see
   :doc:`options`): nothing in them is searched, read or named. This
   applies whether or not the assistant is turned on.

Setting it up
-------------

Give the app the command to run, which is ``paperman --mcp`` followed by the
directory of the repository. With no directory, it is the first repository
in Paperman's window which is on this computer.

For Claude Code, run this in a terminal. ``--scope user`` makes it available
wherever you use Claude Code, not only in the current directory:

.. code:: bash

   claude mcp add --scope user papers -- paperman --mcp ~/papers

Claude Desktop, and many other apps, have a file of settings for this. In
Claude Desktop, **Settings > Developer > Edit Config** opens it. Add this,
then start the app again:

.. code:: json

   {
     "mcpServers": {
       "papers": {
         "command": "paperman",
         "args": ["--mcp", "/home/laura/papers"]
       }
     }
   }

If the app cannot find ``paperman``, give its full path:

.. list-table::
   :header-rows: 1
   :widths: 25 75

   * - Installed as
     - Command
   * - Linux package
     - ``/usr/bin/paperman``
   * - Snap
     - ``/snap/bin/paperman``
   * - AppImage
     - The AppImage file, wherever you keep it
   * - macOS
     - ``/Applications/Paperman.app/Contents/MacOS/paperman``
   * - Windows
     - ``paperman.exe`` in the folder it is installed in:
       ``C:\Users\laura\AppData\Local\Programs\Paperman``, with your own
       name, or ``C:\Program Files\Paperman`` if it is installed for
       everyone. In a file of JSON, write each ``\`` twice

For several repositories, add each one with a name of its own.

What the app can do
-------------------

.. list-table::
   :header-rows: 1
   :widths: 25 75

   * - Tool
     - What it does
   * - ``find_text``
     - Searches the text on the pages, in one folder or all, and by the date
       of the file
   * - ``find_names``
     - Searches the names of stacks and their folders in the same way
   * - ``find_facts``
     - Finds papers by the facts kept about them: the type, who they are
       from, their date and amount
   * - ``read_pages``
     - Gives the text of up to eight pages of a stack
   * - ``list_folder``
     - Lists the folders and stacks in a folder and, for the top of the
       repository, your notes on how the papers are filed

That is all: it cannot change, move or delete anything, see the pictures of
the pages, or open a file which is not a stack in the repository. The notes
are those in **About my filing...** in the window where you ask questions,
and help the app to look in the right place.

A page's text is the text which Paperman has read from it. If it has not
been read yet, it is read when the app asks for it, if ``tesseract`` is
installed, which takes some seconds a page.

Paperman keeps an index for these searches on this computer, the same one as
for questions asked in its window. The first time, it goes through the whole
repository to make it, which can take an hour or more for a large one. It
only does this while the app is running, or the window where you ask
questions has been used, and carries on where it left off. Until it is done
the app is told that some papers may be missed.

When it does not work
---------------------

``claude mcp list`` says whether Claude Code can reach it. Other apps have a
list of their own, or a log. These are the messages which Paperman gives
there:

``No repository is set up on this computer``
   No directory is given after ``--mcp``, and Paperman's window has only
   repositories on a server, or none. A server's papers cannot be used in
   this way yet: give a directory on this computer.

``There is no directory``
   The path is wrong, or the disk is not there. ``~`` only works in a
   terminal: write the path in full in a file of settings.

To see more, add ``--log`` and the name of a file before ``--mcp``. What goes
wrong is added to the file.
