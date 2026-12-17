Working across machines
=======================

Papers kept on one computer can be reached from others, and from a
phone, by putting them on a Paperman server.

.. image:: images/parts.png
   :alt: The desktop program at the scanner and on other computers, and the app on a phone, all reaching the papers on a server

- The **server**, ``paperman-server``, keeps one or more repositories of
  papers. It can read the text of their pages and search it, so that
  each computer need not.
- The **desktop program**, at the scanner or on any other computer,
  shows the server's repositories in its folder pane beside its own.
  Their stacks can be filed, found, printed and scanned into as if they
  were on the computer itself.
- The **app**, on an Android phone or an iPhone, finds and reads the
  papers on the server and scans new ones with the phone's camera (see
  :doc:`app`).

A single computer needs no server: the desktop program works on its own
repositories without one.

Trying it
---------

To try working with a server before setting one up, connect to the demo
server at ``demo.getpaperman.com``, which has the papers of a made-up
household:

- In the desktop program: ``paperman --server demo.getpaperman.com``
- In the app: enter ``demo.getpaperman.com`` as the server

When asked, choose any name and password. Give the same ones to the
desktop program and the app to work on the same papers from both, each
seeing what the other does. No one else sees your papers, which are a
copy for you alone: file, rename and scan as you like. They are deleted
once nothing has been connected to them for an hour.

Setting up a server
-------------------

Run the server on a computer which is always on, giving it the folder of
papers to serve:

.. code:: bash

   paperman-server --index --read-pages 4 /home/user/Documents/papers

``--index`` lets the desktop and the app search the text on the pages,
and ``--read-pages`` reads the pages of every stack in the background,
here four stacks at a time. Add a user for each person, which asks for
their password:

.. code:: bash

   paperman-server useradd alice

See :doc:`server` for building it and its options, and :doc:`systemd`
for running it as a service. To reach it from outside your own network,
put it behind a web server with HTTPS (see :doc:`deployment`).

Connecting the desktop
----------------------

Choose **File > Add server** and type the name or address of the machine
which runs the server, such as ``papers.local``. Given only a machine, as
here, Paperman looks for the server on its usual ports; give a port
(``papers.local:9000``) or a full address (``https://papers.example.com``)
if the server is somewhere else. The server's repositories appear in the
Folder pane beside your own, and Paperman attaches the server again each
time it starts.

The servers are kept in a file, ``client.conf`` (see `Connecting Clients
<server.html#connecting-clients>`_ for where it is), which can also be
added to from the command line:

.. code:: bash

   paperman-client add-server papers.local

To attach a server just once, start the desktop program with
``paperman --server papers.local``. When
the server has users, Paperman asks for a user and password the first
time and remembers the login. See `Connecting Clients
<server.html#connecting-clients>`_ for more.

A server which cannot be reached when the desktop starts is reported
once, and the desktop carries on without it.

Joining a server which keeps your papers encrypted
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Some servers keep each customer's papers encrypted, so that only their
own logins can open them (see `Keeping a Customer's Papers Encrypted
<server.html#keeping-a-customer-s-papers-encrypted>`_). On such a server
you start with an invite code rather than a password:

#. Add the server as above. When the login box comes up, click **I have
   an invite code**.
#. Enter your name, the invite code you were given, and a password of
   your own choosing, twice. No one else is told the password, not even
   whoever runs the server.
#. If you are the first to join, Paperman then shows your **recovery
   code**: eight groups of four letters and digits. Copy it, or save it to
   a file, and keep it somewhere safe, such as printed out or in a
   password manager, then tick the box to say so. It is shown only once.

The login is remembered, so Paperman does not ask again on this
computer, even after the server restarts. Another computer, or the
phone, logs in with the name and password.

If you forget your password, click **Forgot your password?** in the
login box and enter the recovery code, with a new password. No one else
can reset it: without the password or the recovery code, the papers
cannot be opened by anyone. Resetting it logs out every other computer
and phone, which then need the new password.

Each repository on the server then appears in the folder pane, named
with the server's address after it:

.. image:: images/server-labelled.png
   :alt: A repository on a server in the folder pane, with the server status in the status bar
   :target: _images/server-labelled.png

Server status
~~~~~~~~~~~~~

While a folder on a server is shown, the right of the status bar shows
the server status, from left to right:

- **⇅**, only while waiting for the server: how many requests are
  waiting, how much is still to come, and how long it has waited, once
  that is more than a few seconds
- **↑**: how much has been sent to the server
- **↓**: how much has been received from it
- the server's host name
- a light: **green** when all is quiet, **amber** while waiting for the
  server, and **red** when the server is not answering, or the news of
  changes made by others has stopped arriving

Click it for the details, kept up to date while open.

Working with a server
---------------------

A folder on a server works like one on the computer:

- **Filing:** stacks can be moved, stacked, renamed and deleted as
  usual (see :doc:`filing`). The server makes each change, and other
  desktops showing the same folder see it straight away.
- **Scanning:** choose a folder on the server in the scan panel, and the
  scan is sent to the server once it is saved (see :doc:`scanning`).
- **Finding:** searching a folder on the server is done by the server,
  which must be run with ``--index`` (see :doc:`finding`). **Read text
  (OCR)** asks the server to read the stack next.
- **Sharing:** printing, emailing and copying fetch the stacks first
  (see :doc:`sharing`).

The pages of a stack are fetched as they are shown, and kept, so a stack
opens quickly the next time.
