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

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

#include "askwindow.h"
#include "help.h"


AskWindow::AskWindow (Asker *asker, const QString &where, QWidget *parent)
      : QDialog (parent), _asker (asker)
   {
   setObjectName ("askWindow");
   setWindowTitle (tr ("Ask about papers in %1").arg (where));
   asker->setParent (this);

   QVBoxLayout *layout = new QVBoxLayout (this);
   QLabel *note = new QLabel (tr ("Ask a question, or ask for papers to be "
      "found. Your question, the names of folders and of stacks which may "
      "help, and the text of pages in them are sent to the AI model."), this);

   note->setWordWrap (true);
   layout->addWidget (note);

   _log = new QTextBrowser (this);
   _log->setObjectName ("askLog");
   _log->setOpenLinks (false);
   connect (_log, &QTextBrowser::anchorClicked, this, &AskWindow::followLink);
   layout->addWidget (_log, 1);

   _status = new QLabel (this);
   _status->setObjectName ("askStatus");
   _status->setTextFormat (Qt::PlainText);
   _status->setWordWrap (true);
   layout->addWidget (_status);

   QHBoxLayout *row = new QHBoxLayout;

   _question = new QLineEdit (this);
   _question->setObjectName ("askQuestion");
   _question->setPlaceholderText (tr ("When was the boiler last "
                                      "serviced?"));
   row->addWidget (_question, 1);
   _button = new QPushButton (this);
   _button->setObjectName ("askButton");
   _button->setDefault (true);
   connect (_button, &QPushButton::clicked, this, &AskWindow::askPressed);
   row->addWidget (_button);
   layout->addLayout (row);

   QDialogButtonBox *box = new QDialogButtonBox (QDialogButtonBox::Close,
                                                 this);

   connect (box, &QDialogButtonBox::rejected, this, &QDialog::reject);
   Help::addButton (box, Help::Ask);
   for (QAbstractButton *button : box->buttons ())
      if (QPushButton *push = qobject_cast<QPushButton *> (button))
         push->setAutoDefault (false);
   layout->addWidget (box);

   connect (asker, &Asker::step, this, &AskWindow::showStep);
   connect (asker, &Asker::answered, this, &AskWindow::showAnswer);
   connect (asker, &Asker::failed, this, &AskWindow::showError);
   setBusy (false);
   resize (640, 560);
   }


void AskWindow::present ()
   {
   show ();
   raise ();
   activateWindow ();
   _question->setFocus ();
   _question->selectAll ();
   if (!_asker->busy ())
      _status->setText (_asker->source ()->warning ());
   }


void AskWindow::ask (const QString &question)
   {
   if (_asker->busy () || question.trimmed ().isEmpty ())
      return;

   Entry entry;

   entry.question = question.trimmed ();
   _entries << entry;
   _question->clear ();
   showEntries (true);
   setBusy (true);

   // the answer can come before this returns
   _status->setText (tr ("Thinking..."));
   _asker->ask (question);
   }


void AskWindow::askPressed ()
   {
   if (!_asker->busy ())
      {
      ask (_question->text ());
      return;
      }
   _asker->stop ();
   finished ("<p>" + tr ("Stopped").toHtmlEscaped () + "</p>");
   }


void AskWindow::setBusy (bool busy)
   {
   _button->setText (busy ? tr ("Stop") : tr ("Ask"));
   if (!busy)
      _status->setText (_asker->source ()->warning ());
   }


void AskWindow::showEntries (bool scroll)
   {
   QString html;
   int pos = _log->verticalScrollBar ()->value ();

   for (int i = 0; i < _entries.size (); i++)
      {
      const Entry &entry = _entries [i];

      html += QString ("<p><a name=\"question%1\"></a><b>%2</b></p>%3")
            .arg (i).arg (entry.question.toHtmlEscaped (), entry.answer);
      if (entry.answer.isEmpty () || entry.steps.isEmpty ())
         continue;
      html += QString ("<p><a href=\"steps:%1\">%2</a>").arg (i)
            .arg (entry.show_steps ? tr ("Hide what was looked for and read")
                                   : tr ("What was looked for and read"));
      if (entry.show_steps)
         for (const QString &step : entry.steps)
            html += "<br>" + step.toHtmlEscaped ();
      html += "</p>";
      }
   _log->setHtml (html);
   if (scroll)
      _log->scrollToAnchor (QString ("question%1").arg (_entries.size () - 1));
   else
      _log->verticalScrollBar ()->setValue (pos);
   }


void AskWindow::showStep (const QString &what)
   {
   _entries.last ().steps << what;
   _status->setText (what);
   }


void AskWindow::finished (const QString &html)
   {
   _entries.last ().answer = html;
   showEntries (true);
   setBusy (false);
   }


void AskWindow::showAnswer (const Asker::Answer &answer)
   {
   QString html = "<p>" + answer.text.toHtmlEscaped ().replace ("\n", "<br>")
                  + "</p>";
   QStringList lines;

   for (const Asker::Source &source : answer.sources)
      {
      QString line = QString ("<a href=\"page:%1\">%2</a>")
            .arg (_links.size ())
            .arg (tr ("%1, page %2").arg (source.stack)
                     .arg (source.page + 1).toHtmlEscaped ());

      if (!source.quote.isEmpty ())
         line += ": " + tr ("\"%1\"").arg (source.quote).toHtmlEscaped ();
      lines << line;
      _links << source;
      }
   if (!lines.isEmpty ())
      html += "<p>" + lines.join ("<br>") + "</p>";

   /* the model is not told that anything is left out, so it may say that
      there is nothing of the kind */
   if (!_asker->excluded ().isEmpty ())
      html += "<p><i>" + tr ("Not looked in: %1")
            .arg (_asker->excluded ().join (", ")).toHtmlEscaped ()
            + "</i></p>";
   finished (html);
   }


void AskWindow::showError (const QString &error)
   {
   finished ("<p>" + error.toHtmlEscaped () + "</p>");
   }


void AskWindow::followLink (const QUrl &url)
   {
   bool ok;
   int num = url.path ().toInt (&ok);

   if (!ok || num < 0)
      return;
   if (url.scheme () == "page" && num < _links.size ())
      {
      emit openPage (_links [num].stack, _links [num].page);
      }
   else if (url.scheme () == "steps" && num < _entries.size ())
      {
      _entries [num].show_steps = !_entries [num].show_steps;
      showEntries (false);
      }
   }


QString AskWindow::transcript () const
   {
   return _log->toPlainText ();
   }
