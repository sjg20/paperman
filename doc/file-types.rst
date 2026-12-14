File types
==========

Paperman keeps each stack in one of three types of file: its own
``.max`` file, a PDF or JPEG pictures. A stack changes from one type to
another when it is:

- copied with **Duplicate... > as Max**, **as PDF** or **as JPEG** (see
  :doc:`filing`), which leaves the original as it is
- stacked with a stack of another type, or dragged in from a file
  manager onto one, when it takes the type of the stack it joins
- scanned, since a scan is made as a ``.max`` file and becomes a PDF
  once it is over (see :ref:`scan-pdf`)
- converted with ``paperman -m``, ``-p`` or ``-j`` (see :doc:`cli`)

This page says what goes across in each case and what is lost.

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
a JPEG picture comes back as exactly that JPEG, so a stack can go from
``.max`` to PDF and back as often as needed without its pages losing
anything more.

A page which is not just a JPEG picture is drawn as a picture:

- A page which is only a picture, such as a black-and-white scan, is
  drawn at that picture's resolution, so that it comes out the size it
  was scanned at.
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
