/*
License: GPL-2
  An electronic filing cabinet: scan, print, stack, arrange
 Copyright (C) 2009 Simon Glass, chch-kiwi@users.sourceforge.net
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

#include <QSettings>
#include <QMessageBox>
#include <QThread>

#include "activitylog.h"
#include "appearance.h"
#include "mailer.h"
#include "mainwidget.h"
#include "ocrreader.h"
#include "options.h"
#include "stackname.h"
#include "asker.h"
#include "assistant.h"
#include "claudeapi.h"
#include "crashdialog.h"
#include "scanformat.h"
#include "secrets.h"
#include "updatecheck.h"

#include <qvariant.h>
#include <qimage.h>
#include <qpixmap.h>

#include "xmlconfig.h"
#include "sliderbox.h"

#include "ui_printopt.h"


/*
 *  Constructs a Options as a child of 'parent', with the
 *  name 'name' and widget flags set to 'f'.
 *
 *  The dialog will by default be modeless, unless you set 'modal' to
 *  true to construct a modal dialog.
 */
Options::Options(QWidget* parent, const char* name, bool modal, Qt::WindowFlags fl)
    : QDialog(parent, fl)
{
    setObjectName(name);
    setModal(modal);
    setupUi(this);

    init();
}

/*
 *  Destroys the object and frees any allocated resources
 */
Options::~Options()
{
    // no need to delete child widgets, Qt does it all for us
}

/*
 *  Sets the strings of the subwidgets using the current
 *  language.
 */
void Options::languageChange()
{
    retranslateUi(this);
}


/****************************************************************************
** ui.h extension file, included from the uic-generated form implementation.
**
** If you want to add, delete, or rename functions or slots, use
** Qt Designer to update this file, preserving your code.
**
** You should not define a constructor or destructor in this file.
** Instead, write your code in functions called init() and destroy().
** These will automatically be called by the form's constructor and
** destructor.
*****************************************************************************/


void Options::setMainwidget( Mainwidget *main )
{
   _main = main;
}


void Options::init()
{
   int single_val = xmlConfig->intValue("SCAN_SINGLE");
   int stack_val = xmlConfig->intValue("SCAN_STACK_COUNT");

   jpeg->setChecked (xmlConfig->boolValue ("SCAN_USE_JPEG"));
   scanAsPdf->setChecked (ScanFormat::pdf ());
   readText->setChecked (OcrReader::enabled ());
   keepActivity->setChecked (ActivityLog::kept ());

   // none chosen leaves it to Paperman, which the box shows as Automatic
   readWorkers->setRange (0, qMax (1, QThread::idealThreadCount ()));
   readWorkers->setValue (qMin (OcrReader::workersSetting (),
                                readWorkers->maximum ()));
   readWorkers->setEnabled (readText->isChecked ());
   connect (readText, &QCheckBox::toggled, readWorkers, &QWidget::setEnabled);

   single->setRange (1, 999);
   limit->setChecked (single_val > 0);
   single->setEnabled (single_val > 0);
   single->setValue (single_val);

   stackCount->setRange (1, 999);
   stackLimit->setChecked (stack_val > 0);
   stackCount->setEnabled (stack_val > 0);
   stackCount->setValue (stack_val);

   blank->setCurrentIndex (xmlConfig->intValue("SCAN_BLANK"));
   threshold->setRange (10, 5000);
   threshold->setTitle ("Blank threshold n:1");
   threshold->setValue (xmlConfig->intValue("SCAN_BLANK_THRESHOLD"));

   QSettings qs;

   group->setText(qs.value("files/group").toString());

   // the pattern is shown as chosen, with an example of the name it gives
   QString pattern = StackName::pattern ();

   stackPattern->setPlaceholderText (StackName::defaultPattern ());
   stackPattern->setText (pattern == StackName::defaultPattern () ? QString ()
                                                                  : pattern);
   connect (stackPattern, &QLineEdit::textChanged, this,
            &Options::updateStackExample);
   updateStackExample ();

   // the entries are in the order of Mailer::e_how
   emailHow->setCurrentIndex (Mailer::how ());

   // the entries are in the order of Appearance::e_mode
   appearance->setCurrentIndex (Appearance::mode ());

   checkUpdates->setChecked (UpdateCheck::enabled ());
   // the entries are in the order of CrashDialog::e_mode
   crashReports->setCurrentIndex (CrashDialog::mode ());
   crashDump->setChecked (CrashDialog::sendDump ());
   crashDump->setEnabled (CrashDialog::mode () == CrashDialog::Send);
   connect (crashReports,
            QOverload<int>::of (&QComboBox::currentIndexChanged), crashDump,
            [this] (int index)
      {
      crashDump->setEnabled (index == CrashDialog::Send);
      });

   // only Windows writes a memory dump
#ifndef Q_OS_WIN
   crashDump->hide ();
#endif

   assistantEnable->setChecked (Assistant::enabled ());
   // which of the two it is, and then what each needs
   bool by_key = Assistant::via () == Assistant::V_key;

   assistantByKey->setChecked (by_key);
   assistantByCommand->setChecked (!by_key);
   assistantGetKey->setText (tr (
      "<a href=\"%1\">Make a key</a> on Anthropic's website. They charge "
      "your account there for each question.")
         .arg (ClaudeApiBackend::key_page));
   assistantCommand->setText (Assistant::command ());
   connect (assistantByKey, &QRadioButton::toggled, this, [this] (bool by_key)
      {
      QString was = Assistant::defaultModel (by_key ? Assistant::V_command
                                                    : Assistant::V_key);

      // each way has its own model, unless the user has chosen another
      if (assistantModel->currentText () == was)
         assistantModel->setEditText (Assistant::defaultModel (
               by_key ? Assistant::V_key : Assistant::V_command));
      updateAssistant ();
      });
   connect (assistantKey, &QLineEdit::textChanged, this,
            &Options::updateAssistant);
   connect (assistantForget, &QPushButton::clicked, this, [this]
      {
      _forget_key = true;
      assistantKey->clear ();
      updateAssistant ();
      });
   connect (assistantCheck, &QPushButton::clicked, this,
            &Options::checkAssistant);

   // however it closes, a key which was not wanted is not to lie about
   connect (this, &QDialog::finished, this, [this]
      {
      assistantKey->clear ();
      _forget_key = false;
      updateAssistant ();
      });
   updateAssistant ();
   assistantModel->addItems (Assistant::models ());
   assistantModel->setEditText (Assistant::model ());
   connect (assistantModel, &QComboBox::editTextChanged, this,
            &Options::updateAssistant);
   assistantKeepFacts->setChecked (Asker::keepFactsSetting ());
   assistantExcluded->setPlainText (Asker::excludedSetting ().join ('\n'));

   connect (help, &QPushButton::clicked, this,
            [this] { Help::show (helpTopic ()); });
   Help::addShortcut (this, [this] { return helpTopic (); });

   connect (threshold, &SliderBox::valueChanged, this, &Options::updateThreshold);
   connect (limit, SIGNAL (toggled(bool)), single, SLOT (setEnabled(bool)));
   connect (stackLimit, SIGNAL (toggled(bool)), stackCount, SLOT (setEnabled(bool)));

   _main = 0;
}


Help::Topic Options::helpTopic() const
{
   QWidget *tab = tabWidget->currentWidget ();

   // the pattern for new stacks has a section of its own
   if (tab == files && stackPattern->hasFocus ())
      return Help::topic (Help::StackNames);

   Help::Id id = tab == look ? Help::OptionsLook
               : tab == files ? Help::OptionsFiles
               : tab == updates ? Help::OptionsUpdates
               : tab == assistantTab ? Help::OptionsAssistant
               : Help::OptionsScan;

   return Help::topic (id);
}

void Options::updateAssistant ()
{
   bool by_key = assistantByKey->isChecked ();
   bool kept = ClaudeApiBackend::hasKey () && !_forget_key;

   assistantKey->setEnabled (by_key);
   assistantForget->setEnabled (by_key && kept);
   assistantCommand->setEnabled (!by_key);
   assistantCommandLabel->setEnabled (!by_key);
   if (!kept)
      assistantKey->setPlaceholderText (tr ("Paste the key here"));
   else if (Secrets::inFile (ClaudeApiBackend::secret_name))
      assistantKey->setPlaceholderText (
         tr ("There is a key, in a file which only you can read"));
   else
      assistantKey->setPlaceholderText (
         tr ("There is a key, in your password store"));

   // what was tried is not what is shown any more
   assistantChecked->clear ();
}


void Options::checkAssistant ()
{
   std::unique_ptr<AssistantBackend> backend;
   QString model = assistantModel->currentText ().trimmed ();
   QString command = assistantCommand->text ().trimmed ();

   if (model.isEmpty ())
      model = Assistant::defaultModel (assistantByKey->isChecked ()
                                       ? Assistant::V_key
                                       : Assistant::V_command);
   if (command.isEmpty ())
      command = Assistant::default_command;
   if (assistantByKey->isChecked ())
      {
      if (assistantKey->text ().trimmed ().isEmpty ()
          && (_forget_key || !ClaudeApiBackend::hasKey ()))
         {
         assistantChecked->setText (tr ("Paste a key first"));
         return;
         }
      backend = std::make_unique<ClaudeApiBackend> (model,
                                                    assistantKey->text ());
      }
   else
      backend = std::make_unique<ClaudeCommandBackend> (command, model);

   assistantCheck->setEnabled (false);
   assistantChecked->setText (tr ("Asking Claude..."));
   Assistant::check (*backend, this, [this] (const QString &error)
      {
      assistantCheck->setEnabled (true);
      assistantChecked->setText (error.isEmpty ()
         ? tr ("Claude answered, so this works") : error);
      });
}


void Options::saveKey ()
{
   QString key = assistantKey->text ().trimmed ();

   if (key.isEmpty () && !_forget_key)
      return;
   _forget_key = false;
   assistantKey->clear ();

   // the password store may ask to be unlocked, long after this has closed
   ClaudeApiBackend::setKey (key, this, [this] (const QString &error)
      {
      updateAssistant ();
      if (!error.isEmpty ())
         QMessageBox::warning (_main, tr ("Paperman"),
            tr ("The API key for Claude is not kept. %1").arg (error));
      });
}


void Options::showAssistant ()
{
   tabWidget->setCurrentWidget (assistantTab);
}

void Options::ok_clicked()
{
   xmlConfig->setBoolValue("SCAN_USE_JPEG" ,jpeg->isChecked ());
   ScanFormat::setPdf (scanAsPdf->isChecked ());
   OcrReader::setEnabled (readText->isChecked ());
   ActivityLog::setKept (keepActivity->isChecked ());
   OcrReader::setWorkersSetting (readWorkers->value ());

   // the reader which is running takes this up for the pages it starts next
   if (_main)
      _main->ocrReader ()->setWorkers (OcrReader::workers ());

   int single_val = limit->isChecked () ? single->value () : 0;
   int stack_val = stackLimit->isChecked () ? stackCount->value () : 0;
   xmlConfig->setIntValue("SCAN_SINGLE", single_val);
   xmlConfig->setIntValue("SCAN_STACK_COUNT", stack_val);
   xmlConfig->setIntValue("SCAN_BLANK", blank->currentIndex ());
   xmlConfig->setIntValue("SCAN_BLANK_THRESHOLD", threshold->value ());

   QSettings qs;

   qs.setValue("files/group", group->text());
   StackName::setPattern (stackPattern->text ());
   Mailer::setHow ((Mailer::e_how)emailHow->currentIndex ());

   if (appearance->currentIndex () != Appearance::mode ())
      Appearance::setMode ((Appearance::e_mode)appearance->currentIndex ());

   UpdateCheck::setEnabled (checkUpdates->isChecked ());
   CrashDialog::setMode ((CrashDialog::e_mode)crashReports->currentIndex ());
   CrashDialog::setSendDump (crashDump->isChecked ());

   Assistant::setEnabled (assistantEnable->isChecked ());
   Assistant::setVia (assistantByKey->isChecked () ? Assistant::V_key
                                                   : Assistant::V_command);
   saveKey ();
   Assistant::setCommand (assistantCommand->text ());
   Assistant::setModel (assistantModel->currentText ());
   Asker::setKeepFactsSetting (assistantKeepFacts->isChecked ());
   Asker::setExcludedSetting (assistantExcluded->toPlainText ()
                                 .split ('\n', Qt::SkipEmptyParts));

   close ();
}


void Options::cancel_clicked()
{
   close ();
}


void Options::updateStackExample ()
{
   stackPatternExample->setText (tr ("e.g. %1").arg (StackName::make (
      stackPattern->text (), QDateTime::currentDateTime ())));
}


void Options::updateThreshold( int value)
{
   double cov;

   // calculate coverage
   if (value)
      cov = 1.0 / value;
   else
      cov = 1;
   coverageStr->setText (QString ("%1%").arg (cov * 100, 0, 'f', 1));
}


