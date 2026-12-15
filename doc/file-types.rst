File types
==========

Paperman keeps each stack in one of three types of file: its own
``.max`` file, a PDF or JPEG pictures.

Which to use is up to you. A ``.max`` file is the faster of the two for
Paperman: the small pictures of its pages show at once, and adding or
removing a page is quick however large the stack (see
:ref:`file-speed`). A PDF can be opened by any other program. Keeping
stacks as ``.max`` files costs little when a PDF is only needed now and
then, since Paperman makes one whenever it is wanted: **Copy as PDF**
(Ctrl+C) puts a stack on the clipboard as a PDF, and **Email > as PDF**
sends it as one (see :doc:`sharing`). New scans are kept as PDFs unless
set otherwise (see :ref:`scan-pdf`).

A stack changes from one type to another when it is:

- copied with **Duplicate... > as Max**, **as PDF** or **as JPEG** (see
  :doc:`filing`), which leaves the original as it is
- stacked with a stack of another type, or dragged in from a file
  manager onto one, when it takes the type of the stack it joins
- scanned, since a scan is made as a ``.max`` file and becomes a PDF
  once it is over (see :ref:`scan-pdf`)
- converted with ``paperman -m``, ``-p`` or ``-j`` (see :doc:`cli`)

This page says what goes across in each case and what is lost, and how
the types compare for speed and size (see :ref:`file-speed`).

What each type keeps
--------------------

.. list-table::
   :header-rows: 1
   :widths: 46 18 18 18

   * -
     - .max
     - PDF
     - JPEG
   * - The pages, as pictures
     - Yes
     - Yes
     - Yes, a file for each page
   * - Each page's resolution, and so its paper size
     - Yes
     - Yes
     - No
   * - Black-and-white pages, exactly as scanned
     - Yes
     - Yes
     - No
   * - Page names
     - Yes
     - Yes
     - No
   * - When each page was scanned
     - Yes
     - Yes
     - No
   * - The words read from each page, and where they are on it
     - Yes
     - Yes
     - No
   * - Page settings, such as which part is the stack's cover
     - Yes
     - Yes
     - No
   * - The stack's author, title, keywords and notes
     - Yes
     - Yes
     - Yes, with ``exiftool`` installed
   * - Facts found by the assistant, and the stack's other settings
     - Yes
     - Yes
     - No

What a type cannot keep is left out of the copy, and the original keeps
it. Words which do not go across are read again from the pages (see
:doc:`finding`).

A ``.max`` file also holds an earlier copy of each page which has been
cropped, so that the crop can be undone. That copy is not taken across:
the new file has the page as it is now. **Edit > Undo** history stays
with the original too.

From .max to PDF
----------------

Everything in the table goes across. How each page's picture is put in
depends on how the ``.max`` file holds it:

- A page the scanner sent as a JPEG, as most colour and grey scans are,
  goes in as it is, so nothing is lost.
- A black-and-white page goes in exactly as it is, compressed without
  loss.
- Any other grey or colour page is encoded as a JPEG, which loses a
  little detail but keeps the PDF small.

The PDF also gets a layer of text from the words read, so that other
programs can search it and copy from it.

From PDF to .max
----------------

Paperman keeps its own details in the PDFs it makes, so a PDF which
Paperman made comes back with everything in the table. A page which is
a JPEG picture comes back as exactly that JPEG, and a black-and-white
page as exactly the page it was, so a stack can go from ``.max`` to PDF
and back as often as needed without its pages losing anything more.

Other pages are drawn as pictures:

- A page which is only a picture, such as a scan made by another
  program, is drawn at that picture's resolution, so that it comes out
  the size it was scanned at.
- Any other page, such as one with text and drawings, is drawn at 300
  dots per inch. Its text can still be read, but becomes part of the
  picture.
- A page which is turned or cropped in the PDF is drawn as it is shown,
  so the part cropped away is gone from the ``.max`` file.
- To save room, a page with hardly any colour is kept as grey, and one
  with no shades of grey as black and white, so faint colour or shading
  can be lost.

A PDF made by another program keeps its author, title and keywords. Its
own text does not go across, so Paperman reads the pages again. Links,
form fields, bookmarks, comments, attachments and signatures are left
behind.

To JPEG
-------

Each page becomes a JPEG picture of its own, named after the stack with
the page number, such as ``letter_p1.jpg``. Only the pictures and the
stack's author, title, keywords and notes go across, the last only with
``exiftool`` installed. Each page is encoded as a JPEG again, even one
which was a JPEG already, so it loses a little detail. A black-and-white
page becomes a grey picture, which is larger and less sharp. The
pictures do not record their resolution, so other programs may show
them at the wrong size.

From JPEG
---------

A JPEG picture put into a PDF is encoded again, losing a little detail.
Put into a ``.max`` file it is not encoded as a JPEG again, though it
takes more room than the JPEG did, and as with a page from a PDF, one
with hardly any colour is kept as grey. Its author, title, keywords and
notes go across.

.. _file-speed:

Speed and size
--------------

The pages a scanner sends as JPEG pictures are kept as they are in both
a ``.max`` file and a PDF, so a grey or colour page takes the same room
in either. The two differ in how they hold black-and-white pages, and in
how much work it is to show a stack and to change it.

These figures are for stacks of 50 letter pages scanned at 300 dots per
inch, read from a local disk on a desktop computer. Another computer
gives other times, but much the same differences between the two:

.. list-table::
   :header-rows: 1
   :widths: 46 27 27

   * -
     - .max
     - PDF
   * - Room taken by a black-and-white page
     - about 30 KB
     - about 60 KB
   * - Room taken by a grey or colour page
     - about 600 KB
     - about 600 KB
   * - Showing the small pictures of the pages, as on the desktop and in
       the page list
     - at once, since they are kept in the file
     - 20 to 30 ms each for a grey or colour page, which is drawn
   * - Showing a black-and-white page in full
     - under 1 ms
     - about 3 ms
   * - Showing a grey or colour page in full
     - 10 to 20 ms
     - 15 to 25 ms
   * - Adding a page
     - about 10 ms
     - 30 to 100 ms
   * - Removing a page
     - under 1 ms
     - 25 to 125 ms

A ``.max`` file is changed in place, so adding or removing a page takes
as long in a large stack as in a small one. A PDF is written out again
in full each time, so the time grows with the stack, and a PDF on a
network drive is written across it again.

So a ``.max`` file suits a stack which is still changing, such as one
being sorted or scanned into, and one which is mostly black-and-white
pages. A PDF suits a stack which is finished, and is what other
programs can open. A scan is made as a ``.max`` file for the same
reason, and becomes a PDF only once it is over (see :ref:`scan-pdf`).

Changing type takes time too:

- Making a PDF from a ``.max`` file takes about 1 ms for each JPEG page
  and 20 ms for each black-and-white page. A Paperman server does the
  same the first time the mobile app shows a ``.max`` stack, and keeps
  the PDF for next time (see :doc:`app`).
- Making a ``.max`` file from a PDF takes about 6 ms for each JPEG page
  and 10 ms for each black-and-white page. A page which is drawn as a
  picture (see above) takes longer: about 150 ms for a letter page at
  300 dots per inch.
