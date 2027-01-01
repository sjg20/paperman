/*
License: GPL-2
  An electronic filing cabinet: scan, print, stack, arrange
 Copyright (C) 2026 Simon Glass, chch-kiwi@users.sourceforge.net
 .
 This program is free software; you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation; either version 2 of the License, or
 (at your option) any later version.
 .
 This program is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.
 .
 You should have received a copy of the GNU General Public License
 along with this program; if not, write to the Free Software
 Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301 USA

X-Comment: On Debian GNU/Linux systems, the complete text of the GNU General
 Public License can be found in the /usr/share/common-licenses/GPL file.
*/

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QStackedWidget>
#include <QTableWidget>
#include <QVBoxLayout>

#include "googleauth.h"
#include "help.h"
#include "maildialog.h"

const char *Maildialog::inbox = "inbox";

static const char *KIND_KEY = "mail/kind";
static const char *MONTHS_KEY = "mail/months";
static const char *FOLDER_KEY = "mail/folder";


Maildialog::Maildialog (Adder adder, QWidget *parent)
      : QDialog (parent),
        _adder (std::move (adder)),
        _auth (new GoogleAuth (QString (), this)),
        _mail (new Gmail (_auth, this))
   {
   setWindowTitle (tr ("Papers in Gmail"));

   QVBoxLayout *layout = new QVBoxLayout (this);

   _pages = new QStackedWidget (this);
   _pages->addWidget (makeClientPage ());
   _pages->addWidget (makeSignInPage ());
   _pages->addWidget (makePapersPage ());
   layout->addWidget (_pages);

   QDialogButtonBox *box = new QDialogButtonBox (QDialogButtonBox::Close,
                                                 this);

   _add = box->addButton (QString (), QDialogButtonBox::ActionRole);
   _add->setObjectName ("add");
   Help::addButton (box, Help::Mail);
   layout->addWidget (box);

   // so that Enter among the papers looks, and adds or closes nothing
   for (QPushButton *button : findChildren<QPushButton *> ())
      button->setAutoDefault (button == _look || button == _sign_in);
   _look->setDefault (true);
   connect (box, &QDialogButtonBox::rejected, this, &QDialog::reject);
   connect (_add, &QPushButton::clicked, this, &Maildialog::addPapers);
   connect (_mail, &Gmail::found, this, &Maildialog::found);
   connect (_mail, &Gmail::finished, this, &Maildialog::finished);
   resize (860, 520);
   showPage ();
   }


//! so many papers, in words
static QString papersText (int count)
   {
   return count == 1 ? Maildialog::tr ("1 paper")
                     : Maildialog::tr ("%1 papers").arg (count);
   }


//! a label which wraps, for something in words
static QLabel *wordsLabel (const QString &text, QWidget *parent)
   {
   QLabel *label = new QLabel (text, parent);

   // some of it can come from Google or from a message
   label->setTextFormat (Qt::PlainText);
   label->setWordWrap (true);
   return label;
   }


QWidget *Maildialog::makeClientPage ()
   {
   QWidget *page = new QWidget (this);
   QVBoxLayout *layout = new QVBoxLayout (page);

   layout->addWidget (wordsLabel (tr (
      "Paperman can look through your Gmail for bills, statements and other "
      "papers, and add those you choose.\n\n"
      "Google needs to know which program is asking, so this takes some "
      "setting up, just once: make a project of your own in Google's "
      "console, then choose the file it gives you. Press Help for the steps."),
      page));

   QPushButton *choose = new QPushButton (tr ("Choose the file..."), page);

   choose->setObjectName ("chooseClient");
   connect (choose, &QPushButton::clicked, this, &Maildialog::chooseClient);
   layout->addWidget (choose, 0, Qt::AlignLeft);
   _client_error = wordsLabel (QString (), page);
   _client_error->setObjectName ("clientError");
   layout->addWidget (_client_error);
   layout->addStretch ();
   return page;
   }


QWidget *Maildialog::makeSignInPage ()
   {
   QWidget *page = new QWidget (this);
   QVBoxLayout *layout = new QVBoxLayout (page);
   QHBoxLayout *buttons = new QHBoxLayout;

   layout->addWidget (wordsLabel (tr (
      "Sign in to Google in your web browser. Paperman asks only to read "
      "your mail, and does not see your password. It looks for papers when "
      "you ask it to, on this computer: your mail is not sent anywhere else."),
      page));
   _sign_in = new QPushButton (page);
   _sign_in->setObjectName ("signIn");
   connect (_sign_in, &QPushButton::clicked, this, &Maildialog::signIn);
   buttons->addWidget (_sign_in);

   QPushButton *other = new QPushButton (tr ("Choose another file..."), page);

   connect (other, &QPushButton::clicked, this, &Maildialog::chooseClient);
   buttons->addWidget (other);
   buttons->addStretch ();
   layout->addLayout (buttons);
   _sign_in_text = wordsLabel (QString (), page);
   _sign_in_text->setObjectName ("signInText");
   layout->addWidget (_sign_in_text);
   layout->addStretch ();
   return page;
   }


QWidget *Maildialog::makePapersPage ()
   {
   QWidget *page = new QWidget (this);
   QVBoxLayout *layout = new QVBoxLayout (page);
   QHBoxLayout *top = new QHBoxLayout;
   QSettings qs;

   layout->setContentsMargins (0, 0, 0, 0);
   _account = wordsLabel (QString (), page);
   _account->setObjectName ("account");
   _sign_out = new QPushButton (tr ("Sign out"), page);
   _sign_out->setObjectName ("signOut");
   connect (_sign_out, &QPushButton::clicked, this, &Maildialog::signOut);
   top->addWidget (_account, 1);
   top->addWidget (_sign_out);
   layout->addLayout (top);

   QHBoxLayout *what = new QHBoxLayout;

   _kind = new QComboBox (page);
   _kind->setObjectName ("kind");
   _kind->addItem (tr ("Bills, statements and receipts"), Gmail::k_bills);
   _kind->addItem (tr ("Anything attached"), Gmail::k_any);
   _kind->setCurrentIndex (qMax (0, _kind->findData (
                              qs.value (KIND_KEY, Gmail::k_bills).toInt ())));
   _period = new QComboBox (page);
   _period->setObjectName ("period");
   _period->addItem (tr ("In the last month"), 1);
   _period->addItem (tr ("In the last 3 months"), 3);
   _period->addItem (tr ("In the last year"), 12);
   _period->addItem (tr ("At any time"), 0);
   _period->setCurrentIndex (qMax (0, _period->findData (
                                qs.value (MONTHS_KEY, 3).toInt ())));
   _words = new QLineEdit (page);
   _words->setObjectName ("words");
   _words->setPlaceholderText (tr ("Words to look for, if any"));
   _words->setToolTip (tr ("Anything which works in Gmail's own search box, "
                           "such as from:someone"));
   _words->setClearButtonEnabled (true);
   _look = new QPushButton (page);
   _look->setObjectName ("look");
   connect (_look, &QPushButton::clicked, this, [this] () {
      if (_mail->busy () && !_adding)
         {
         _mail->stop ();
         finished (_more, QString ());
         }
      else
         look ();
   });
   what->addWidget (_kind);
   what->addWidget (_period);
   what->addWidget (_words, 1);
   what->addWidget (_look);
   layout->addLayout (what);

   _table = new QTableWidget (0, col_count, page);
   _table->setObjectName ("papers");
   _table->setHorizontalHeaderLabels (QStringList () << tr ("Paper")
         << tr ("From") << tr ("Subject") << tr ("Date") << tr ("Size"));
   _table->verticalHeader ()->hide ();
   _table->setSelectionBehavior (QAbstractItemView::SelectRows);
   _table->setEditTriggers (QAbstractItemView::NoEditTriggers);
   _table->setWordWrap (false);

   QHeaderView *head = _table->horizontalHeader ();

   head->setSectionResizeMode (QHeaderView::Interactive);
   head->setSectionResizeMode (col_subject, QHeaderView::Stretch);
   head->setSectionResizeMode (col_date, QHeaderView::ResizeToContents);
   head->setSectionResizeMode (col_size, QHeaderView::ResizeToContents);
   head->resizeSection (col_paper, 240);
   head->resizeSection (col_from, 160);
   connect (_table, &QTableWidget::itemChanged, this, &Maildialog::refresh);
   layout->addWidget (_table, 1);

   QHBoxLayout *below = new QHBoxLayout;

   _look_more = new QPushButton (tr ("Look further back"), page);
   _look_more->setObjectName ("lookMore");
   connect (_look_more, &QPushButton::clicked, this, [this] () {
      _more = false;
      _mail->findMore ();
      say (tr ("Looking..."));
      refresh ();
   });
   _tick = new QPushButton (page);
   _tick->setObjectName ("tickAll");
   connect (_tick, &QPushButton::clicked, this, [this] () {
      tickAll (!countTicked ());
   });
   _show_added = new QCheckBox (tr ("Show those already added"), page);
   _show_added->setObjectName ("showAdded");
   connect (_show_added, &QCheckBox::toggled, this, [this] () {
      for (int row = 0; row < _rows.size (); row++)
         showState (row);
      refresh ();
   });
   _folder = new QComboBox (page);
   _folder->setObjectName ("folder");
   _folder->addItem (tr ("The folder '%1'").arg (inbox), inbox);
   _folder->addItem (tr ("The folder shown"), QString ());
   _folder->setCurrentIndex (qMax (0, _folder->findData (
                                qs.value (FOLDER_KEY, inbox).toString ())));

   QLabel *to = new QLabel (tr ("Add to"), page);

   to->setBuddy (_folder);
   below->addWidget (_look_more);
   below->addWidget (_tick);
   below->addWidget (_show_added);
   below->addStretch ();
   below->addWidget (to);
   below->addWidget (_folder);
   layout->addLayout (below);
   _status = wordsLabel (QString (), page);
   _status->setObjectName ("status");
   layout->addWidget (_status);
   return page;
   }


void Maildialog::showPage ()
   {
   _pages->setCurrentIndex (!_auth->hasClient () ? page_client
                            : !_auth->signedIn () ? page_sign_in
                            : page_papers);
   refresh ();
   }


void Maildialog::chooseClient ()
   {
   QString path = QFileDialog::getOpenFileName (this,
         tr ("The file from Google's console"), QString (),
         tr ("JSON files (*.json)"));

   if (!path.isEmpty ())
      useClientFile (path);
   }


void Maildialog::useClientFile (const QString &path)
   {
   _auth->cancel ();

   QString error = _auth->useClientFile (path);

   _client_error->setText (error);
   _sign_in_text->setText (error);
   showPage ();
   }


void Maildialog::signIn ()
   {
   if (_auth->signingIn ())
      {
      _auth->cancel ();
      _sign_in_text->clear ();
      refresh ();
      return;
      }
   _sign_in_text->setText (tr ("Waiting for you to sign in, in your web "
                               "browser..."));
   _auth->signIn ([this] (const QString &error) {
      _sign_in_text->setText (error);
      showPage ();
      if (error.isEmpty ())
         {
         // come back in front of the browser, and get on with it
         raise ();
         activateWindow ();
         look ();
         }
   });
   refresh ();
   }


void Maildialog::signOut ()
   {
   _mail->stop ();
   _adding = false;
   _more = false;
   _rows.clear ();
   _table->setRowCount (0);
   _auth->signOut ();
   _sign_in_text->clear ();
   say (QString ());
   showPage ();
   }


void Maildialog::done (int result)
   {
   _auth->cancel ();
   _sign_in_text->clear ();
   if (_mail->busy ())
      {
      _mail->stop ();
      _adding = false;
      say (QString ());
      }
   refresh ();
   QDialog::done (result);
   }


void Maildialog::look ()
   {
   if (_adding || !_auth->signedIn ())
      return;

   Gmail::Look look;
   QSettings qs;

   look.kind = Gmail::e_kind (_kind->currentData ().toInt ());
   look.months = _period->currentData ().toInt ();
   look.words = _words->text ();
   qs.setValue (KIND_KEY, look.kind);
   qs.setValue (MONTHS_KEY, look.months);
   _rows.clear ();
   _table->setRowCount (0);
   _more = false;
   say (tr ("Looking..."));

   /* What has been added is kept for each account, so find out whose it is
      before anything is shown. It also shows the user whose mail it is */
   if (!_auth->account ().isEmpty ())
      _mail->find (look);
   else
      _mail->findAccount ([this, look] (const QString &address,
                                        const QString &error) {
         if (!error.isEmpty ())
            {
            finished (false, error);
            return;
            }
         _auth->setAccount (address);
         _mail->find (look);
         refresh ();
      });
   refresh ();
   }


//! a tip with text from a message, which is not to be taken for HTML
static QString plainTip (const QString &text)
   {
   return "<qt>" + text.toHtmlEscaped () + "</qt>";
   }


void Maildialog::found (const QList<Gmail::Paper> &papers)
   {
   QSignalBlocker blocker (_table);
   QStringList keys;

   for (const Gmail::Paper &paper : papers)
      {
      int row = _rows.size ();
      QString from = paper.from;
      QLocale locale;

      _rows << Row {paper, _record.state (_auth->account (), paper.key ())};
      keys << paper.key ();

      // just the name of who sent it, if there is one
      from.remove (QRegularExpression ("\\s*<[^<>]*>$"));
      from.remove ('"');
      if (from.trimmed ().isEmpty ())
         from = paper.from;

      const QString texts [col_count] = {
         paper.name, from, paper.subject,
         locale.toString (paper.date.toLocalTime ().date (),
                          QLocale::ShortFormat),
         locale.formattedDataSize (paper.size)};
      const QString tips [col_count] = {
         paper.name, paper.from, paper.subject,
         locale.toString (paper.date.toLocalTime (), QLocale::LongFormat),
         QString ()};

      _table->setRowCount (row + 1);
      for (int col = 0; col < col_count; col++)
         {
         QTableWidgetItem *item = new QTableWidgetItem (texts [col]);

         item->setFlags (Qt::ItemIsEnabled | Qt::ItemIsSelectable);
         if (!tips [col].isEmpty ())
            item->setToolTip (plainTip (tips [col]));
         _table->setItem (row, col, item);
         }

      QTableWidgetItem *item = _table->item (row, col_paper);

      item->setFlags (item->flags () | Qt::ItemIsUserCheckable);
      item->setCheckState (Qt::Unchecked);
      showState (row);
      }

   // they will not be new the next time
   _record.set (_auth->account (), keys, Mailrecord::s_shown);
   }


void Maildialog::showState (int row)
   {
   QSignalBlocker blocker (_table);
   Mailrecord::e_state state = _rows [row].state;

   for (int col = 0; col < col_count; col++)
      {
      QTableWidgetItem *item = _table->item (row, col);
      QFont font = item->font ();

      font.setBold (state == Mailrecord::s_new);
      item->setFont (font);
      if (state == Mailrecord::s_added)
         item->setForeground (palette ().brush (QPalette::Disabled,
                                                QPalette::Text));
      }

   bool hide = state == Mailrecord::s_added && !_show_added->isChecked ();

   // nothing is to be added which cannot be seen
   if (hide)
      _table->item (row, col_paper)->setCheckState (Qt::Unchecked);
   _table->setRowHidden (row, hide);
   }


void Maildialog::finished (bool more, const QString &error)
   {
   int fresh = 0, added = 0;

   _more = more;
   for (const Row &row : _rows)
      {
      fresh += row.state == Mailrecord::s_new;
      added += row.state == Mailrecord::s_added;
      }
   if (!_auth->signedIn ())
      {
      // Google no longer takes the token
      _sign_in_text->setText (error);
      showPage ();
      return;
      }

   QStringList says;

   if (!error.isEmpty ())
      says << error;
   else if (_rows.isEmpty ())
      says << (more ? tr ("Nothing found yet.") : tr ("Nothing found."));
   else
      says << tr ("%1 found").arg (papersText (_rows.size ()))
              + (fresh ? tr (", %1 of them new").arg (fresh) : QString ())
              + (added ? tr (", %1 already added").arg (added) : QString ())
              + ".";
   if (more)
      says << tr ("There is older mail to look through.");
   say (says.join (' '));
   refresh ();
   }


bool Maildialog::ticked (int row) const
   {
   return _table->item (row, col_paper)->checkState () == Qt::Checked;
   }


int Maildialog::countTicked () const
   {
   int count = 0;

   for (int row = 0; row < _rows.size (); row++)
      count += ticked (row);
   return count;
   }


void Maildialog::tickAll (bool tick)
   {
   QSignalBlocker blocker (_table);

   for (int row = 0; row < _rows.size (); row++)
      _table->item (row, col_paper)->setCheckState (
            tick && !_table->isRowHidden (row) ? Qt::Checked
                                               : Qt::Unchecked);
   blocker.unblock ();
   refresh ();
   }


void Maildialog::refresh ()
   {
   bool looking = _mail->busy () && !_adding;
   int count = countTicked ();
   int shown = 0;

   for (int row = 0; row < _rows.size (); row++)
      shown += !_table->isRowHidden (row);
   _sign_in->setText (_auth->signingIn () ? tr ("Cancel")
                                          : tr ("Sign in with Google..."));
   _account->setText (_auth->account ().isEmpty () ? QString ()
                      : tr ("Signed in as %1").arg (_auth->account ()));
   _look->setText (looking ? tr ("Stop") : tr ("Look"));
   _look->setEnabled (!_adding);
   _look_more->setEnabled (_more && !looking && !_adding);
   _tick->setText (count ? tr ("Tick none") : tr ("Tick all"));
   _tick->setEnabled (shown && !_adding);
   _table->setEnabled (!_adding);
   _add->setText (count ? tr ("Add %1").arg (papersText (count)) : tr ("Add"));
   _add->setEnabled (count && !looking && !_adding);
   _add->setVisible (_pages->currentIndex () == page_papers);
   }


void Maildialog::say (const QString &text)
   {
   _status->setText (text);
   }


void Maildialog::addPapers ()
   {
   QList<Gmail::Paper> papers;

   for (int row = 0; row < _rows.size (); row++)
      if (ticked (row))
         papers << _rows [row].paper;
   if (papers.isEmpty () || _adding || _mail->busy ())
      return;
   if (!_dir)
      _dir = std::make_unique<QTemporaryDir> ();
   if (!_dir->isValid ())
      {
      say (tr ("There is nowhere to put them: %1")
              .arg (_dir->errorString ()));
      _dir.reset ();
      return;
      }
   QSettings ().setValue (FOLDER_KEY, _folder->currentData ());
   _adding = true;

   int total = papers.size ();

   say (tr ("Fetching %1...").arg (papersText (total)));
   _mail->fetch (papers, _dir->filePath (QString::number (++_fetches)),
                 [this, total] (int count) {
      if (count < total)
         say (tr ("Fetched %1 of %2...").arg (count).arg (total));
   },
                 [this] (const QList<Gmail::Fetched> &list) {
      fetched (list);
   });
   refresh ();
   }


void Maildialog::fetched (const QList<Gmail::Fetched> &list)
   {
   QStringList paths, from, keys, wrong;
   QString account = _auth->account ();

   for (const Gmail::Fetched &got : list)
      if (got.path.isEmpty ())
         wrong << tr ("%1: %2").arg (got.paper.name, got.error);
      else
         {
         paths << got.path;
         from << tr ("Gmail: %1, %2").arg (got.paper.from,
                                           got.paper.subject);
         keys << got.paper.key ();
         }

   auto added = [this, account, keys, wrong] (int count,
                                              const QString &error) {
      QStringList says, taken = keys.mid (0, count);

      _record.set (account, taken, Mailrecord::s_added);
      for (int row = 0; row < _rows.size (); row++)
         if (taken.contains (_rows [row].paper.key ()))
            {
            QSignalBlocker blocker (_table);

            _rows [row].state = Mailrecord::s_added;
            _table->item (row, col_paper)->setCheckState (Qt::Unchecked);
            showState (row);
            }
      if (count)
         says << tr ("%1 added, which Edit > Undo takes back.")
                    .arg (papersText (count));
      if (!error.isEmpty ())
         says << error;
      if (!wrong.isEmpty ())
         says << tr ("Not added: %1").arg (wrong.join ("; "));
      _adding = false;
      say (says.join ('\n'));
      if (_auth->signedIn ())
         refresh ();
      else
         showPage ();
   };

   if (paths.isEmpty ())
      added (0, QString ());
   else
      _adder (paths, from, _folder->currentData ().toString (), added);
   }
