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
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrent>

#include "devicesettings.h"
#include "help.h"
#include "qscanner.h"
#include "xmlconfig.h"
#include "scannerchooser.h"

namespace {

//! the config value for listing only the scanners on this machine
const int kLocalOnly = 1;

//! the role holding a row's place in the list of scanners found
const int kFoundRole = Qt::UserRole;

//! the role marking the row of the scanner used last
const int kLastRole = Qt::UserRole + 1;

//! true if a SANE device name is a scanner reached over the network
bool onNetwork (const QString &name)
   {
   return name.startsWith ("net:");
   }

}  // namespace


ScannerChooser::ScannerChooser (QWidget *parent)
   : QDialog (parent)
   {
   setWindowTitle (tr ("Choose a scanner"));

   auto *layout = new QVBoxLayout (this);

   layout->addWidget (new QLabel (tr ("Choose the scanner to scan with")));

   _list = new QTreeWidget (this);
   _list->setColumnCount (Col_count);
   _list->setHeaderLabels ({ tr ("Scanner"), tr ("Kind"), tr ("Device") });
   _list->setRootIsDecorated (false);
   _list->setAllColumnsShowFocus (true);
   _list->header ()->setStretchLastSection (true);
   layout->addWidget (_list, 1);

   // directly in the window's layout, so that it grows as it wraps
   _status = new QLabel (this);
   _status->setWordWrap (true);
   layout->addWidget (_status);

   _network = new QCheckBox (tr ("Include scanners on the &network"), this);
   _network->setChecked (xmlConfig->intValue ("DEVICE_QUERY") != kLocalOnly);
   layout->addWidget (_network);

   // looking again is not an answer, so it is kept apart from those
   auto *bottom = new QHBoxLayout;
   auto *buttons = new QDialogButtonBox (this);

   _again = new QPushButton (tr ("&Look again"), this);
   _again->setAutoDefault (false);
   bottom->addWidget (_again);
   _busy = new QProgressBar (this);
   _busy->setRange (0, 0);
   _busy->setTextVisible (false);
   _busy->setMaximumWidth (80);
   _busy->hide ();
   bottom->addWidget (_busy);
   bottom->addStretch (1);
   buttons->addButton (QDialogButtonBox::Cancel);
   _use = buttons->addButton (tr ("&Use this scanner"),
                              QDialogButtonBox::AcceptRole);
   _use->setDefault (true);
   Help::addButton (buttons, Help::ChooseScanner);
   bottom->addWidget (buttons);
   layout->addLayout (bottom);

   connect (buttons, &QDialogButtonBox::accepted,
            this, &ScannerChooser::accept);
   connect (buttons, &QDialogButtonBox::rejected,
            this, &ScannerChooser::reject);
   connect (_again, &QPushButton::clicked, this, &ScannerChooser::look);
   connect (_list, &QTreeWidget::itemDoubleClicked,
            this, &ScannerChooser::accept);
   connect (_list, &QTreeWidget::currentItemChanged,
            this, &ScannerChooser::updateButtons);
   connect (_network, &QCheckBox::toggled, this, [this] (bool on) {
      xmlConfig->setIntValue ("DEVICE_QUERY", on ? 0 : kLocalOnly);
      if (looking ())
         _again_after = true;
      else
         look ();
      });
   connect (&_search, &QFutureWatcher<void>::finished,
            this, &ScannerChooser::listFound);

   _scanner = new QScanner ();
   if (!_scanner->initScanner ())
      setStatus (tr ("SANE could not be started, so no scanner can be "
                     "used"));
   resize (600, 360);
   updateButtons ();
   }


ScannerChooser::~ScannerChooser ()
   {
   // SANE cannot be shut down while it is looking
   _search.waitForFinished ();
   if (_scanner)
      {
      _scanner->close ();
      _scanner->exitScanner ();
      delete _scanner;
      }
   }


bool ScannerChooser::openLast ()
   {
   Found last = lastFound ();

   if (!_scanner || !_scanner->isInit () || last.name.isEmpty ())
      return false;
   if (openFound (last))
      return true;

   // a back end may only know a scanner once it has looked for it
   _scanner->getDeviceList (false);
   return openFound (last);
   }


QString ScannerChooser::lastScanner () const
   {
   Found last = lastFound ();
   QString scanner = QString ("%1 %2").arg (last.vendor, last.model)
                        .simplified ();

   return last.name.isEmpty () ? QString ()
          : scanner.isEmpty () ? last.name : scanner;
   }


QScanner *ScannerChooser::takeScanner ()
   {
   QScanner *scanner = _scanner;

   if (scanner && !scanner->isOpen ())
      return nullptr;
   _scanner = nullptr;
   return scanner;
   }


void ScannerChooser::look ()
   {
   if (looking () || !_scanner || !_scanner->isInit ())
      return;

   QScanner *scanner = _scanner;
   bool local = !_network->isChecked ();

   _looking = true;
   _busy->show ();
   setStatus (tr ("Looking for scanners..."));
   _search.setFuture (QtConcurrent::run ([scanner, local] () {
      scanner->getDeviceList (local);
      }));
   updateButtons ();
   }


bool ScannerChooser::looking () const
   {
   return _looking;
   }


QString ScannerChooser::status () const
   {
   return _status->text ();
   }


void ScannerChooser::accept ()
   {
   QTreeWidgetItem *item = _list->currentItem ();

   if (!item)
      return;
   if (looking ())
      {
      _pending = true;
      setStatus (tr ("Waiting for the search to finish..."));
      updateButtons ();
      return;
      }
   if (openItem (item))
      QDialog::accept ();
   }


void ScannerChooser::showEvent (QShowEvent *event)
   {
   QDialog::showEvent (event);
   if (_shown)
      return;
   _shown = true;

   // the scanner used last can be chosen while looking for the rest
   Found last = lastFound ();

   if (!last.name.isEmpty ())
      _list->setCurrentItem (addItem (last, true));
   for (int col = 0; col < Col_count - 1; col++)
      _list->resizeColumnToContents (col);
   look ();
   }


ScannerChooser::Found ScannerChooser::lastFound () const
   {
   return { xmlConfig->stringValue ("LAST_DEVICE"),
            xmlConfig->stringValue ("LAST_DEVICE_VENDOR"),
            xmlConfig->stringValue ("LAST_DEVICE_MODEL"),
            xmlConfig->stringValue ("LAST_DEVICE_TYPE") };
   }


QTreeWidgetItem *ScannerChooser::addItem (const Found &found, bool last)
   {
   auto *item = new QTreeWidgetItem (_list);
   QString scanner = QString ("%1 %2").arg (found.vendor, found.model)
                        .simplified ();

   if (scanner.isEmpty ())
      scanner = found.name;
   if (last)
      scanner = tr ("%1 (used last)").arg (scanner);
   item->setText (Col_scanner, scanner);
   item->setText (Col_kind, onNetwork (found.name)
                  ? tr ("%1, on the network").arg (found.type)
                  : found.type);
   item->setText (Col_device, found.name);
   item->setToolTip (Col_device, found.name);
   item->setData (Col_scanner, kFoundRole, -1);
   item->setData (Col_scanner, kLastRole, last);
   return item;
   }


void ScannerChooser::listFound ()
   {
   Found last = lastFound ();
   QString chosen;
   QTreeWidgetItem *cur = _list->currentItem ();

   _looking = false;
   if (cur)
      chosen = cur->text (Col_device);

   _found.clear ();
   for (int i = 0; i < _scanner->deviceCount (); i++)
      _found << Found { QString (_scanner->name (i)),
                        QString (_scanner->vendor (i)),
                        QString (_scanner->model (i)),
                        QString (_scanner->type (i)) };

   /* The scanner used last may have come back under another name, as a
      USB scanner does when plugged in elsewhere: then it is the one of
      the same make and model, on the network if it was */
   int match = -1;

   for (int i = 0; match == -1 && i < _found.size (); i++)
      if (_found [i].name == last.name)
         match = i;
   for (int pass = 0; pass < 2 && match == -1 && !last.name.isEmpty ();
        pass++)
      for (int i = 0; match == -1 && i < _found.size (); i++)
         if (_found [i].vendor == last.vendor
             && _found [i].model == last.model
             && (pass || onNetwork (_found [i].name)
                         == onNetwork (last.name)))
            match = i;

   _list->clear ();
   QTreeWidgetItem *select = nullptr;

   for (int i = 0; i < _found.size (); i++)
      {
      QTreeWidgetItem *item = addItem (_found [i], i == match);

      item->setData (Col_scanner, kFoundRole, i);
      if (_found [i].name == chosen || (!select && i == match))
         select = item;
      }

   // one used last which is not there now may still open, so keep it
   if (match == -1 && !last.name.isEmpty ())
      {
      QTreeWidgetItem *item = addItem (last, true);

      item->setText (Col_kind, tr ("not found just now"));
      if (!select && (chosen.isEmpty () || chosen == last.name))
         select = item;
      }
   if (!select)
      select = _list->topLevelItem (0);
   _list->setCurrentItem (select);
   for (int col = 0; col < Col_count - 1; col++)
      _list->resizeColumnToContents (col);

   _busy->hide ();
   if (_found.isEmpty ())
      setStatus (tr ("No scanners were found. Check that the scanner is "
                     "switched on and connected, then press Look again"));
   else
      setStatus (QString ());
   updateButtons ();

   if (_again_after)
      {
      _again_after = false;
      look ();
      }
   else if (_pending)
      {
      _pending = false;
      accept ();
      }
   }


bool ScannerChooser::openItem (QTreeWidgetItem *item)
   {
   int index = item->data (Col_scanner, kFoundRole).toInt ();
   Found found = index >= 0 && index < _found.size () ? _found [index]
                                                      : lastFound ();

   setEnabled (false);
   bool ok = openFound (found);

   setEnabled (true);
   if (!ok && !QScanner::msAuthorizationCancelled)
      setStatus (tr ("%1 could not be opened (%2). Check that it is "
                     "switched on and connected, or choose another")
                 .arg (item->text (Col_device),
                       sane_strstatus (_scanner->saneStatus ())));
   return ok;
   }


bool ScannerChooser::openFound (const Found &found)
   {
   _scanner->close ();
   _scanner->setVendor (found.vendor);
   _scanner->setModel (found.model);
   _scanner->setType (found.type);
   _scanner->setDeviceName (found.name.toLatin1 ().constData ());
   if (!_scanner->openDevice ())
      return false;

   xmlConfig->setStringValue ("LAST_DEVICE", found.name);
   xmlConfig->setStringValue ("LAST_DEVICE_VENDOR", found.vendor);
   xmlConfig->setStringValue ("LAST_DEVICE_MODEL", found.model);
   xmlConfig->setStringValue ("LAST_DEVICE_TYPE", found.type);

   QMap<QString, QString> kept = DeviceSettings::load (
      _scanner->deviceSettingsName (), DeviceSettings::last);

   if (!kept.isEmpty ())
      _scanner->setOptionsByName (kept);
   return true;
   }


void ScannerChooser::updateButtons ()
   {
   bool ready = _scanner && _scanner->isInit ();

   _again->setEnabled (ready && !looking ());
   _use->setEnabled (ready && _list->currentItem () && !_pending);
   }


void ScannerChooser::setStatus (const QString &text)
   {
   _status->setText (text);
   }
