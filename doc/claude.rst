Connecting Claude
=================

Some things in Paperman are done by Claude, an AI model made by Anthropic:

- answering questions about your papers, in the pane which **Edit > Ask
  about papers** (Ctrl+K) opens (see :doc:`finding`)
- naming, filing and splitting papers, by asking in that pane or with
  **Process...** in the menu of a stack (see :doc:`filing`)

Claude is not part of Paperman and does not run on your computer, so you
need an account with Anthropic, and these are off until you turn them on.

.. _which-way:

Which way to choose
-------------------

.. list-table::
   :header-rows: 1
   :widths: 24 38 38

   * - Way
     - Choose it if
     - What it costs
   * - `An API key`_
     - you want the simplest way, have the Paperman snap, or have never
       heard of the others
     - Anthropic charges you for each question
   * - `Claude Code`_
     - you use Claude Code already, or pay for a Claude subscription
     - It counts towards the limits of your subscription
   * - :doc:`An AI app <mcp>`, such as Claude Desktop
     - you would rather ask in the app, along with other things. It can
       find and read your papers but not change them, and Paperman's own
       pane does not need it
     - Whatever the app does

What is asked with an API key does not come out of a subscription to Claude,
such as Pro: the two are paid for separately. The Max, Ultra and Team plans,
though, include some credit for it each month, which you have to claim; see
`Anthropic's page about it
<https://support.claude.com/en/articles/17154008-monthly-api-credits-for-max-ultra-and-team-plans>`_.

An API key
----------

A key is a long password which lets Paperman ask Claude on your behalf.

1. Open `Anthropic's console <https://platform.claude.com/>`_ in your web
   browser and sign in, or make an account.
2. Your balance is at the top of the page. If it is nothing, buy some credit
   with **Add funds**. Start with a little: it runs out a year after you buy
   it.
3. Open `API keys <https://platform.claude.com/keys/api-keys>`_ and press
   **Create key**. If it offers other ways to connect, choose **Somewhere
   else**. Give the key a name, such as *Paperman*, link it to your own
   account and, for **Scope**, choose a workspace, such as the default one,
   rather than the whole organization. If you choose a time for it to expire,
   you will need to make another then.
4. Copy the key, which starts with ``sk-ant``. It is only shown once.
5. In Paperman open **File > Options** and the **Assistant** tab. Tick **Use
   an AI assistant to help with filing**, choose **Ask Claude with an API
   key from Anthropic** and paste the key into the box.
6. Press **Try it**. When it says *Claude answered, so this works*, press
   **OK**.

.. image:: images/options-assistant.png
   :alt: The Assistant tab, with a key in the box, shown as dots, and a message which says that Claude answered, so this works

Paperman keeps the key in your computer's password store: the Keychain on a
Mac, the Credential Manager on Windows, and GNOME Keyring or KWallet on
Linux. Where there is none, and in the snap, it is kept in a file which only
you can read; the box says which. It is only ever sent to Anthropic, and is
not shown again. **Forget** removes it from the computer, and the console
deletes it for good.

What it costs
~~~~~~~~~~~~~

Anthropic charges for the amount of text sent and written, at `its current
prices <https://claude.com/pricing>`_. To give an idea, in January 2027:

- A question about the demo papers comes to some 5 US cents with the model
  which Paperman uses with a key, ``claude-sonnet-5-5``. One which needs many
  papers to be read costs more.
- ``claude-opus-5-5`` is more able, and costs twice as much. To use it, choose
  it for **Model** in the **Assistant** tab.
- Asking for a name or a folder sends less, so costs less.

Nothing is sent, or charged for, unless you ask for something. To be sure of
what you spend, set a `limit for each month
<https://platform.claude.com/spending/spend-limits>`_ in the console.

Claude Code
-----------

Claude Code is Anthropic's program for using Claude from a terminal. It can
be signed in to a subscription, which Paperman then uses through it.

1. Install it. On Linux and macOS, open a terminal and run:

   .. code:: bash

      curl -fsSL https://claude.ai/install.sh | bash

   On Windows, open PowerShell and run:

   .. code:: powershell

      irm https://claude.ai/install.ps1 | iex

   `Anthropic's instructions <https://code.claude.com/docs/en/setup>`_ have
   other ways, and say what to do if this does not work.
2. Open a new terminal, run ``claude`` and sign in when it asks. You need not
   use it for anything else, so close it after that.
3. In Paperman open **File > Options** and the **Assistant** tab. Tick **Use
   an AI assistant to help with filing** and choose **Use Claude Code**.
4. Press **Try it**. When it says *Claude answered, so this works*, press
   **OK**.

Paperman runs it with no tools, so that it can only read what it is given and
answer, and holds no password for it. The Paperman snap cannot use it, since
a snap may not run other programs: use an API key there.

What Claude is told
-------------------

Only what it needs for what you ask, such as the text of the pages which
seem to have the answer. The options say what is sent for each thing, as do
:doc:`finding` and :doc:`filing`. To keep some papers out of it altogether,
list their folders under **Never look in** in the **Assistant** tab.

Anthropic says what it does with what it is sent in its `privacy centre
<https://privacy.claude.com/>`_.

When it does not work
---------------------

Press **Try it** in the **Assistant** tab, which shows what is wrong:

``Anthropic does not accept this API key``
   Copy the key again, with all of it from ``sk-ant`` on. If it has expired,
   or you no longer have it, make another.

``Your credit balance is too low``
   Buy credit under `Billing <https://platform.claude.com/spending/billing>`__
   in Anthropic's console.

``Anthropic is busy``
   Try again in a few minutes. If it goes on to mention a limit, that is the
   most which your account may use for now.

``Cannot reach Anthropic``
   Check that this computer is connected to the internet.

``Cannot run 'claude': is it installed?``
   Paperman looks for Claude Code where commands usually are, and where its
   installers put it. If it is somewhere else, give its full path as the
   **Command**, which ``which claude`` gives in a terminal, or ``where
   claude`` on Windows.

``The assistant could not answer``
   What follows is from Claude. If it is about not being logged in, run
   ``claude`` in a terminal and sign in. If it is about the model, choose
   another from the list.
