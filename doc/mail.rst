Papers from Gmail
=================

Many bills never come on paper. Paperman can look through your Gmail for
those which are attached to a message, as PDFs or pictures, and add the ones
you choose to your repository. Use **File > Import > Gmail**.

.. image:: images/mail.png
   :alt: Five papers found in Gmail, each with who it is from, the subject, the date and the size. Three are ticked, and the button says Add 3 papers

- Paperman asks Google only to let it read your mail. It cannot send, change
  or delete anything, and a message which you have not read stays unread.
- It looks only when you ask it to. Google does the searching, and Paperman
  fetches who each message is from, its subject, its date and the names of
  the files attached, but not what the message says.
- Nothing attached is fetched until you choose to add it.
- This all happens between your computer and Google. Your mail is not sent
  to anyone else, nor to an AI model.

Setting it up
-------------

Google has to know which program is asking to read your mail. For now you need
a project of your own in Google's console for this, which is free and takes a
few minutes. Google calls it a *Personal mode* project: only you can sign in
with it, so it does not have to be approved by Google.

1. In your web browser, sign in to the Google account whose mail you want to
   look through. It has to be the same one.
2. Open Google's `page for setting up a personal project
   <https://console.cloud.google.com/auth/overview/personal>`_. A new project
   is made when you go on, unless you have one already.
3. For **Application type** choose **Desktop app**. Accept the terms of
   service if you agree to them, and press **Continue**.
4. Press **Download JSON** in the window which says that the client has been
   made. Google offers this file only once, so do it before you close the
   window.
5. Open the page of the `Gmail API
   <https://console.cloud.google.com/apis/library/gmail.googleapis.com>`_,
   check that the project just made is the one chosen at the top, and press
   **Enable**.
6. In Paperman use **File > Import > Gmail**, press **Choose the file** and
   choose the file from step 4. Paperman keeps what it needs from it, so you
   can delete the file.
7. Press **Sign in with Google**. Your web browser opens, and Google asks
   whether to let the project read your mail. Once you agree, you can close
   that page and go back to Paperman.

An account from work or a school may need its administrator to allow this.

Finding papers
--------------

Paperman looks as soon as you have signed in. After that, choose what to look
for and press **Look**:

- **Bills, statements and receipts** finds the PDFs in messages with words such
  as *invoice* or *amount due*. It misses some and finds some which are not
  bills. **Anything attached** finds every PDF and JPEG picture, except small
  pictures, which are mostly logos.
- Choose how far back to go.
- Type words to narrow it down. Anything which works in Gmail's own search box
  does here, such as ``from:riverbend`` or ``subject:renewal``.

It looks at 50 messages at a time, from the newest. Press **Look further back**
for the next 50. Mail which you sent, and what is in the spam folder or the
bin, is left out.

Those which you have not been shown before are in bold.

Adding them
-----------

Tick the papers you want, or press **Tick all**, and press **Add**. Each
becomes a stack in the folder **inbox** at the top of the repository shown,
which is made if it is not there. To put them somewhere else, open that folder
in Paperman's window and choose **The folder shown**.

**Edit > Undo** takes them out again. **View > Activity** shows which message
each one came from, for a repository on your computer.

Paperman remembers which papers you have added, so that they are not offered
again. Tick **Show those already added** to see them.

A file is left out if it is not really the PDF or picture that it says it is.
As with any attachment, do not add a paper if you do not trust who sent it.

Once papers are in the inbox, you can name and file them as you do a scan. The
assistant can do this for you if it is turned on: ask it to *sort my inbox*
(see :doc:`finding`). The text of those papers then goes to its AI model.

Stopping
--------

**Sign out** forgets your account, and tells Google that Paperman no longer
needs to read its mail. You can also do this from Google's side, on the `page
of what has access to your account
<https://myaccount.google.com/connections>`_.

What Paperman keeps about this is in the ``paperman`` folder of your settings,
which is ``~/.config/paperman`` on Linux. Only you can read these files, but
they are not encrypted:

- ``gmail.json`` has the details of your project and, while you are signed in,
  the token which lets Paperman read your mail
- ``mail-papers.json`` has your address, and Google's IDs for the papers you have
  been shown or have added

When it does not work
---------------------

**Google says that the Gmail API has not been used or is disabled.** Step 5
above is missing, or was done for another project. Google takes a few minutes
to notice, so wait a little and press **Look** again.

**Google says client_user_mismatch.** You signed in with a different account
from the one which made the project.

**Google wants you to sign in again.** This happens if you change your
password, take Paperman's access away or do not use it for months.

**Paperman goes on waiting for you to sign in.** Press **Cancel** and try
again. The web browser has to be on the same computer as Paperman.
