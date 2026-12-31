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

#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSet>
#include <QTextBrowser>
#include <QTextCursor>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include "askpane.h"
#include "help.h"


AskPane::AskPane (const Maker &maker, const QString &where, QWidget *parent)
      : QWidget (parent), _maker (maker)
   {
   setObjectName ("askPane");
   setWindowTitle (tr ("Ask about papers in %1").arg (where));

   QVBoxLayout *layout = new QVBoxLayout (this);

   layout->setContentsMargins (4, 4, 4, 4);
   _log = new QTextBrowser (this);
   _log->setObjectName ("askLog");
   _log->setOpenLinks (false);
   connect (_log, &QTextBrowser::anchorClicked, this, &AskPane::followLink);
   layout->addWidget (_log, 1);

   _offer = new QFrame (this);
   _offer->setObjectName ("askChanges");
   _offer->setFrameShape (QFrame::StyledPanel);
   _offer->hide ();

   QVBoxLayout *offer = new QVBoxLayout (_offer);

   offer->setContentsMargins (4, 4, 4, 4);
   _offer_title = new QLabel (_offer);
   _offer_title->setTextFormat (Qt::PlainText);
   _offer_title->setWordWrap (true);
   offer->addWidget (_offer_title);
   _offer_list = new QListWidget (_offer);
   _offer_list->setObjectName ("askChangeList");
   _offer_list->setWordWrap (true);
   _offer_list->setToolTip (tr ("Double-click a stack to see it"));

   // a line can be tall, as it says where each part of a stack goes
   _offer_list->setVerticalScrollMode (QAbstractItemView::ScrollPerPixel);
   connect (_offer_list, &QListWidget::itemChanged, this,
            &AskPane::tickChanged);
   connect (_offer_list, &QListWidget::itemActivated, this,
            [this] (QListWidgetItem *item) {
      const QString stack = _changes [_offer_list->row (item)].stack;

      // a folder has none
      if (!stack.isEmpty ())
         emit openPage (stack, 0);
   });
   offer->addWidget (_offer_list);

   QHBoxLayout *choose = new QHBoxLayout;
   QPushButton *cancel = new QPushButton (tr ("Cancel"), _offer);

   choose->addStretch (1);
   _do_it = new QPushButton (_offer);
   _do_it->setObjectName ("askDoIt");
   connect (_do_it, &QPushButton::clicked, this, &AskPane::doChanges);
   choose->addWidget (_do_it);
   cancel->setObjectName ("askCancel");
   connect (cancel, &QPushButton::clicked, this, &AskPane::dropChanges);
   choose->addWidget (cancel);
   offer->addLayout (choose);
   layout->addWidget (_offer);

   _job = new QFrame (this);
   _job->setObjectName ("askJob");
   _job->setFrameShape (QFrame::StyledPanel);
   _job->hide ();

   QHBoxLayout *job = new QHBoxLayout (_job);
   QPushButton *finish = new QPushButton (tr ("Finish"), _job);

   job->setContentsMargins (4, 4, 4, 4);
   _job_text = new QLabel (_job);
   _job_text->setTextFormat (Qt::PlainText);
   _job_text->setWordWrap (true);
   job->addWidget (_job_text, 1);
   _next = new QPushButton (_job);
   _next->setObjectName ("askNext");
   _next->setToolTip (tr ("Go on to these stacks, leaving any changes which "
                          "are listed now"));
   connect (_next, &QPushButton::clicked, this, &AskPane::nextBatch);
   job->addWidget (_next);
   finish->setObjectName ("askFinish");
   finish->setToolTip (tr ("Leave the rest of the stacks as they are"));
   connect (finish, &QPushButton::clicked, this, &AskPane::finishJob);
   job->addWidget (finish);
   layout->addWidget (_job);

   _status = new QLabel (this);
   _status->setObjectName ("askStatus");
   _status->setTextFormat (Qt::PlainText);
   _status->setWordWrap (true);
   layout->addWidget (_status);
   _refresh = new QTimer (this);
   _refresh->setInterval (refresh_ms);
   connect (_refresh, &QTimer::timeout, this, &AskPane::showWarning);

   QHBoxLayout *row = new QHBoxLayout;

   _question = new QLineEdit (this);
   _question->setObjectName ("askQuestion");
   _question->setPlaceholderText (tr ("When was the boiler last "
                                      "serviced?"));
   _question->installEventFilter (this);
   connect (_question, &QLineEdit::returnPressed, this, [this] {
      if (!_asker || !_asker->busy ())
         askPressed ();
   });
   row->addWidget (_question, 1);
   _button = new QPushButton (this);
   _button->setObjectName ("askButton");
   connect (_button, &QPushButton::clicked, this, &AskPane::askPressed);
   row->addWidget (_button);
   layout->addLayout (row);

   QHBoxLayout *below = new QHBoxLayout;
   QPushButton *guide = new QPushButton (tr ("About my filing..."), this);

   guide->setObjectName ("askGuide");
   guide->setToolTip (tr ("Notes on where things are, which the AI model is "
                          "given with each question"));
   connect (guide, &QPushButton::clicked, this, &AskPane::editGuide);
   below->addWidget (guide);
   below->addStretch (1);
   below->addWidget (Help::makeButton (this, Help::Ask));
   layout->addLayout (below);

   setBusy (false);
   showIntro ();
   }


void AskPane::setChanger (const Changer &changer)
   {
   _changer = changer;
   if (_entries.isEmpty ())
      showIntro ();
   }


Asker *AskPane::asker ()
   {
   if (_asker)
      return _asker;
   _asker = _maker ();
   _asker->setParent (this);
   connect (_asker, &Asker::step, this, &AskPane::showStep);
   connect (_asker, &Asker::answered, this, &AskPane::showAnswer);
   connect (_asker, &Asker::factsKept, this, &AskPane::showKept);
   connect (_asker, &Asker::failed, this, &AskPane::showError);
   return _asker;
   }


QSize AskPane::sizeHint () const
   {
   return QSize (fontMetrics ().averageCharWidth () * 50,
                 fontMetrics ().height () * 30);
   }


void AskPane::present ()
   {
   _question->setFocus ();
   _question->selectAll ();
   asker ();
   showWarning ();
   }


void AskPane::showWarning ()
   {
   if (!_asker || _asker->busy ())
      return;

   const QString warning = _asker->source ()->warning ();

   _status->setText (warning);

   // it says how far something has got, so keep it up to date until it has
   if (warning.isEmpty ())
      _refresh->stop ();
   else if (!_refresh->isActive ())
      _refresh->start ();
   }


bool AskPane::eventFilter (QObject *watched, QEvent *event)
   {
   /* the user has turned to the question box, so get ready, once this
      event has been dealt with */
   if (watched == _question && event->type () == QEvent::FocusIn && !_asker)
      QTimer::singleShot (0, this, [this] {
         asker ();
         showWarning ();
      });
   return QWidget::eventFilter (watched, event);
   }


bool AskPane::event (QEvent *event)
   {
   // Escape is wanted here, whatever else in the window uses it
   if (event->type () == QEvent::ShortcutOverride
       && static_cast<QKeyEvent *> (event)->key () == Qt::Key_Escape)
      {
      event->accept ();
      return true;
      }
   return QWidget::event (event);
   }


void AskPane::keyPressEvent (QKeyEvent *event)
   {
   if (event->key () == Qt::Key_Escape)
      emit left ();
   else
      QWidget::keyPressEvent (event);
   }


void AskPane::showIntro ()
   {
   const QString what = _changer
      ? tr ("Ask a question, or ask for papers to be found and shown, named "
            "or filed. It can be about the folder you are in or the stacks "
            "you have selected. Nothing is changed until you agree.")
      : tr ("Ask a question, or ask for papers to be found and shown. It can "
            "be about the folder you are in or the stacks you have "
            "selected.");

   _log->setHtml ("<p>" + what.toHtmlEscaped () + "</p><p>"
      + tr ("Your question, the names of folders and of stacks which may "
            "help, which stacks are selected, and the text of pages in them "
            "are sent to the AI model.").toHtmlEscaped () + "</p>");
   }


void AskPane::editGuide ()
   {
   QDialog *dialog = new QDialog (this);
   QVBoxLayout *layout = new QVBoxLayout (dialog);
   QLabel *note = new QLabel (tr ("Notes on how your papers are filed, such "
      "as what goes where and what names stand for. They are sent to the AI "
      "model with each question, and kept with the papers. Draft writes "
      "some for you to correct, sending the names of folders and of some of "
      "the stacks in them."), dialog);
   QPlainTextEdit *edit = new QPlainTextEdit (dialog);
   QLabel *status = new QLabel (dialog);
   QDialogButtonBox *box = new QDialogButtonBox (
      QDialogButtonBox::Save | QDialogButtonBox::Cancel, dialog);
   QPushButton *draft = box->addButton (tr ("Draft"),
                                        QDialogButtonBox::ActionRole);
   QPushButton *save = box->button (QDialogButtonBox::Save);

   dialog->setObjectName ("askGuideEdit");
   dialog->setWindowTitle (tr ("About my filing"));
   dialog->setAttribute (Qt::WA_DeleteOnClose);
   note->setWordWrap (true);
   status->setWordWrap (true);
   status->setTextFormat (Qt::PlainText);
   edit->setObjectName ("guideText");
   edit->setPlaceholderText (tr ("Power bills are in bills, by year and "
                                 "month\nNorthwind made the heat pump"));
   draft->setObjectName ("guideDraft");
   layout->addWidget (note);
   layout->addWidget (edit, 1);
   layout->addWidget (status);
   layout->addWidget (box);

   connect (box, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
   connect (box, &QDialogButtonBox::accepted, dialog,
            [this, dialog, edit, status, save] () {
      save->setEnabled (false);
      _asker->source ()->setGuide (edit->toPlainText (), dialog,
                                   [dialog, status, save] (
                                      const QString &error) {
         save->setEnabled (true);
         if (error.isEmpty ())
            dialog->accept ();
         else
            status->setText (tr ("Cannot save: %1").arg (error));
      });
   });
   connect (draft, &QPushButton::clicked, dialog,
            [this, dialog, edit, status, draft] () {
      draft->setEnabled (false);
      status->setText (tr ("Drafting some notes..."));
      _asker->draftGuide (dialog, [edit, status, draft] (
                             const QString &guide, const QString &error) {
         draft->setEnabled (true);
         status->setText (error.isEmpty ()
            ? tr ("Correct these, above all where there is a question mark, "
                  "then save them") : error);
         if (error.isEmpty ())
            {
            /* after what is there already, which is the user's own, and as
               one step which can be undone */
            QTextCursor cursor (edit->document ());

            cursor.movePosition (QTextCursor::End);
            cursor.insertText ((edit->toPlainText ().trimmed ().isEmpty ()
                                ? QString () : QString ("\n\n")) + guide);
            edit->setTextCursor (cursor);
            edit->ensureCursorVisible ();
            }
      });
   });

   /* those there are may have to come from a server first. Until they do,
      nothing can be saved, as it would take their place */
   for (QWidget *widget : QList<QWidget *> {edit, save, draft})
      widget->setEnabled (false);
   status->setText (tr ("Getting your notes..."));
   asker ()->source ()->refresh (dialog, [this, edit, status, save, draft] (
                                    const QString &error) {
      if (!error.isEmpty ())
         {
         status->setText (tr ("Cannot get your notes: %1").arg (error));
         return;
         }
      for (QWidget *widget : QList<QWidget *> {edit, save, draft})
         widget->setEnabled (true);
      status->clear ();
      edit->setPlainText (_asker->source ()->guide ());
      edit->setFocus ();
   });
   dialog->resize (560, 460);
   dialog->open ();
   }


void AskPane::ask (const QString &question)
   {
   if (question.trimmed ().isEmpty () || _changing || asker ()->busy ())
      return;
   _question->clear ();
   _passed = 0;
   if (_prepare)
      _prepare (_asker);
   begin (question.trimmed ());
   _asker->ask (question);
   }


void AskPane::begin (const QString &what)
   {
   Entry entry;

   entry.question = what;
   _entries << entry;
   showEntries (true);
   setBusy (true);

   // the answer can come before this returns
   _status->setText (tr ("Thinking..."));
   _asker->setSuggest (_changer != nullptr);
   }


bool AskPane::hasJob () const
   {
   return _asker && _asker->nextOfJob ().count;
   }


QString AskPane::batchName (const Asker::Batch &batch)
   {
   const int last = batch.first + batch.count;

   return batch.count == 1
      ? tr ("Stack %1 of %2").arg (last).arg (batch.total)
      : tr ("Stacks %1 to %2 of %3").arg (batch.first + 1).arg (last)
           .arg (batch.total);
   }


void AskPane::showJob ()
   {
   const bool show = hasJob () && !_asker->busy ();

   if (show)
      {
      const Asker::Batch next = _asker->nextOfJob ();

      _job_text->setText (tr ("%1 of %2 stacks looked at").arg (next.first)
                             .arg (next.total));
      _next->setText (tr ("Next %1").arg (next.count));
      }
   _job->setVisible (show);
   countTicks ();
   }


void AskPane::goOn ()
   {
   if (!_asker || _changing || _asker->busy ())
      return;

   // the settings may leave out some of it now, and then it is over
   if (_prepare)
      _prepare (_asker);
   if (!hasJob ())
      {
      showJob ();
      return;
      }
   begin (batchName (_asker->nextOfJob ()));
   _asker->nextBatch ();
   }


void AskPane::nextBatch ()
   {
   dropChanges ();
   _passed = 0;
   goOn ();
   }


void AskPane::finishJob ()
   {
   _asker->endJob ();
   showJob ();
   }


void AskPane::askPressed ()
   {
   if (!_asker || !_asker->busy ())
      {
      ask (_question->text ());
      return;
      }
   _asker->stop ();
   finished ("<p>" + tr ("Stopped").toHtmlEscaped () + "</p>");
   }


void AskPane::setBusy (bool busy)
   {
   _button->setText (busy ? tr ("Stop") : tr ("Ask"));
   if (!busy)
      showWarning ();

   // the question may be busy only once this returns
   if (busy)
      _job->hide ();
   else
      showJob ();
   }


QString AskPane::detailsHtml (const Entry &entry) const
   {
   QString html;

   if (!entry.sources.isEmpty ())
      {
      html += "<p>" + tr ("Where it is from:").toHtmlEscaped ();
      for (int num : entry.sources)
         {
         const Asker::Source &source = _links [num];

         html += "<br>" + pageLink (num, tr ("%1, page %2")
                                             .arg (source.stack)
                                             .arg (source.page + 1));
         if (!source.quote.isEmpty ())
            html += ": " + tr ("\"%1\"").arg (source.quote).toHtmlEscaped ();
         }
      html += "</p>";
      }
   if (!entry.kept.isEmpty ())
      {
      html += "<p>" + tr ("Kept with the papers, to find them by later:")
                         .toHtmlEscaped ();
      for (const QString &line : entry.kept)
         html += "<br>" + line.toHtmlEscaped ();
      html += "</p>";
      }
   if (!entry.steps.isEmpty ())
      {
      html += "<p>" + tr ("What was looked for and read:").toHtmlEscaped ();
      for (const QString &step : entry.steps)
         html += "<br>" + step.toHtmlEscaped ();
      html += "</p>";
      }
   return html;
   }


void AskPane::showEntries (bool scroll)
   {
   QString html;
   int pos = _log->verticalScrollBar ()->value ();

   for (int i = 0; i < _entries.size (); i++)
      {
      const Entry &entry = _entries [i];

      html += QString ("<p><a name=\"question%1\"></a><b>%2</b></p>%3")
            .arg (i).arg (entry.question.toHtmlEscaped (), entry.answer);
      if (entry.answer.isEmpty ())
         continue;
      html += entry.outcome;

      // what else there is to see, on a line of its own
      const QString details = detailsHtml (entry);
      QStringList more;

      if (!entry.stacks_link.isEmpty ())
         more << entry.stacks_link;
      if (!details.isEmpty ())
         more << QString ("<a href=\"details:%1\">%2</a>").arg (i)
                    .arg (entry.show_details ? tr ("Hide details")
                                             : tr ("Details"));
      if (!more.isEmpty ())
         html += "<p>" + more.join (" &middot; ") + "</p>";
      if (entry.show_details)
         html += details;
      }
   _log->setHtml (html);
   if (scroll)
      _log->scrollToAnchor (QString ("question%1").arg (_entries.size () - 1));
   else
      _log->verticalScrollBar ()->setValue (pos);
   }


void AskPane::showStep (const QString &what)
   {
   _entries.last ().steps << what;
   _status->setText (what);
   }


void AskPane::finished (const QString &html)
   {
   _entries.last ().answer = html;
   showEntries (true);
   setBusy (false);
   }


void AskPane::showAnswer (const Asker::Answer &answer)
   {
   const Asker::Batch &batch = answer.batch;
   const bool batches = batch.total > batch.count;
   QString html = "<p>" + answer.text.toHtmlEscaped ().replace ("\n", "<br>")
                  + "</p>";
   QStringList links;
   Entry &entry = _entries.last ();

   // the first batch comes under the question, so say which it is
   if (batches && !batch.first)
      html = "<p><i>" + batchName (batch).toHtmlEscaped () + "</i></p>" + html;
   if (batches && !batch.left ())
      html += "<p>" + tr ("That was the last of the %1 stacks.")
                         .arg (batch.total).toHtmlEscaped () + "</p>";

   /* only a few, by name, with the rest in the details: the folder is given
      if the name does not say which it is */
   QHash<QString, QSet<QString> > folders;

   for (const Asker::Source &source : answer.sources)
      folders [QFileInfo (source.stack).completeBaseName ()]
            << QFileInfo (source.stack).path ();
   for (const Asker::Source &source : answer.sources)
      {
      QFileInfo info (source.stack);
      QString name = info.completeBaseName ();

      if (folders [name].size () > 1)
         name = QFileInfo (info.path ()).fileName () + "/" + name;
      entry.sources << int (_links.size ());
      _links << source;
      if (links.size () < max_links)
         links << pageLink (entry.sources.last (), tr ("%1, page %2")
                               .arg (name).arg (source.page + 1));
      }

   // changes are listed below, so that the answer need not lead to them
   if (!links.isEmpty () && answer.changes.isEmpty ())
      {
      int more = answer.sources.size () - links.size ();

      html += "<p>" + links.join (" &middot; ");
      if (more)
         html += " " + tr ("and %1 more").arg (more).toHtmlEscaped ();
      html += "</p>";
      }

   // papers which were asked for are shown; others can be, if there are some
   const QString question = entry.question;
   QStringList from;

   for (const Asker::Source &source : answer.sources)
      if (!from.contains (source.stack))
         from << source.stack;
   if (!answer.show.isEmpty ())
      entry.stacks_link = stacksLink (answer.show, question,
              answer.show.size () == 1
                 ? tr ("Show the stack found")
                 : tr ("Show the %1 stacks found").arg (answer.show.size ()));
   else if (from.size () > 1 && answer.changes.isEmpty ())
      entry.stacks_link = stacksLink (from, question,
                                      tr ("Show these stacks"));

   /* the model is not told that anything is left out, so it may say that
      there is nothing of the kind */
   if (!_asker->excluded ().isEmpty ())
      html += "<p><i>" + tr ("Not looked in: %1")
            .arg (_asker->excluded ().join (", ")).toHtmlEscaped ()
            + "</i></p>";
   entry.number = answer.number;
   finished (html);
   if (!answer.changes.isEmpty ())
      offerChanges (answer);
   if (!answer.show.isEmpty ())
      emit showStacks (answer.show, question, false);

   /* there is nothing to agree to if a batch needs no changes, so go on to
      the next, though not for ever, as each is sent to the model */
   if (batch.count && answer.changes.isEmpty () && ++_passed < max_passed)
      QTimer::singleShot (0, this, &AskPane::goOn);
   else
      _passed = 0;
   }


/** the name of a stack as the user sees it, from its path */
static QString stackName (const QString &path)
   {
   return QFileInfo (path).completeBaseName ();
   }


//! the folder a stack is in, from its path; empty for the top
static QString folderOf (const QString &path)
   {
   return path.section ('/', 0, -2);
   }


//! what the user calls a folder, given its path
static QString folderName (const QString &folder)
   {
   return folder.isEmpty () ? AskPane::tr ("the top folder") : folder;
   }


/** each path which a stack is to have, with those of any taken out of it */
static QStringList placesFor (const Asker::Change &change)
   {
   QStringList places;

   if (change.kind != Asker::C_folder && change.kind != Asker::C_trash)
      places << change.to;
   for (const Asker::Part &part : change.parts)
      places << part.to;
   return places;
   }


QString AskPane::offerTitle (bool &one_folder) const
   {
   const bool one = _changes.size () == 1;
   const Asker::e_change kind = _changes.first ().kind;
   QSet<QString> folders;
   bool named = false, stays = false;

   one_folder = false;
   for (const Asker::Change &change : _changes)
      {
      if (change.kind != kind)
         return tr ("Make these changes?");
      named |= stackName (change.stack) != stackName (change.to);
      stays |= folderOf (change.stack) == folderOf (change.to);
      folders << folderOf (change.to);
      }
   switch (kind)
      {
      case Asker::C_move :
         break;
      case Asker::C_folder :
         return one ? tr ("Make this folder?") : tr ("Make these folders?");
      case Asker::C_split :
         return one ? tr ("Split this stack?") : tr ("Split these stacks?");
      case Asker::C_join :
         return tr ("Put these together?");
      case Asker::C_trash :
         return tr ("Move to the trash?");
      }

   // say what is the same for all, rather than on each line
   one_folder = !stays && folders.size () == 1;
   if (one_folder)
      return (!named ? tr ("Move to %1?")
         : one ? tr ("Move to %1 with this name?")
         : tr ("Move to %1 with these names?")).arg (
                                 folderName (*folders.begin ()));
   if (named && stays && folders.size () == 1)
      return one ? tr ("Rename this?") : tr ("Rename these?");
   return tr ("Make these changes?");
   }


QString AskPane::changeLine (const Asker::Change &change, bool one_kind,
                             bool one_folder)
   {
   const QString was = stackName (change.stack);
   const QString home = folderOf (change.stack);

   // a name, and the folder if it is another
   auto place = [&home] (const QString &to) {
      const QString folder = folderOf (to);

      return folder == home ? stackName (to)
         : tr ("%1, in %2").arg (stackName (to), folderName (folder));
   };

   switch (change.kind)
      {
      case Asker::C_move :
         break;
      case Asker::C_folder :
         return one_kind ? change.to : tr ("New folder %1").arg (change.to);
      case Asker::C_trash :
         return one_kind ? was : tr ("%1 \u2192 the trash").arg (was);
      case Asker::C_split :
         {
         QString text = tr ("%1 \u2192 %2 stacks").arg (was)
                           .arg (change.parts.size () + 1);

         // the pages of each, as far as the next
         for (int i = 0; i <= change.parts.size (); i++)
            {
            int first = i ? change.parts [i - 1].page : 0;
            int end = i < change.parts.size () ? change.parts [i].page
                                               : change.pages;
            const QString to = place (i ? change.parts [i - 1].to
                                        : change.to);

            text += "\n   " + (end - first == 1
               ? tr ("page %1: %2").arg (QString::number (end), to)
               : tr ("pages %1-%2: %3").arg (QString::number (first + 1),
                                             QString::number (end), to));
            }

         // there are none if its pages are not known
         return change.parts.isEmpty () ? was : text;
         }
      case Asker::C_join :
         {
         QStringList names (was);

         for (const QString &other : change.others)
            names << stackName (other);

         const int more = names.size () - max_names;

         if (more > 0)
            names = names.mid (0, max_names) << tr ("%1 more").arg (more);
         return tr ("%1 \u2192 %2").arg (names.join (" + "),
                                         place (change.to));
         }
      }

   const QString name = stackName (change.to), folder = folderOf (change.to);
   QString text = name == was ? was : tr ("%1 \u2192 %2").arg (was, name);

   if (folder != home && !one_folder)
      text = name == was ? tr ("%1 \u2192 %2").arg (was, folderName (folder))
                         : tr ("%1, in %2").arg (text, folderName (folder));
   return text;
   }


/** what the user is told of a change when they look closer: the paths */
static QString changeTip (const Asker::Change &change)
   {
   const QStringList from = QStringList (change.stack) + change.others;
   const QStringList to = placesFor (change);

   if (change.kind == Asker::C_folder)
      return change.to;
   return to.isEmpty () ? from.join ('\n')
      : AskPane::tr ("%1\nto %2").arg (from.join ('\n'), to.join ('\n'));
   }


void AskPane::offerChanges (const Asker::Answer &answer)
   {
   bool one_folder, one_kind = true;

   // these take the place of any from before
   dropChanges ();
   _changes = answer.changes;
   _offered = answer.number;
   _offer_title->setText (offerTitle (one_folder));
   for (const Asker::Change &change : _changes)
      one_kind &= change.kind == _changes.first ().kind;

   QSignalBlocker block (_offer_list);

   _offer_list->clear ();
   for (const Asker::Change &change : _changes)
      {
      QString text = changeLine (change, one_kind, one_folder);

      if (!change.problem.isEmpty ())
         text = tr ("%1 (%2)").arg (text, change.problem);

      QListWidgetItem *item = new QListWidgetItem (text, _offer_list);

      item->setToolTip (changeTip (change));
      item->setCheckState (change.problem.isEmpty () ? Qt::Checked
                                                     : Qt::Unchecked);
      if (!change.problem.isEmpty ())
         item->setFlags (item->flags () & ~(Qt::ItemIsUserCheckable
                                            | Qt::ItemIsEnabled));
      }
   _offer->show ();

   // just as tall as it needs to be, up to a point
   int height = 2 * _offer_list->frameWidth ();
   int most = max_lines * fontMetrics ().lineSpacing ();

   for (int i = 0; i < _offer_list->count () && height < most; i++)
      height += _offer_list->sizeHintForRow (i);
   _offer_list->setFixedHeight (qMin (height, most));
   countTicks ();
   }


bool AskPane::makesFolder (int row, const QString &folder) const
   {
   const Asker::Change &change = _changes [row];

   // the folders on the way to it are made too
   return change.kind == Asker::C_folder
      && (change.to == folder || change.to.startsWith (folder + "/"));
   }


void AskPane::tickChanged (QListWidgetItem *item)
   {
   const int row = _offer_list->row (item);
   const bool ticked = item->checkState () == Qt::Checked;
   QSignalBlocker block (_offer_list);

   // whether a folder will be there, with what is ticked now
   auto willBe = [this] (const QString &folder) {
      bool there = _asker->source ()->isFolder (folder);

      for (int i = 0; i < _changes.size (); i++)
         there |= makesFolder (i, folder)
                  && _offer_list->item (i)->checkState () == Qt::Checked;
      return there;
   };

   if (row < 0 || row >= _changes.size ())
      return;
   if (ticked)
      for (const QString &place : placesFor (_changes [row]))
         for (int i = 0; i < _changes.size ()
                         && !willBe (folderOf (place)); i++)
            if (makesFolder (i, folderOf (place)))
               _offer_list->item (i)->setCheckState (Qt::Checked);
   if (!ticked && _changes [row].kind == Asker::C_folder)
      for (int i = 0; i < _changes.size (); i++)
         for (const QString &place : placesFor (_changes [i]))
            if (_changes [i].problem.isEmpty ()
                && !willBe (folderOf (place)))
               _offer_list->item (i)->setCheckState (Qt::Unchecked);
   countTicks ();
   }


void AskPane::countTicks ()
   {
   int count = 0;

   for (int i = 0; i < _offer_list->count (); i++)
      count += _offer_list->item (i)->checkState () == Qt::Checked;

   const QString what = hasJob () ? tr ("Do it and go on") : tr ("Do it");

   _do_it->setText (_changes.size () > 1
                       ? tr ("%1 (%2)").arg (what).arg (count) : what);
   _do_it->setEnabled (count > 0);
   }


void AskPane::doChanges ()
   {
   QList<Asker::Change> changes;
   const QList<Asker::Change> offered = _changes;

   for (int i = 0; i < _offer_list->count (); i++)
      if (_offer_list->item (i)->checkState () == Qt::Checked)
         changes << _changes [i];

   const int wanted = changes.size ();

   if (!wanted || !_changer)
      return;

   /* the stacks are about to move, which is no reason to say that the
      changes offered to them are out of date */
   _changes.clear ();

   // this can take a while on a server, with nothing else to be done to them
   const int number = _offered;
   QPointer<AskPane> self (this);

   _changing = true;
   _offer->setEnabled (false);
   _job->setEnabled (false);
   _button->setEnabled (false);
   _status->setText (wanted == 1 ? tr ("Making the change...")
                                 : tr ("Making %1 changes...").arg (wanted));
   _changer (changes, [self, number, offered, wanted] (
                         const QList<Asker::Change> &done,
                         const QString &error) {
      if (self)
         self->changed (number, offered, wanted, done, error);
   });
   }


void AskPane::changed (int number, const QList<Asker::Change> &offered,
                       int wanted, const QList<Asker::Change> &changes,
                       const QString &error)
   {
   _changing = false;
   _offer->setEnabled (true);
   _job->setEnabled (true);
   _button->setEnabled (true);
   _status->clear ();

   // leave the list there if this is just not the time
   if (changes.isEmpty ())
      {
      if (_offered == number)
         _changes = offered;
      _status->setText (error.isEmpty () ? tr ("Nothing could be changed")
                                         : error);
      return;
      }

   QStringList stacks;
   QString question;
   bool moves = true;

   for (const Asker::Change &change : changes)
      {
      moves &= change.kind == Asker::C_move;
      stacks << placesFor (change);
      }

   QString outcome = changes.size () < wanted
      ? tr ("Done for %1 of %2.").arg (changes.size ()).arg (wanted)
      : wanted == 1 || !moves ? tr ("Done.")
      : tr ("Done for %1 stacks.").arg (wanted);

   if (!error.isEmpty ())
      outcome += " " + error + ".";
   outcome += " " + tr ("Edit > Undo puts this back.");
   for (const Entry &entry : _entries)
      if (entry.number == number)
         question = entry.question;

   // there is nothing to show of a folder with nothing in it
   QString link = stacks.isEmpty () ? QString ()
      : " " + stacksLink (stacks, question, stacks.size () == 1
                             ? tr ("Show it") : tr ("Show them"));

   closeChanges (number, changes, "<p>" + outcome.toHtmlEscaped () + link + "</p>");

   // if something went wrong, let the user see to that first
   if (error.isEmpty ())
      goOn ();
   }


void AskPane::dropChanges ()
   {
   if (_offered)
      closeChanges (_offered, QList<Asker::Change> (),
                    "<p>" + tr ("Nothing was changed.").toHtmlEscaped ()
                       + "</p>");
   }


void AskPane::closeChanges (int number, const QList<Asker::Change> &done,
                            const QString &outcome)
   {
   _asker->changesDone (number, done);
   for (Entry &entry : _entries)
      if (entry.number == number)
         entry.outcome = outcome;
   if (_offered == number)
      {
      _offered = 0;
      _changes.clear ();
      _offer->hide ();
      }
   showEntries (false);
   if (!_asker->busy ())
      showWarning ();
   }


void AskPane::stackMoved (const QString &from, const QString &to)
   {
   for (Asker::Source &source : _links)
      if (source.stack == from)
         source.stack = to;
   for (Stacks &stacks : _stacks)
      for (QString &stack : stacks.stacks)
         if (stack == from)
            stack = to;

   // what was suggested for it may not make sense now
   for (int i = 0; i < _changes.size (); i++)
      {
      QListWidgetItem *item = _offer_list->item (i);
      const int other = _changes [i].others.indexOf (from);

      if (_changes [i].stack != from && other == -1)
         continue;
      if (other != -1)
         _changes [i].others [other] = to;
      else
         _changes [i].stack = to;
      if (!_changes [i].problem.isEmpty ())
         continue;
      _changes [i].problem = tr ("changed since");
      item->setText (tr ("%1 (%2)").arg (item->text (),
                                         _changes [i].problem));
      item->setCheckState (Qt::Unchecked);
      item->setFlags (item->flags () & ~(Qt::ItemIsUserCheckable
                                         | Qt::ItemIsEnabled));
      }
   if (_asker)
      _asker->stackMoved (from, to);
   }


void AskPane::stackChanged (const QString &stack)
   {
   if (_asker)
      _asker->stackChanged (stack);
   }


QString AskPane::pageLink (int num, const QString &text) const
   {
   const Asker::Source &source = _links [num];
   QString tip = source.stack;

   if (!source.quote.isEmpty ())
      tip += "\n\"" + source.quote + "\"";
   return QString ("<a href=\"page:%1\" title=\"%2\">%3</a>").arg (num)
         .arg (tip.toHtmlEscaped (), text.toHtmlEscaped ());
   }


QString AskPane::stacksLink (const QStringList &stacks,
                             const QString &question, const QString &text)
   {
   _stacks << Stacks {stacks, question};
   return QString ("<a href=\"stacks:%1\">%2</a>")
         .arg (_stacks.size () - 1).arg (text.toHtmlEscaped ());
   }


void AskPane::showKept (int number, const QString &stack,
                          const Docfacts &facts, const QString &error)
   {
   for (Entry &entry : _entries)
      {
      if (entry.number != number)
         continue;
      if (error.isEmpty ())
         entry.kept << tr ("%1: %2").arg (stack, facts.toLine ());
      else
         entry.steps << tr ("Cannot keep facts with %1: %2").arg (stack,
                                                                  error);
      showEntries (false);
      }
   }


void AskPane::showError (const QString &error)
   {
   finished ("<p>" + error.toHtmlEscaped () + "</p>");
   }


void AskPane::followLink (const QUrl &url)
   {
   bool ok;
   int num = url.path ().toInt (&ok);

   if (!ok || num < 0)
      return;
   if (url.scheme () == "page" && num < _links.size ())
      {
      emit openPage (_links [num].stack, _links [num].page);
      }
   else if (url.scheme () == "stacks" && num < _stacks.size ())
      {
      // taken first, as what this leads to may ask something else
      const Stacks found = _stacks [num];

      emit showStacks (found.stacks, found.question, true);
      }
   else if (url.scheme () == "details" && num < _entries.size ())
      {
      _entries [num].show_details = !_entries [num].show_details;
      showEntries (false);
      }
   }


QString AskPane::transcript () const
   {
   return _log->toPlainText ();
   }
