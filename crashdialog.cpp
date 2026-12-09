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
#include <QDialogButtonBox>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QLabel>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>

#include "crashdialog.h"
#include "crashreport.h"
#include "crashsend.h"

/* Paperman Viewer keeps settings of its own, so both programs look for
   this one in Paperman's */
static const char *const offer_key = "crash/offer";

static QSettings *settings ()
   {
   static QSettings *qs;

   // in the format the rest of Paperman uses, which a test changes
   if (!qs)
      qs = new QSettings (QSettings::defaultFormat (), QSettings::UserScope,
                          "paperman", "paperman");
   return qs;
   }


CrashDialog::CrashDialog (const QStringList &reports, QWidget *parent)
   : QDialog (parent),
     _reports (reports),
     _send (new CrashSend (this))
   {
   QVBoxLayout *lay = new QVBoxLayout (this);
   QString text;
   qint64 dump_size = 0;

   setWindowTitle (tr ("Paperman closed unexpectedly"));

   for (const QString &report : reports)
      {
      QFile file (report);
      QString dump = CrashReport::dumpFor (report);

      if (file.open (QIODevice::ReadOnly))
         {
         if (!text.isEmpty ())
            text += "\n";
         text += QString::fromUtf8 (file.readAll ());
         }
      if (!dump.isEmpty ())
         dump_size += QFileInfo (dump).size ();
      }

   QLabel *intro = new QLabel (this);

   intro->setWordWrap (true);
   intro->setText ((reports.size () > 1
      ? tr ("Paperman has closed unexpectedly %1 times since you were last "
            "asked.").arg (reports.size ())
      : tr ("Paperman closed unexpectedly the last time it ran."))
      + " " + tr ("A report of where it stopped can be sent to Paperman's "
                  "developers, to help put it right. This is exactly what "
                  "would be sent:"));
   lay->addWidget (intro);

   _text = new QPlainTextEdit (this);
   _text->setReadOnly (true);
   _text->setLineWrapMode (QPlainTextEdit::NoWrap);
   _text->setFont (QFontDatabase::systemFont (QFontDatabase::FixedFont));
   _text->setPlainText (text);
   _text->setMinimumSize (560, 280);
   lay->addWidget (_text);

   _dump = new QCheckBox (this);
   _dump->setText (tr ("Send the memory dump too (%1). It helps find the "
                       "cause, but may hold parts of the documents which "
                       "were open")
                   .arg (QLocale ().formattedDataSize (dump_size)));
   _dump->setVisible (dump_size > 0);
   lay->addWidget (_dump);

   _never = new QCheckBox (tr ("Do not ask about this again"), this);
   lay->addWidget (_never);

   _status = new QLabel (this);
   _status->setWordWrap (true);
   _status->setTextInteractionFlags (Qt::TextSelectableByMouse);
   _status->hide ();
   lay->addWidget (_status);

   QDialogButtonBox *buttons = new QDialogButtonBox (this);

   _send_button = buttons->addButton (tr ("&Send"),
                                      QDialogButtonBox::AcceptRole);
   _skip_button = buttons->addButton (tr ("&Don't send"),
                                      QDialogButtonBox::RejectRole);
   _send_button->setDefault (true);
   lay->addWidget (buttons);

   connect (_send_button, &QPushButton::clicked, this,
            &CrashDialog::sendReports);
   connect (_skip_button, &QPushButton::clicked, this,
            &CrashDialog::dontSend);
   connect (_send, &CrashSend::done, this, &CrashDialog::sent);
   }


CrashDialog *CrashDialog::offer (QWidget *parent)
   {
   if (!enabled ())
      return nullptr;

   QStringList reports = CrashReport::pending (CrashReport::defaultDir ());

   if (reports.isEmpty ())
      return nullptr;

   CrashDialog *dlg = new CrashDialog (reports, parent);

   dlg->setAttribute (Qt::WA_DeleteOnClose);
   dlg->show ();
   return dlg;
   }


bool CrashDialog::enabled ()
   {
   return settings ()->value (offer_key, true).toBool ();
   }


void CrashDialog::setEnabled (bool enable)
   {
   settings ()->setValue (offer_key, enable);
   settings ()->sync ();
   }


QString CrashDialog::status () const
   {
   return _status->isVisible () || !_status->text ().isEmpty ()
      ? _status->text () : QString ();
   }


bool CrashDialog::offersDump () const
   {
   return !_dump->isHidden ();
   }


void CrashDialog::setSendDump (bool send)
   {
   _dump->setChecked (send);
   }


void CrashDialog::sendReports ()
   {
   if (_never->isChecked ())
      setEnabled (false);
   _send_button->setEnabled (false);
   _skip_button->setEnabled (false);
   _dump->setEnabled (false);
   _never->setEnabled (false);
   _status->setText (tr ("Sending..."));
   _status->show ();
   _send->send (_reports, offersDump () && _dump->isChecked ());
   }


void CrashDialog::dontSend ()
   {
   if (_never->isChecked ())
      setEnabled (false);
   const QStringList reports = _reports;

   for (const QString &report : reports)
      CrashReport::done (report);
   reject ();
   }


void CrashDialog::sent (bool ok, const QString &error)
   {
   const QStringList &refs = _send->refs ();

   if (ok)
      _status->setText (tr ("Sent, thank you. If you write about this "
                            "crash, quote: %1").arg (refs.join (", ")));
   else
      _status->setText (tr ("The report could not be sent: %1. It is kept, "
                            "and offered again next time.").arg (error));

   // the button which was Don't send now just closes the window
   _skip_button->setText (tr ("&Close"));
   _skip_button->setEnabled (true);
   disconnect (_skip_button, nullptr, this, nullptr);
   connect (_skip_button, &QPushButton::clicked, this, &QDialog::accept);
   emit sendDone (ok);
   }
