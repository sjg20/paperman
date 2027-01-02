Finding
=======

Paperman finds stacks by their names and by the words on their pages.

Finding a stack in its folder
-----------------------------

To pick a stack out of a busy folder, type part of its name in the
**Find** box above the stack pane. The stacks whose names have those
letters in them are marked, and the rest are shown faintly. Every stack
stays where it is, so a stack found is still in the same place when you
have finished.

.. image:: images/find.png
   :alt: A month's bills with bill typed in the Find box: the power, gas and water bills are marked, the gas bill is selected and the other stacks are faint

The first stack found is selected, and shown in the preview pane. The
count beside the box says which one it is and how many there are, such as
*2 of 3*, or *None* if no name has the letters in.

- **Enter** (or **F3**, or the down arrow) goes to the next stack found,
  and **Shift+Enter** (**Shift+F3**, or the up arrow) to the one before.
  After the last comes the first again.
- **Ctrl+Enter** selects every stack found, to move, stack or delete them
  together.
- **Esc**, or the **Clear** button, stops finding: the stacks are all
  shown as usual, the one found is still selected and in view, and the
  keyboard works on it.

Going to another folder stops the finding too.

Searching
---------

**Edit > Search** (Ctrl+S), or **Search folder** in a folder's right-click
menu, searches the folder chosen and every folder inside it.

.. image:: images/search-dialog.png
   :alt: The search dialog, looking for the word warranty on the pages

Look for **Stack names** to find stacks by name, where part of a name is
enough, or **Text on the pages** to find them by the words on their
pages. When looking for words, the last one may be the start of a word,
so *warr* finds *warranty*.

The stack pane then shows the stacks found, from whichever folders they
are in, with a bar saying what was looked for. When looking for words,
the stacks with all of them are shown, best first, each turned to the
page which matches best: select one to see that page in the preview
pane. Words typed into the text pane, for a page which has not been
read, are found too, as are a stack's notes, title, author and keywords,
which turn it to its first page.

.. image:: images/search-results.png
   :alt: The stacks with warranty on a page, the manual selected at its warranty page

- **Locate folder** (Ctrl+Shift+L), in a stack's right-click menu, goes
  to the folder the stack is in, with the stack selected.
- Several stacks found can have the same name, such as a bill from each
  month. To change one of these, go to its folder first.
- **Return to folder** goes back to the folder as it was.

Searching for names uses a list of them kept at the top of the
repository, so that a large one need not be looked through each time.
Each search first brings the list up to date, by looking in the folders
which have changed. The first search after an upgrade may take a while,
as the list is made afresh.

Searching for words uses an index of them, kept in ``.paperindex`` at
the top of the repository and brought up to date each time you search.
After an upgrade which finds text an older Paperman did not, the index
is built again the first time you search, which takes a while in a large
repository.

A folder on a server is searched by the server, which must be run with
``--index`` (see :doc:`server`). While it is still building its index,
the bar says that some stacks may be missing.

:doc:`text-search` describes how all of this works underneath.

.. _ask-about-papers:

Asking about your papers
------------------------

**Edit > Ask about papers** (Ctrl+K) opens a pane beside your papers which
answers questions about those in the repository, or finds papers from a
description of them, with an AI model. It is part of the assistant, which
is off at first: tick **Use an AI assistant to help with filing** in the
**Assistant** tab of the options, and see :doc:`claude` for how to reach the
model.

Type a question, such as *when was the boiler last serviced, and what did
it cost?* The answer comes with the pages it is taken from. Click one to
open that stack at that page, or **Details** to see the words on the page
which show it and what was looked for. A question can follow on from the one before,
such as *and the time before that?*

.. image:: images/ask-pane.png
   :alt: The pane beside the stacks, with the power bills which it was asked for

It knows what you are looking at, so a question can be about that:

- *Who is this from?* or *Which of these are bills?* is about the stacks
  you have selected.
- *What is in here?* is about the folder shown.

Ask to be shown papers, such as *show me all the power bills*, and they
take the place of the folder, as the results of a search do. **Return to
folder** goes back. The link under the answer brings them up again, and the
next question can be about them, such as *which of these was the most
expensive?*

Ask for papers to be named or filed too, such as *name these by who they
are from and the month*, or *file the scans in the inbox*. It can split a
pile of papers, put pages together and throw things away as well, or go
through a whole folder, such as with *sort my inbox*. See
:ref:`file-by-asking`.

The pane takes its room from the page view, so the stacks stay as they
are. Drag its edge to make it wider, or its title to put it on the other
side or in a window of its own. **Escape** goes back to the stacks. It is
there again the next time you start Paperman, unless you close it.

An answer takes several steps, which the pane shows as they are done:

- Paperman looks for the words of the question, tells the model what it
  found, and asks what else to look for. The model can ask for papers of
  certain dates, which go by the date of the file.
- It can also look by the facts kept about papers, such as bills from one
  company over a certain amount, for those which have them. It is given
  these with each paper found, so it need not always read them again.
- The model asks for the text of pages which look likely, and Paperman
  reads them.
- This goes on until the model can answer, or has been asked six times.
  **Stop** gives up.

The model can only ask for a search, for what is in a folder, or for the
pages of a stack which it has been told of. It cannot see anything else on
the computer, nor change anything itself: whatever it would do is only
suggested, and is for you to agree to.

.. _file-by-asking:

Naming and filing by asking
~~~~~~~~~~~~~~~~~~~~~~~~~~~

Ask in the pane for papers to be renamed, moved, or both. They can be the
stacks you have selected, those just found, or any others which you can
describe, in any folder. The model reads them and suggests what to do,
going by how the papers in each folder are named.

You can also ask it to:

- make a folder, such as *make a folder for the 2027 tax papers*. It also
  suggests one if you ask for papers to be filed and there is nowhere for
  them to go.
- split a stack, such as *this is a pile of letters: split it up and file
  each one*. It reads the pages to see where each document starts.
- put stacks together, such as *these are three parts of the same report*.
  Their pages go in the order listed.
- throw papers away, such as *delete the blank ones*. They go to the trash,
  from where they can be put back. It cannot delete anything for good.

.. image:: images/ask-changes.png
   :alt: Three scans with a name and a folder suggested for each, and buttons to agree

Nothing is changed until you say so:

- Clear the tick beside anything you do not want, then press **Do it**.
  **Cancel** leaves everything as it is.
- Double-click a line to look at the stack first. Hold the mouse over it to
  see the folders in full.
- To have something else suggested, say what: *put the year first*, or *the
  second one is Laura's*.
- One which cannot be done says why, such as that there is no such folder.
- A stack which is to be split lists the pages which go into each new one.
- A new folder has a tick of its own. Clear it, and nothing is put there.

All of it is one step for **Edit > Undo**. If a folder has a stack with the
same name, the one which moves there gets a number after its name. A folder
which was made goes again too, unless something else is in it by then. **View
> Activity** lists each change as the assistant's, and can put back a stack
which was moved, renamed or deleted later on.

A PDF or a Paperman stack takes pages from any type of file, but a JPEG stack
takes only those of another.

Going through many papers
~~~~~~~~~~~~~~~~~~~~~~~~~

Something can be done to more papers than the model can read at once, such as
*sort my inbox* or *name everything in this folder by who it is from and the
month*. It can be for the stacks in one folder or several, or for all those
you have selected. Paperman goes through them 12 stacks at a time, giving the
model the first three pages of each, and lists what it suggests for those.

A bar below the list says how far it has got:

- **Do it and go on** does what is ticked, then looks at the next stacks.
- **Next** goes on without doing what is listed.
- **Finish** leaves the rest as they are. You can still do what is listed.

If what it suggests is not what you want, say so, as with any other question:
*put the year first*, or *leave the school letters here*. It suggests again
for the same stacks, and bears it in mind for the rest.

Nothing more is read or sent until you go on, except that stacks which need
nothing done are passed over, up to 60 of them at a time. Each lot is a step
of its own for **Edit > Undo**. The place it has got to is forgotten when
Paperman closes, but those already filed are no longer in the folder, so just
ask again.

What is kept and sent
~~~~~~~~~~~~~~~~~~~~~

With the answer, the model says what each paper it read is: what kind of
document, who it is from, its date, its main amount and so on. Paperman
keeps these facts in the paper's own file, so that the next question finds
it sooner. **Details**, under the answer, lists what was kept:

- Only a stack with no facts is given any, so those you have put right are
  never replaced. The stack keeps its date.
- An amount which is not on the pages read is dropped.
- PDFs, and stacks which belong to another user, are left alone.
- **View > Activity** lists each as the assistant's. To correct or remove
  facts, see :doc:`filing`.
- To keep none, clear **Keep facts about the papers read to answer a
  question** in the **Assistant** tab of the options.

.. note::

   What is sent to the model is your question and those before it in the
   pane, the names of folders, which folder is shown and the names of the
   stacks selected, the names of stacks which the searches find with any
   facts kept about them, and the text of the pages read.
   These can be from anywhere in the repository. To keep some of it out,
   list the folders under **Never look in** in the **Assistant** tab of the
   options: nothing in them is searched, read or named, and each answer
   says which were left out. **Details**, below each answer, lists what
   the model was told of.

**About my filing...** opens some notes on where things are, such as which
folder has the power bills and what an abbreviation stands for. The model is
given these with each question, so it looks in the right place sooner.
**Draft** has the model write some, from the names of folders and of some of
the stacks in them, for you to correct. The notes are kept in
``.paperguide`` at the top of the repository, so they are shared by everyone
who uses it.

Answers are only as good as what can be found, and the model can make
mistakes, particularly when adding up. Check an answer against the pages it
gives, above all where something depends on it.

- Pages whose text has been read are found by what they say. Others are
  found only by the name of the stack and the folders it is in, though a
  page is then read, if ``tesseract`` is installed, when the model asks for
  it.
- The first time, Paperman goes through the text of the whole repository to
  make an index, which can take an hour or more for a large one. Questions
  can be asked meanwhile, and the pane says how far it has got. The index
  is kept on the computer, not in the repository.

.. _ask-server:

Papers on a server
~~~~~~~~~~~~~~~~~~

The pane works for a repository on a server too. The server searches and
reads its papers, and Paperman passes what it finds to the model from your
computer, with the AI command which you have set up there. So the server needs
no AI of its own, and it is told what words to look for but not your question.

- The server must be recent enough, else the pane says that it needs a later
  version.
- To find papers by what their pages say, the server must be run with
  ``--index`` (see :doc:`server`). Without it they are only found by name,
  which the pane says. A page which has not been read is read by the server
  when the model asks for it, if it has ``tesseract``.
- Papers can be named, filed and changed by asking too. The server is asked
  for one thing at a time, so many changes can take a while. If some cannot be
  done, the pane says so, and **Edit > Undo** puts back only those which were.
- A folder which was made stays there when this is undone.
- No facts are kept with the papers read. Facts which they have already are
  used.

An AI app, such as Claude Code, can also look in your papers for itself (see
:doc:`mcp`).

Reading the text of pages
-------------------------

Searching by words needs the text of the pages, which Paperman reads
from each page's picture (optical character recognition, or OCR) with
``tesseract``; see :doc:`install` for adding it.

- Once a scan is saved, Paperman reads its pages in the background. The
  option **Read the text of scanned pages (OCR)** in **File > Options**
  turns this off.
- Reading takes longer than scanning: a second or so for a page, with
  several pages read at a time. Paperman reads half as many at once as
  the computer has processors, up to sixteen, unless **Pages read at
  once** in **File > Options** says otherwise. While there are pages
  left, the status bar says how many, such as *Reading text: 1,204 pages
  in 3 stacks*.
  Paperman can be used as usual meanwhile, and a stack still to be read
  can be renamed, moved or have its folder refreshed.
- Click that, or choose **View > Background work** (Ctrl+B), to see the
  stacks waiting, in the order they are read. **Pause** holds the
  reading back while the computer is wanted for something else; **Remove
  from list** drops the stacks selected; **Stop reading** drops them
  all. Pages already read keep their text, and **Read text (OCR)** reads
  the rest of a stack another time.
- Quitting with pages left asks first. The stacks are not forgotten:
  Paperman carries on with them, from where it stopped, shortly after it
  next starts.
- Each page keeps its words, with where each one is, in the stack's
  ``.max`` file, so they go with the page when it is stacked, unstacked
  or copied. Turning a page drops its text, since the words are no
  longer where they were, and the page is then read again by itself,
  unless the reading of scanned pages is turned off. Cropping a ``.max``
  page keeps its words, and leaves out those on the part cut away.
- **Read text (OCR)** (Ctrl+T), under **Process...** in a stack's
  right-click menu, reads stacks scanned
  before, or with the option off.
- The text pane shows the text read from the page shown, and its **OCR**
  button reads that page again (see :doc:`desktop`).
- The PDFs Paperman makes keep the text, so other programs can search
  them and the text can be copied from them.

A server reads the stacks it holds itself, when it is run with
``--read-pages`` (see :doc:`server`); **Read text (OCR)** on a stack
there asks the server to read it next. From the command line,
``paperman --ocr`` reads every stack in a folder and ``paperman
--search`` searches what has been read (see :doc:`cli`).
