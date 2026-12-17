Paperman Server
===============

``paperman-server`` serves paper repositories over the network: to the
desktop program on other computers, which can show, change and scan into
them, and to the Android and iPhone app. It can also read the text of
the pages (OCR) and let clients search it.

This page covers running a server and connecting to it. How it works
inside, and its API, are under Development (see :doc:`server-internals`
and :doc:`api`).

Building
--------

The server is not yet in the packages, so build it from the source with
Qt 5 or Qt 6:

.. code:: bash

   qmake6 paperman-server.pro -o server.mk
   make -f server.mk

This makes ``paperman-server``. To read pages it needs tesseract, as the
desktop program does (see :doc:`install`).

Running the Server
------------------

Give it the repository to serve, or several:

.. code:: bash

   ./paperman-server /home/user/Documents/papers

Clients know each repository by the name of its folder, so no two may
have the same name.

Options
~~~~~~~

-  ``-p, --port <port>`` - Port to listen on (default: 8080)
-  ``-C, --no-cache`` - Skip building the file cache at startup
-  ``-i, --index`` - Keep an index of the text on the pages, so that
   clients can search it; see `Searching Text`_
-  ``-d, --data-dir <dir>`` - Keep the server's text indexes, caches and
   temporary files in ``<dir>``; see `Where the Server Keeps Its Files`_
-  ``-r, --read-pages <n>`` - Read the pages of every stack in the
   background (OCR), ``n`` stacks at a time; see `Reading Pages`_
-  ``-w, --web <dir>`` - Serve the desktop built for a browser, which
   is in ``<dir>``; see `Serving the Desktop to a Browser`_
-  ``-h, --help`` - Show help message

For example, on port 9000, reading and indexing the text:

.. code:: bash

   ./paperman-server -p 9000 -i -r 4 /home/user/Documents/papers

To run it as a service, see :doc:`systemd`; to reach it from outside
over HTTPS, see :doc:`deployment`.

Where the Server Keeps Its Files
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Besides the repositories, the server keeps files of its own: a text
index for each repository and a note of which pages it has read, in
``~/.local/share/paperman-server/``, and caches of thumbnails, pages and
converted PDFs, with temporary files made while converting and reading
pages, in the temporary directory (usually ``/tmp/``). These hold the
words on the pages and pictures of them.

With ``--data-dir <dir>`` they all go in ``<dir>`` instead: the indexes
in ``index/``, the caches in ``cache/`` and temporary files in
``tmp/``. Everything the server learns about the pages is then in one
place, which can be kept on an encrypted disk with the repositories, or
moved or removed along with them. The folder is made if it is not
there. Like the indexes, it is best on the server's own disk rather
than a network filesystem.

Reading Pages
~~~~~~~~~~~~~

With ``--read-pages`` the server reads the pages of every stack with
tesseract, as it has time, and keeps the words with the pages, so that
stacks can be found by what is written on them. New scans, stacks which
change and stacks which the desktop's "Read text (OCR)" asks for are
read first; otherwise the newest stacks are read first. The trash is
left alone, and pages which have been read are not read again, even
after a restart.

Reading takes a second or two a page for each CPU core it uses, so a
large repository takes some hours at first. ``n`` can be about the
number of cores the server can spare. With systemd, add the option to
the service:

.. code:: ini

   ExecStart=/opt/paperman/paperman-server -p 8081 -i -r 8 /srv/papers

Searching Text
~~~~~~~~~~~~~~

With ``--index`` the server keeps an index of the text on the pages, so
that the desktop's Edit > Search, "Text on the pages", and the app can
find a stack in its repositories by what is written on it. The text is
what was read from each page, by the desktop or the server, or a PDF's
own text. Building the index the first time takes a while for a large
repository, though it can be searched meanwhile; after that it keeps up
as stacks change.

Together with ``--read-pages``, this finds stacks which nobody has
opened.

Serving the Desktop to a Browser
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Paperman's desktop can be built to run in a web browser (WebAssembly).
With ``--web <dir>``, where ``<dir>`` holds that build (``paperman.html``
and the files beside it), the server serves it at ``/app/``: open
``http://<server>:<port>/app/`` in a browser. The page and the server
are then one site, so the page can use the server it came from with no
more set-up, and the server lists ``web`` among its features.

-  From another machine the page has to be fetched over HTTPS. A browser
   lets a page use threads only where it counts the page as secure,
   which is HTTPS or ``localhost``, and without them the page stays at
   "Loading...". The server does not do HTTPS itself: see
   :doc:`deployment` for a web server in front of it which does.
-  The files are served to anyone, since the page has to load before
   anyone can log in. They hold nothing of the papers.
-  They are sent with the headers which a page using threads needs to
   be kept apart from other sites, and the browser is told to check each
   time whether they have changed.
-  The program is large. If a file has a copy beside it with ``.gz``
   added to its name, made with ``gzip -k``, that is sent to a browser
   which takes compressed files, at about a third of the size.
-  Only the files in ``<dir>`` itself are served: none in folders below
   it, and none whose name starts with a dot.

Users
-----

A server without users lets anyone who can reach it read and change its
repository. Set up users before letting anything but the local machine
reach it, and run it behind a reverse proxy (nginx or Apache) with HTTPS
for use from outside (see :doc:`deployment`).

Each user can see every repository, or only those named for them:

.. code:: bash

   paperman-server useradd alice            # asks for a password
   paperman-server usermod alice --repos work,personal   # 'all' for every one
   paperman-server userlist

The server follows changes to the users at once, without a restart.

Giving someone a folder of their own
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

To let someone, such as a business you keep papers for, use one folder
of your papers and nothing else, serve that folder as a repository too,
then give them only that one:

.. code:: bash

   ./paperman-server /home/user/papers /home/user/papers/work/acme
   paperman-server useradd acme
   paperman-server usermod acme --repos acme

They see a repository called ``acme``, holding what is in that folder,
and can browse, search, scan into it, make folders and move stacks
within it, from the desktop program or the app, as with any repository.
Nothing outside it can be reached, nor is where it is on the server shown
to them.

You see the folder where it is in your own repository: a repository
within another is only listed to users given it by name. Changes made
through either are shown to the clients of both as they happen, so you
see a scan of theirs arrive, and they see a stack you move into their
folder. A stack deleted through their repository goes to its own trash,
in the folder's hidden ``.maxview-trash``.

A demo for anyone to try
------------------------

With ``--demo``, the server lets anyone try Paperman on some papers of
their own. Logging in with a name and a password of your choosing starts
a session: a copy of the repository given, for that name and password.
Logging in with the same name and password again, as from a phone beside
the desktop program, joins the session, and each sees what the other
does. Anyone else has a session of their own, and can file, rename,
delete and scan as they like, without seeing anything of anyone else's.
The repository given is never changed. A session ends once nothing has
been connected to it for a while, and its copy is deleted.

.. code:: bash

   ./paperman-server -p 8095 --demo /srv/pmdemo/sessions /srv/pmdemo/Paperman

The folder given to ``--demo`` holds the sessions' copies: everything in
it is deleted when the server starts, so give it a folder of its own.
These set the limits:

-  ``--demo-password <pw>`` - let only this password log in (default:
   any)
-  ``--demo-sessions <n>`` - sessions at once (default: 100); a login
   beyond them is told to try again later
-  ``--demo-idle <min>`` - how long a session may go without being asked
   for anything (default: 60); a client left open, which only listens
   for changes, does not count
-  ``--demo-lifetime <h>`` - how long a session may last, however much
   it is used (default: 24)
-  ``--demo-space <mb>`` - space for each session (default: 200); an
   upload beyond it is refused, and a session which grows to half as much
   again is ended

A demo listens on the loopback address only, and has no users of its own.
Put it behind a web server with HTTPS, which also limits how much each
client may send and how often (see :doc:`deployment`), and run it as a
user of its own, which can write only to the sessions' folder. It needs
Linux or another Unix.

The desktop program and the app reach it as they do any server, and ask
for a user and password the first time. Give each the same name and
password to work on the same papers from both.

Keeping a Customer's Papers Encrypted
-------------------------------------

With ``--vault <dir>``, the server serves one customer's papers, kept
encrypted at rest in ``<dir>``, so that whoever has the disk, or the
server's files, cannot read them. Only the customer's own logins open
them. Run a server like this for each customer, each with a folder and a
port of its own:

.. code:: bash

   ./paperman-server --vault /srv/customers/acme -p 8201 -i -r 2

The folder holds everything of the customer's:

-  ``users.json`` - the customer's users, each with the key to the papers
   wrapped (encrypted) by their password
-  ``tokens.json`` - logins, each with the key wrapped by the login's
   token, of which only a hash is kept
-  ``vault.json`` - the key wrapped by the customer's recovery code
-  ``cipher/`` - the papers, encrypted by gocryptfs, names and all
-  ``open/`` - where the papers are seen while they are unlocked: a
   folder for each repository, and the server's index, caches and
   temporary files (see `Where the Server Keeps Its Files`_)

The key is never kept as it is, only wrapped, so the folder at rest gives
nothing away. It needs ``gocryptfs`` and FUSE (``sudo apt install
gocryptfs``), which run as the server's own user, without root.

Users are added with an invite code, never a password:

.. code:: bash

   ./paperman-server --vault /srv/customers/acme useradd alice

This prints a code such as ``K9FW-H7VZ-279P``, to give to Alice. She
enters it in the desktop program or the app, with her name, and chooses
a password, which nobody else is told (see `Joining a server which keeps
your papers encrypted <network.html#joining-a-server-which-keeps-your-papers-encrypted>`_).
The first to join makes the key, and is shown the recovery code, which
can set a new password for any of the customer's users if theirs is
forgotten. Someone invited later can join only while the papers are
unlocked, since the key must be wrapped for them, so ask someone who has
joined to connect first. ``userdel``, ``usermod`` and ``userlist`` work
with ``--vault`` as without it; ``passwd`` does not, since only the user
can change their password, when logged in.

There is no way for the server, or whoever runs it, to reset a password:
a customer who loses both their password and the recovery code loses the
papers.

The papers are locked until someone logs in. Logging in, or anything
asked by a desktop or phone which has logged in before, unlocks them,
even after the server restarts, so a customer is asked for their
password only on a new computer. Once nothing has been asked for a while
they are locked again:

-  ``--lock-after <min>`` - how long the papers may go unused before they
   are locked (default: 60). A desktop left open, which only listens for
   changes, does not keep them unlocked.

While the papers are locked the server cannot read them, so it reads no
pages and updates no index until they are next unlocked.

This keeps the papers safe at rest, not from whoever controls the server
while they are unlocked: then the key is in the server's memory. A
customer's papers can be described as "encrypted at rest, unlocked by
your password", not "we cannot read your files".

Like a demo, it listens on the loopback address only: put it behind a
web server with HTTPS (see :doc:`deployment`), and run each customer's
server as a user of its own. It needs Linux.

With ``--web <dir>`` as well, it serves the desktop built for a browser
(see `Serving the Desktop to a Browser`_), so that the customer can use
their papers from a browser too. The page holds nothing of the papers, so
it is served while they are locked, and loading it does not unlock them;
logging in on it does, as from any other desktop. In a browser, the
recovery code's *Save to a file...* button downloads it.

Connecting Clients
------------------

Both the desktop program (``paperman``) and the command-line client
(``paperman-client``) find servers through a shared configuration file:

.. list-table::
   :header-rows: 1
   :widths: 20 80

   * - System
     - File
   * - Linux
     - ``~/.config/paperman/client.conf``
   * - macOS
     - ``~/Library/Preferences/paperman/client.conf``
   * - Windows
     - ``%LOCALAPPDATA%\paperman\client.conf``

Set ``PAPERMAN_CONFIG`` to the name of a file to use that one instead.

**File > Add server** in the desktop program and ``paperman-client
add-server`` both add to the file, so there is seldom a need to edit it.
List one server per line, either as a bare URL or as a name and a URL
separated by ``=``. Blank lines and lines starting with ``#`` are
ignored:

.. code:: text

   # Servers this machine knows about
   http://localhost:8080
   Office = https://paper.office.example.com
   Home   = https://nas.local:8443

The name is a convenient label: it is shown in the desktop's directory
tree and can be given to ``--server`` in place of the full URL. When no
name is supplied the server's host is used.

Set ``PAPERMAN_CONFIG`` to use a different file, which is handy for
trying a throwaway configuration.

Adding a server
~~~~~~~~~~~~~~~

Edit the file by hand, or let the client add to it:

.. code:: bash

   paperman-client add-server http://localhost:8080
   paperman-client add-server https://paper.office.example.com Office

A server which is already listed is not added twice.

Listing servers
~~~~~~~~~~~~~~~

.. code:: bash

   paperman-client servers

The one the next command would talk to is marked with ``*``.

Choosing a server
~~~~~~~~~~~~~~~~~

``--server`` accepts a URL, the name of a configured server, or just the
host the server runs on:

.. code:: bash

   paperman-client --server Office ls repo
   paperman --server Office
   paperman --server ohau
   paperman --server ohau:9000

Given only a host, Paperman looks for a server there on port 8080 (the
default), then on port 8081 (as in the systemd example), then over
https, and uses the first it finds. With a port, it tries just that
port, over http and then https. If it finds no server it says where it
looked. To see which URL a host leads to:

.. code:: bash

   paperman-client probe ohau

``add-server`` takes a host in the same way and stores the URL found.

Without ``--server``, ``paperman-client`` uses ``$PAPERMAN_SERVER`` if
it is set, otherwise the first server in ``client.conf``, otherwise
``http://localhost:8080``.

The desktop program attaches *every* server listed in ``client.conf``
when it starts, so their repositories appear in the directory tree beside
the local ones. A server which cannot be reached is reported once and
the program carries on without it.

Logging in
~~~~~~~~~~

Log in once to each server which has users, and the login is kept for
both the desktop program and ``paperman-client``:

.. code:: bash

   paperman-client --server Office login simon

The desktop program also asks for a user and password itself when it
attaches to a server which needs them. ``client.conf`` holds no
passwords.

Troubleshooting
---------------

**The server won't start:** check whether the port is already in use
(``ss -ltn | grep 8080``), and that the repository exists and the
server can read it.

**A client cannot connect:** check that the server is running, that a
firewall is not in the way, and that the client has the right host and
port.

**The desktop says the server is too old or too new:** the desktop
needs paperman-server 1.4.0 or later, and a server newer than the
desktop may need the desktop updating.

**Text search finds nothing:** the server must be run with ``--index``,
and the pages must have been read, by the desktop or by a server run
with ``--read-pages``.

License
-------

GPL-2 (same as Paperman)

Copyright (C) 2009 Simon Glass
