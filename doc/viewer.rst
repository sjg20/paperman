Paperman Viewer
===============

Paperman Viewer shows the pages of one file, quickly and without the rest
of Paperman: no folders, no scanning, nothing to set up. It opens:

- Paperman stacks (``.max`` files)
- PDFs
- images, such as JPEG, PNG and TIFF, including a TIFF with several
  pages

It only shows the file. Nothing in it changes the file, so it is safe to
look through papers with it. To file, stack or edit pages, use Paperman
itself.

Opening a file
--------------

Give it a file to show::

   paperman-viewer statement.max

Each file named opens in a window of its own. ``--page`` (``-p``) shows a
page other than the first, counting from 1::

   paperman-viewer -p 3 statement.max

With no file, it opens an empty window. Choose **Open** (Ctrl+O) in it,
or drop a file on it.

The window
----------

- The pages down the left side show the whole file at a glance: choose
  one to go to it. **F9** hides them, or shows them again
- The pages themselves are one under another: scroll through them, or
  drag them with the mouse
- The box at the top shows the page in the middle of the window: type a
  page into it to go there
- The zoom box shows how large the pages are: **Fit width** fills the
  width of the window, **Fit page** shows a whole page, and the sizes are
  of the page as it is (100% is its real size, as near as the screen
  allows). Ctrl and the mouse wheel zoom about the pointer
- The two turning buttons turn every page a quarter at a time, to read a
  page which was scanned on its side. This is only how it is shown: the
  file is not changed

Finding text
------------

**Ctrl+F** opens a bar to type into. Each place the words are found is
marked, and the first after the page shown is outlined. **Enter** goes to
the next, and **Shift+Enter** to the one before; **Esc** closes the bar.
Case is ignored, and the words may run over a line break.

Text is found in:

- a stack's pages which have been read for their text. Pages scanned
  before Paperman kept where each word is are found, but cannot be
  marked
- a PDF's text, as it is in the PDF

An image has no text to find.

Printing and saving
-------------------

**Print** (Ctrl+P) prints the pages, each fitted to the paper and turned
to suit it. The print window chooses which pages.

**Save as PDF** (Ctrl+S) writes the pages as a PDF, for sending to
someone who does not have Paperman. A stack's PDF has the text read from
its pages, so that the text can be found in it too.

**Properties** (Alt+Enter) shows what is known about the file: its size,
pages, page size and resolution, and the title, author and notes it was
given.

Keys
----

.. list-table::
   :widths: 30 70

   * - **Ctrl+O**
     - Open a file
   * - **Ctrl+P**
     - Print
   * - **Ctrl+S**
     - Save as PDF
   * - **Ctrl+F**
     - Find text; **F3** and **Shift+F3** go to the next and the one
       before
   * - **Page Down**, **Space**
     - Down a window's height; **Page Up** and **Shift+Space** go back
   * - **Home**, **End**
     - The first page, and the last
   * - **Left**, **Right**
     - The page before, and the next, when the pages fit the width
   * - **Ctrl++**, **Ctrl+-**
     - Larger, and smaller
   * - **Ctrl+0**
     - The pages' real size
   * - **W**, **F**
     - Fit the width, and fit a whole page
   * - **Ctrl+Left**, **Ctrl+Right**
     - Turn the pages left, and right
   * - **F9**
     - Hide the pages down the side, or show them
   * - **F11**
     - Full screen; **Esc** leaves it
   * - **Alt+Enter**
     - Properties
   * - **F1**
     - Open this page of the guide in the web browser
   * - **Ctrl+W**, **Ctrl+Q**
     - Close the window, and close every window

Getting it
----------

Paperman Viewer comes with Paperman on Windows, macOS and Linux:

- The Windows installer puts it beside Paperman, as
  ``paperman-viewer.exe``, with its own entry in the Start menu. With
  *Open .max files with Paperman Viewer* left ticked as it installs,
  opening a stack in Explorer shows it in the viewer. **Open with** offers Paperman
  Viewer for PDFs and images too
- The Mac disk image holds **Paperman Viewer** beside Paperman, to drag to
  Applications. It tells macOS what a stack is, so that the Finder opens
  a ``.max`` file in it, and offers it under **Open With** for PDFs and
  images
- The ``.deb`` installs it as ``paperman-viewer``, and tells the desktop
  what a stack is, so that opening a ``.max`` file in the file manager
  shows it in the viewer. **Open With** in the file manager offers
  Paperman Viewer for PDFs and images too
- The snap installs it as ``paperman.paperman-viewer``. A snap cannot tell
  the desktop what a stack is, so the file manager knows a ``.max`` file
  only if something else has told it, as the ``.deb`` does
- The AppImage runs the viewer when given ``--viewer`` first::

     Paperman-1.6-x86_64.AppImage --viewer statement.max

  or when run through a link to it named ``paperman-viewer``

Building it
-----------

It is built on its own, beside Paperman, with the same libraries::

   make paperman-viewer

or with qmake directly::

   qmake paperman-viewer.pro -o Makefile.viewer
   make -f Makefile.viewer

It reads the files with the same code as Paperman, so a stack shows the
same in both.
