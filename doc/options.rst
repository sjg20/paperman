Options
=======

**File > Options** sets how Paperman scans, looks, keeps files, and what
it may send. The dialog has a tab for each, described below. Press
**Help** or F1 in the dialog to come to the part of this page for the tab
shown. Nothing changes until you press **OK**.

Scan
----

Use scanner JPEG compression
   Have the scanner send colour and grey pages as JPEG, which is quicker
   over USB and makes smaller stacks. Untick it to have every page sent
   as it was scanned, which is slower but loses no detail.

Read the text of scanned pages (OCR)
   Read the words on each page after scanning, so that the stack can be
   searched for them and its text copied (see :doc:`finding`). Reading
   is done on this computer, in the background.

Pages read at once
   How many pages are read at the same time. More gets through a pile of
   scans sooner, but uses more of the computer while it does.
   **Automatic** reads half as many as the computer has processors.

Limit pages to scan
   Stop each scan after this many pages, counting each side of a sheet
   as a page. Untick it to scan until the feeder is empty.

Limit pages per stack
   Start a new stack after this many pages, so that a pile of one-page
   letters, say, comes out a stack each.

Blank pages
   What to do with a page which is blank:

   - **Record** keeps it
   - **Ignore if back page** leaves it out if it is the back of a sheet,
     which suits scanning both sides of letters printed on one
   - **Ignore** leaves it out wherever it is

   The slider says how little may be on a page for it to count as blank:
   a page is blank when no more than one part in *n* of it is dark, which
   **Coverage** shows as a percentage. Raise *n* if pages with a little
   on them are being left out.

Look
----

Colours
   Light or dark: **As the desktop** follows the computer's own setting,
   and changes when it does; **Light** and **Dark** keep to one (see
   :ref:`light-or-dark`).

Files
-----

Name new stacks
   How to name a stack scanned without a name, from the date and time it
   is scanned, with an example of the name it gives beside it. Leave it
   empty for the usual name (see :ref:`naming-new-stacks`).

Keep a record of what is done to the papers
   Write down each thing done to the papers of a repository on this
   computer, in a file kept with them, so that it can be looked back over
   in **View > Activity** (see :ref:`what-has-been-done`). Turning this
   off stops anything more being written; what is there already is kept.

Public group
   On Linux and macOS, the group to give the files Paperman makes, so
   that others in the group can use them too. Leave it empty to give
   them your own group, as other programs do.

Email with
   How to email stacks: with **Your mail program**, which is given the
   file to attach, or with **Gmail in your web browser**, into which the
   file is pasted (see :ref:`emailing`).

Updates and reports
-------------------

Check for a newer version once a day
   Ask getpaperman.com for the latest version and say in the status bar
   when there is a newer one. Only the version in use, the operating
   system, the processor and the kind of package are sent. Nothing
   identifies you or your papers.

After a crash
   What to do with the report Paperman writes when it crashes, the next
   time it starts: ask whether to send it to getpaperman.com, send it
   without asking, or never send it (see :ref:`when-paperman-crashes`).

Include the memory dump when sending without asking
   Shown on Windows only, where a crash also writes a memory dump. Tick
   it to send the dump with reports sent without asking. It helps find
   the cause, but may hold small pieces of what Paperman was working on,
   such as file names.

Assistant
---------

Use an AI assistant to help with filing
   Let Paperman ask an AI model to suggest names, folders and where to
   split a pile into documents (see :ref:`suggesting-a-name`). This is
   off at first, since it sends text from your papers to the model, which
   is not on this computer. The note in the tab says what is sent for
   each. Nothing is sent unless you ask.

Ask Claude with an API key from Anthropic
   Reach the model over the network, with a key of your own, which goes in
   the box below. :doc:`claude` says how to get one and what it costs.
   **Forget** removes the key from this computer.

Use Claude Code, if it is installed and signed in here
   Reach the model by running Claude Code. **Command** is how it is run:
   ``claude`` unless you set another.

Try it
   Ask the model something short with the settings as they are shown, to see
   whether an answer comes. If not, this says what is wrong.

Model
   Which model to ask. Opus is the most able, and Sonnet and Haiku cost
   less. Unless you choose one, this is Sonnet with an API key, where you pay
   for each question, and Opus with Claude Code. You can type the name of
   another.

Never look in
   Folders to keep from the model, one on each line, by their paths below
   the top of the repository. Nothing in them is searched, read or named
   when you ask about your papers (see :doc:`finding`), nor for an AI app
   which looks in them (see :doc:`mcp`).

Keep facts about the papers read to answer a question
   Keep what a paper is, who it is from and so on in its own file, so that
   the next question finds it sooner (see :doc:`finding`).
