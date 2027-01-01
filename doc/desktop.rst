The Desktop
===========

The desktop view is the window's main view. It shows your folders, the
stacks in the folder chosen, and the stack selected.

.. image:: images/desktop-labelled.png
   :alt: The Paperman window, with each part labelled
   :target: _images/desktop-labelled.png

The parts of the window are called:

Menu bar
   Across the top: every action, for the whole window.

Main toolbar
   Below the menu bar: change the view, print and scan.

Folder pane
   On the left: each repository and the folders in it, here a folder
   for each month.

Stack toolbar
   Above the stacks: move between stacks, turn and flip their pages.

Find
   In the stack toolbar: pick out the stacks whose names match.

Stack pane
   In the middle: the stacks in the folder chosen.

Stack
   One document. It shows its name, the name of the page shown and the
   page itself, with arrows to turn it. The one outlined is selected.

Page toolbar
   Above the pages: select, reorder, turn and zoom pages.

Page list
   The pages of the stack selected.

Page viewer
   The page, as it was scanned, with any notes written on it.

Text pane
   The text read from the page (OCR), for finding it by what it says.

Status bar
   Along the bottom: about the stack and page selected, and what
   Paperman is busy with (see `Work which takes a while`_).

The Page toolbar, Page list, Page viewer and Text pane together make up
the **Preview pane**, on the right.

Beside the desktop view there is the **Page view**, which gives the
whole window to a stack's pages, and the **Scan panel**, a window of its
own for scanning (see :doc:`scanning`). The **Ask pane**, which answers
questions about your papers and helps to file them, opens on the right of
either view (see :ref:`ask-about-papers`).

Work which takes a while
------------------------

Printing, converting a stack to another type, unfolding a booklet and
bringing the text index up to date all take a while for a large stack,
and show a bar in the status bar as they go. Reading the text of scanned
pages goes on in the background, and shows a count there (see
:doc:`finding`).

**View > Background work** (Ctrl+B) shows all of this in one window,
which can stay open while Paperman is used:

- At the top, each piece of work under way with how far it has got.
  Select one and press **Stop** to give it up: a conversion stopped
  part-way leaves nothing behind, and a search stopped while the index
  is brought up to date looks through what has been indexed so far.
  A question put to the AI assistant is listed here too, and can be
  given up, as can the fetching of stacks from a server for printing or
  sending. Changes on their way to a server are listed to watch: each
  is something you did, so they are not dropped. **Stop** is greyed out
  for work which cannot be stopped.
- Below, the stacks waiting to have their text read, where the reading
  can be paused or stopped.

.. _what-has-been-done:

What has been done
------------------

Paperman keeps a record of what is done to the papers in a repository:
each scan, with its pages; each stack renamed, moved, deleted, stacked or
split; each page turned, cropped or removed; text being read; each folder
made, renamed or moved; and each undo. **View > Activity** (Ctrl+H) shows it, in a window which can stay
open while Paperman is used:

.. image:: images/activity.png
   :alt: The Activity window, listing a morning's post being scanned, split by the assistant and filed, with the line for moving the gas bill chosen, a note saying where it is now, and the Put back button

- The newest thing is at the top, with who did it: you, the assistant
  (for a name or a split it suggested and you accepted) or Paperman
  itself, reading text in the background.
- Things done as one step are under one line, which opens to show them:
  the pages of a scan, the stacks named together, the stacks a pile was
  split into.
- Something which has since been undone is greyed, and the undo is a
  line of its own.
- Choose a line, or move through the list with the arrow keys, and the
  stack it is about is shown in the main window, selected, and turned to
  the page if the line is about one. The stack is shown where it is
  *now*: it is followed through whatever was renamed or moved since,
  folders included, so a line from days ago still leads to it. A line
  about a folder shows that folder. The note below the list says
  where that is, or that the stack has since been deleted.

- **Put back** returns the stack to where it was, and as it was named,
  before the line chosen was done: a stack which was renamed gets its
  old name, one which was moved goes back to the folder it left, and one
  which was deleted comes back from the trash to the folder it was in.
  It works from where the stack is now, so a line from several steps ago
  takes it back past everything since. For a line with others under it,
  such as the names the assistant gave to a batch of stacks, every one of
  them is put back. This works however long ago the thing was done, long
  after **Edit > Undo** has forgotten it, and is itself a step which can
  be undone. The button is greyed when there is nothing to put back: the
  line did not rename, move or delete anything, it has been undone, the
  name is now taken by another stack, or a deleted stack is no longer in
  the trash.
- **Show** cuts the list down to what you did, what the assistant did,
  or what Paperman did by itself.

This makes it possible to look back over what was filed, by you or by
the assistant, and put right anything which went to the wrong place.

The record is kept with the papers, in the repository, so it is the same
from whichever computer they are used. To keep none, untick **Keep a
record of what is done to the papers** in **File > Options**, *Files*:
nothing more is written, and what is there already stays. Small moves
of a stack about the desk are not recorded.

For a folder on a server, the window shows the record which the server
keeps, with what everyone who uses that server has done there, and
follows it as they do more. Choosing a line goes to the stack as it
does for one on this computer. **Put back** does not yet work on a
server's stacks, and a server too old to keep a record is said to be.

Main toolbar
------------

.. list-table::
   :widths: 10 90

   * - |main-swap|
     - Swap between the desktop view and the page view
   * - |main-print|
     - Print the stack selected (Ctrl+P)
   * - |main-options|
     - Change the scanning options
   * - |main-pscan|
     - Open the scan panel (F6)
   * - |main-camera|
     - Open the camera panel, to photograph pages (F7); see
       :doc:`scanning`

Folder pane
-----------

The folder pane shows each repository and the folders in it. Click a
folder to show its stacks; click the arrow beside it to see the folders
inside.

- **Edit > Go to folder** (Ctrl+F or F4) finds a folder by part of its
  name, which is quicker than opening one level after another:

  .. image:: images/go-to-folder.png
     :alt: Going to a folder by typing jun, which finds bills/2026/06jun

- **View > Filter year/month** (Ctrl+Shift+F) hides the folders named for
  another year or month, leaving this year's and this month's, for those
  who file by month (see :doc:`getting-started`).

Stack toolbar
-------------

.. list-table::
   :widths: 10 90

   * - |stack-pprev|
     - Turn the stack selected to its previous page
   * - |stack-pnext|
     - Turn it to its next page
   * - |stack-prev|
     - Select the stack before
   * - |stack-next|
     - Select the stack after
   * - |stack-rleft|
     - Turn every page of the stacks selected to the left (Alt+Shift+Left)
   * - |stack-rright|
     - Turn every page of them to the right (Alt+Shift+Right)
   * - |stack-hflip|
     - Flip every page of them from left to right
   * - |stack-vflip|
     - Flip every page of them upside down
   * - **Find**
     - Type a few letters to pick out the stacks whose names have them
       in, with the rest shown faintly; **Enter** goes to the next one
       found and **Clear** stops (see :doc:`finding`)

Stack pane
----------

Each stack in the folder is shown with its name, the name of the page
shown (by default, when it was scanned) and a picture of that page.
Below a stack of more than one page are its page count and arrows to turn
its pages. A stack with a cover is shown by its cover, like a closed
book (see `Cropping`_).

- Click a stack to select it, Ctrl-click to add more, and **Edit > Select
  all** (Ctrl+A) to select every one. The arrow keys move from stack to
  stack, scrolling the desk as needed to show the one selected.
- Drag a stack to put it where you want it on the desk. To move the
  stacks selected by a little, hold Alt and press an arrow key: each
  press nudges them a short way, and a run of presses is undone
  together.
- To pick several with the keyboard, hold Ctrl with the arrow keys: an
  outline moves round a stack's name without selecting it, and
  Ctrl+Space adds that stack to those selected, or takes it away. The
  preview stays with what is selected, since that is what a menu item
  or a shortcut works on.
- **Tools > Arrange** lines the stacks up by name, by date or by size,
  smallest first, or leaves them where you put them.
- Double-click a stack to open it in the page view.

Anything done to stacks can be undone with **Edit > Undo** (Ctrl+Z).

To see the stacks as a list instead, choose **View > As Details**. Each
stack has a row, with its name, how many pages it has, its size and when
it last changed. Click a column's heading to sort by it, and again to
reverse the order; drag the edge of a heading to make a column wider.
The list works as the desk does: the stacks you pick in it are the ones
the menus, the toolbar and the shortcuts act on, a double-click opens
one, as does Enter (Cmd+O on a Mac), F2 renames it, and it can be dragged
to a folder. Paperman
remembers the choice, the order and the widths for next time.
**View > As Icons** goes back to the desk.

Preview pane
------------

The preview pane shows the stack selected: the **Page list** of its pages
down the side, the **Page viewer** with the page itself, and the **Text
pane** below it.

The green tick by each page in the page list marks it to keep: click it
to mark the page to be removed instead, as the blank pages from a scan
can be.

Drag pages by their images in the page list to put them in a new order:
select one, or Ctrl-click to select more, and drag them to where they
should go, shown by a line between the pages. To select several at once,
drag across them starting from a caption or a gap between pages. Ctrl with an arrow key moves the pages
selected one place earlier or later.
**Undo** puts them back. A stack on a server cannot be reordered yet.

Page toolbar
~~~~~~~~~~~~

.. list-table::
   :widths: 10 90

   * - |page-selectmode|
     - Select pages: click one, and Ctrl-click to add more
   * - |page-movemode|
     - Select and reorder pages, as the select tool does
   * - |page-scanmode|
     - Show each page as it is scanned
   * - |page-infomode|
     - Show and change the stack's title, author, keywords and notes,
       and the facts kept about the document (see :doc:`filing`)
   * - |page-save|
     - Save the changes made to the stack's pages
   * - |page-revert|
     - Go back to the stack as it was last saved
   * - |page-rleft|
     - Turn the page to the left
   * - |page-rright|
     - Turn the page to the right
   * - |page-hflip|
     - Flip the page from left to right
   * - |page-vflip|
     - Flip the page upside down
   * - |page-crop|
     - Cut away the edges of the page: see `Cropping`_
   * - |page-zoomfit|
     - Fit the whole page in the page viewer
   * - |page-zoomorig|
     - Zoom to the smallest size at which the page can still be read
   * - **Zoom box**
     - The zoom, as a percentage, which can also be typed in
   * - |page-zoomout|
     - Zoom out
   * - |page-zoomin|
     - Zoom in

Text pane
~~~~~~~~~

.. list-table::
   :widths: 20 80

   * - **OCR**
     - Read the text of the page again
   * - **Flip View**
     - Put the text beside the page rather than below it, or back
   * - **Clear**
     - Clear the text
   * - **Copy**
     - Copy the text to the clipboard

Cropping
--------

Press |page-crop| to crop the page shown. A box appears around the whole
page. Drag on the page to draw a new box around the part to keep, and
anything outside it is shaded. Drag an edge or corner to adjust the box,
or use these buttons to set it:

.. list-table::
   :widths: 20 80

   * - |page-crop-content|
     - Put the box around what is printed on the page. Where the scanner's
       dark background shows around the sheet, the box stops at the edge
       of the paper instead
   * - |page-crop-full|
     - Put the box around the whole page

Then use the buttons on the right of the bar:

.. list-table::
   :widths: 20 80

   * - |page-crop-page|
     - **Crop page**: crop just this page. Pressing Enter does the same
   * - |page-crop-stack|
     - **Crop stack**: crop every page in the stack to the same part of the
       page. Pressing Shift+Enter does the same
   * - |page-crop-trim|
     - **Trim stack to content**: crop every page to what is printed on that
       page. A page with little on it ends up small
   * - |page-crop-cover|
     - **Set cover**: make the part marked the stack's front cover, such as
       the front of a book's dust jacket scanned flat, without cropping
       anything. With the whole page marked, the whole page is the cover.
       A stack has one cover, so this takes it from any other page. The
       desktop then shows the stack by its cover. Only a ``.max`` stack on
       this computer can have a cover for now
   * - |page-crop-cancel|
     - **Cancel**: leave the page as it is. Pressing Escape does the same

**Edit > Undo** puts back everything a crop removed. A ``.max`` page keeps
its whole image when it is cropped, with the part to show, so nothing is
lost, the picture is not made any worse and the file hardly grows. Its
words stay too: only those on the part shown are searched and copied, and
undo brings back the rest. Older versions of Paperman show such a page
whole.

Since nothing is lost, a cropped ``.max`` page can be shown whole again at
any time: right-click it in the page list and choose **Uncrop page**. This
can be undone too. A stack on a server needs a server new enough to do
it.

Pressing |page-crop| on such a page shows all of it, with the box where
the crop is, so the crop can be made bigger as well as smaller. Putting
the box around the whole page and choosing **Crop page** uncrops it.
**Crop stack** then gives every page the same part of its whole page.
**Trim stack to content** works from what each page shows, as before.

On the desktop, a stack with a cover takes the cover's size. On the cover
page it shows just the cover, and its other pages are shrunk to fit that
size, so that the stack looks like the book when it is closed and stays
the same size as its pages are turned. Setting a cover does not turn the
stack to the cover page, and the page list still shows each page whole.

The page which is the cover has a small book by it in the page list. When
the crop bar is opened on that page, the box starts around the cover, so
that it can be adjusted. Right-click the page in the page list and choose
**Clear cover** for the stack to have no cover. A cover follows the page
when it is turned, flipped or cropped, going if a crop cuts all of it
away, and **Edit > Undo** puts back the cover there was.

.. note::

   A crop is not a safe way to remove something private. A PDF keeps the
   whole page and only shows part of it, and a ``.max`` stack keeps the old
   page in the file so that it can be brought back.

Page view
---------

Double-click a stack, or press |main-swap| in the main toolbar, to give
the whole window to the stack's pages. The same button goes back to the
desktop view.

.. image:: images/page-view.png
   :alt: The page view, showing the signature page of a long agreement

.. _light-or-dark:

Light or dark
-------------

Paperman follows the desktop's light or dark theme. To choose one or the
other whatever the desktop does, use **Colours** in the **Look** tab of
**File > Options** (see :doc:`options`).

.. image:: images/desktop-dark.png
   :alt: The Paperman window in the dark theme

.. |main-swap| image:: images/icons/main-swap.png
.. |main-print| image:: images/icons/main-print.png
.. |main-options| image:: images/icons/main-options.png
.. |main-pscan| image:: images/icons/main-pscan.png
.. |main-camera| image:: images/icons/main-camera.png
.. |stack-pprev| image:: images/icons/stack-pprev.png
.. |stack-pnext| image:: images/icons/stack-pnext.png
.. |stack-prev| image:: images/icons/stack-prev.png
.. |stack-next| image:: images/icons/stack-next.png
.. |stack-rleft| image:: images/icons/stack-rleft.png
.. |stack-rright| image:: images/icons/stack-rright.png
.. |stack-hflip| image:: images/icons/stack-hflip.png
.. |stack-vflip| image:: images/icons/stack-vflip.png
.. |page-selectmode| image:: images/icons/page-selectmode.png
.. |page-movemode| image:: images/icons/page-movemode.png
.. |page-scanmode| image:: images/icons/page-scanmode.png
.. |page-infomode| image:: images/icons/page-infomode.png
.. |page-save| image:: images/icons/page-save.png
.. |page-revert| image:: images/icons/page-revert.png
.. |page-rleft| image:: images/icons/page-rleft.png
.. |page-rright| image:: images/icons/page-rright.png
.. |page-hflip| image:: images/icons/page-hflip.png
.. |page-vflip| image:: images/icons/page-vflip.png
.. |page-crop| image:: images/icons/page-crop.png
.. |page-crop-content| image:: images/icons/page-crop-content.png
.. |page-crop-full| image:: images/icons/page-crop-full.png
.. |page-crop-page| image:: images/icons/page-crop-page.png
.. |page-crop-stack| image:: images/icons/page-crop-stack.png
.. |page-crop-trim| image:: images/icons/page-crop-trim.png
.. |page-crop-cover| image:: images/icons/page-crop-cover.png
.. |page-crop-cancel| image:: images/icons/page-crop-cancel.png
.. |page-zoomfit| image:: images/icons/page-zoomfit.png
.. |page-zoomorig| image:: images/icons/page-zoomorig.png
.. |page-zoomout| image:: images/icons/page-zoomout.png
.. |page-zoomin| image:: images/icons/page-zoomin.png
