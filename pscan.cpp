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

#include <QDebug>
#include <QHeaderView>
#include <QInputDialog>
#include <QMessageBox>
#include "wasm/noprocess.h"
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QTableView>
#include <QTimer>

#include "folderlist.h"
#include "pscan.h"
#include <qvariant.h>
#include "xmlconfig.h"
#include "sliderbox.h"
#include "papersizes.h"
#include "scanformat.h"

Preset::Preset(QString name, QScanner::format_t format, int dpi, bool duplex,
               bool auto_colour)
    : _name(name), _format(format), _auto(auto_colour), _dpi(dpi),
      _duplex(duplex), _feed(Any), _autosize(Any), _deskew(Any),
      _bright(Any), _contrast(Any), _valid(true)
{
}

Preset::~Preset()
{
}

bool Preset::matches(Preset &other)
{
   auto same = [](int mine, int theirs) {
      return mine == Any || mine == theirs;
   };

   return other._valid && _format == other._format && _auto == other._auto &&
         _dpi == other._dpi && _duplex == other._duplex &&
         (_size.isEmpty() || _size == other._size) &&
         same(_feed, other._feed) && same(_autosize, other._autosize) &&
         same(_deskew, other._deskew) && same(_bright, other._bright) &&
         same(_contrast, other._contrast);
}

/*
 *  Constructs a Pscan as a child of 'parent', with the
 *  name 'name' and widget flags set to 'f'.
 *
 *  The dialog will by default be modeless, unless you set 'modal' to
 *  true to construct a modal dialog.
 */
Pscan::Pscan(QWidget* parent, const char* name, bool modal, Qt::WindowFlags fl)
    : QDialog(parent, fl)
{
    setObjectName(name);
    setModal(modal);
    setupUi(this);
    connect(bright, &SliderBox::valueChanged, this, &Pscan::brightChanged);
    connect(contrast, &SliderBox::valueChanged, this, &Pscan::contrastChanged);
    connect(pageSize, SIGNAL(activated(int)), this, SLOT(size_activated(int)));
    connect(res, SIGNAL(activated(int)), this, SLOT(res_activated(int)));
    connect(duplex, SIGNAL(clicked()), this, SLOT(duplex_clicked()));
    connect(autosize, SIGNAL(clicked()), this, SLOT(autosize_clicked()));
    autosize->hide ();
    connect(deskew, SIGNAL(clicked()), this, SLOT(deskew_clicked()));
    deskew->hide ();
    connect(sideways, SIGNAL(activated(int)), this, SLOT(sideways_activated(int)));
    if (xmlConfig)
       {
       sideways->setCurrentIndex (xmlConfig->intValue ("SCAN_SIDEWAYS"));
       }
    connect(adf, SIGNAL(clicked()), this, SLOT(adf_clicked()));
    connect(scan, SIGNAL(clicked()), this, SLOT(scan_clicked()));
    connect(settings, SIGNAL(clicked()), this, SLOT(settings_clicked()));
    connect(source, SIGNAL(clicked()), this, SLOT(source_clicked()));
    connect(reset, SIGNAL(clicked()), this, SLOT(reset_clicked()));
    connect(options, SIGNAL(clicked()), this, SLOT(options_clicked()));
    connect(cancel, SIGNAL(clicked()), this, SLOT(cancel_clicked()));
    format->setId(mono, QScanner::mono);
    format->setId(grey, QScanner::grey);
    format->setId(dither, QScanner::dither);
    format->setId(colour, QScanner::colour);
    format->setId(autoMode, AutoId);
    _chosen = -1;
    _pending = -1;

    _folders = new Folderlist(folderName, this);

    // a folder made on a server, once it is there, is where the scan goes
    connect(_folders, &Folderlist::folderMade, this,
            [this](const QString &path) {
       _main->scanIntoPath(path);
    });

    init();
    readSettings();
}

/*
 *  Destroys the object and frees any allocated resources
 */
Pscan::~Pscan()
{
    // no need to delete child widgets, Qt does it all for us
}

void Pscan::reject()
{
   _folders->hide();
   QDialog::reject();
}

void Pscan::presetAdd(const Preset& pre)
{
    _presets.push_back(pre);
    preset->addItem(pre._name);
    presetTip(_presets.size() - 1);
}

void Pscan::presetTip(int item)
{
   const Preset &pre = _presets[item];
   QString tip;

   if (!pre._options.isEmpty())
      tip = QString("Also puts back %1 other settings of the %2")
            .arg(pre._options.size()).arg(pre._device);
   preset->setItemData(item, tip, Qt::ToolTipRole);
}

void Pscan::readSettings()
{
   QMap<QString, QScanner::format_t> formats;
   QSettings qs;

   restoreGeometry(qs.value("pscan/geometry").toByteArray());

   formats["mono"] = QScanner::mono;
   formats["dither"] = QScanner::dither;
   formats["grey"] = QScanner::grey;
   formats["colour"] = QScanner::colour;

   int size = qs.beginReadArray("preset");
   for (int i = 0; i < size; i++)
      {
      qs.setArrayIndex (i);
      QString name = qs.value("name").toString();
      QString format = qs.value("format").toString();
      uint dpi = qs.value("dpi").toInt();
      bool duplex = qs.value("duplex").toBool();
      QScanner::format_t fmt = QScanner::mono;
      bool auto_colour = format == "auto";   // scanned in colour

      if (auto_colour)
         fmt = QScanner::colour;
      else if (formats.contains(format))
         fmt = formats[format];

      Preset preset(name, fmt, dpi, duplex, auto_colour);

      // what a preset saved before these were kept does not have
      auto opt = [&qs](const char *key) {
         return qs.contains(key) ? qs.value(key).toInt() : (int)Preset::Any;
      };
      preset._size = qs.value("size").toString();
      preset._feed = opt("feed");
      preset._autosize = opt("autosize");
      preset._deskew = opt("deskew");
      preset._bright = opt("bright");
      preset._contrast = opt("contrast");

      preset._device = qs.value("device").toString();
      qs.beginGroup("options");
      for (const QString &key : qs.childKeys())
         preset._options[key] = qs.value(key).toString();
      qs.endGroup();
      presetAdd(preset);
      }
   qs.endArray();

   if (!size) {
       // Create some standard ones
       presetAdd(Preset("Monochrome 300dpi duplex", QScanner::mono, 300, true));
       presetAdd(Preset("Auto 200dpi duplex", QScanner::colour, 200, true,
                        true));
   }
   preset->addItem ("Add preset...");
   preset->addItem ("Update preset");
   preset->addItem ("Rename preset...");
   preset->addItem ("Delete preset...");

   // Add a custom one which cannot be selected, but shows when the settings
   // don't match any item
   preset->addItem ("<custom>");
   presetSetEnabled(Preset::custom, false);
   presetMenuUpdate();
}

/*
 *  Sets the strings of the subwidgets using the current
 *  language.
 */
void Pscan::languageChange()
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

void Pscan::init()
{
    res->addItem("200");
    res->addItem ("300");
    res->addItem ("400");
    res->addItem ("Other");

    _ctl = &_real;
    _waiting = false;

    _do_preset_check = false;

    setupBright ();

    /* the type of file new scans are kept as, the same choice as in the
       Options dialog */
    showFileType ();
    connect (fileType, QOverload<int>::of (&QComboBox::activated), this,
             [] (int item) { ScanFormat::setPdf (item == 0); });

    /* setup the shortcut for finding a folder to scan into; Ctrl-F is
       left to Go to folder, so that it does the same thing whether this
       panel is open or not */
    QObject::connect(new QShortcut(QKeySequence(Qt::Key_F4), this,
                                   nullptr, nullptr, Qt::ApplicationShortcut),
                     &QShortcut::activated, this, &Pscan::focusFind);

    // setup the keyboard shortcuts Ctrl-1 to Ctrl-5 for presets
    QObject::connect(new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_1), this,
                                   nullptr, nullptr, Qt::ApplicationShortcut),
                     &QShortcut::activated, this, &Pscan::presetShortcut1);
    QObject::connect(new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_2), this,
                                   nullptr, nullptr, Qt::ApplicationShortcut),
                     &QShortcut::activated, this, &Pscan::presetShortcut2);
    QObject::connect(new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_3), this,
                                   nullptr, nullptr, Qt::ApplicationShortcut),
                     &QShortcut::activated, this, &Pscan::presetShortcut3);
    QObject::connect(new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_4), this,
                                   nullptr, nullptr, Qt::ApplicationShortcut),
                     &QShortcut::activated, this, &Pscan::presetShortcut4);
    QObject::connect(new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_5), this,
                                   nullptr, nullptr, Qt::ApplicationShortcut),
                     &QShortcut::activated, this, &Pscan::presetShortcut5);

    QObject::connect(new QShortcut(QKeySequence(Qt::ALT | Qt::Key_A), this,
                                   nullptr, nullptr, Qt::ApplicationShortcut),
                     &QShortcut::activated, this, &Pscan::selectA4);
    QObject::connect(new QShortcut(QKeySequence(Qt::ALT | Qt::Key_L), this,
                                   nullptr, nullptr, Qt::ApplicationShortcut),
                     &QShortcut::activated, this, &Pscan::toggleLetter);
}


void Pscan::saveSettings()
   {
   QMap<QScanner::format_t, QString> formats;
   QSettings qs;

   formats[QScanner::mono] = "mono";
   formats[QScanner::dither] = "dither";
   formats[QScanner::grey] = "grey";
   formats[QScanner::colour] = "colour";

   qs.setValue("pscan/geometry", saveGeometry());

   /* start the list afresh, since a preset only writes the settings it
      has, and the one before it in the same place may have had others */
   qs.remove("preset");
   qs.beginWriteArray("preset");
   for (uint i = 0; i < _presets.size(); i++)
      {
      const Preset& preset = _presets[i];

      qs.setArrayIndex(i);
      qs.setValue("name", preset._name);
      qs.setValue("format", preset._auto ? "auto" : formats[preset._format]);
      qs.setValue("dpi", preset._dpi);
      qs.setValue("duplex", preset._duplex);

      // only the settings the preset has, so that the rest stay unset
      auto opt = [&qs](const char *key, int value) {
         if (value != Preset::Any)
            qs.setValue(key, value);
      };
      if (!preset._size.isEmpty())
         qs.setValue("size", preset._size);
      opt("feed", preset._feed);
      opt("autosize", preset._autosize);
      opt("deskew", preset._deskew);
      opt("bright", preset._bright);
      opt("contrast", preset._contrast);
      if (!preset._options.isEmpty()) {
         qs.setValue("device", preset._device);
         for (auto it = preset._options.begin();
              it != preset._options.end(); ++it)
            qs.setValue("options/" + it.key(), it.value());
      }
      }
   qs.endArray();
   }


void Pscan::closing()
   {
   saveSettings();
   }

void Pscan::scanStarting()
{
   _folders->scanStarting();
}


/* The combo is filled in when the panel is built and shows a paper size
   from the start, but nothing tells the scanner about it unless the user
   picks it again. The scanner uses the window saved with the device,
   which may be from another session, another scanner, or one turned
   round for sheets fed sideways, and then the page is not the size the
   panel says: most often it is cut off at the foot. Send the size shown
   before each scan so that the two agree.

   A window the user set by hand in the options shows as "User size" and
   is left alone, since there is no size to send for it */
void Pscan::applyPageSize (void)
{
   QString name = pageSize->currentText ();

   if (name.isEmpty ())
      return;
   for (int i = 0; !_ctl->sizeName (i).isEmpty (); i++)
      if (_ctl->sizeName (i) == name)
      {
         if (i != 1)
            selectSize (i);
         return;
      }
}

void Pscan::scannerChanged (QScanner *scanner)
{
   _real.setScanner (scanner);
   refresh ();
}


void Pscan::setControl (ScanControl *ctl)
{
   _ctl = ctl ? ctl : &_real;
   loadSizes ();
   updateDeskew ();
   refresh ();
}


void Pscan::refresh (void)
{
    bool disabled = !_ctl->present ();

    adf->setDisabled(disabled);
    duplex->setDisabled(disabled);
    res->setDisabled(disabled);
    mono->setDisabled(disabled);
    grey->setDisabled(disabled);
    dither->setDisabled(disabled);
    colour->setDisabled(disabled);
    if (disabled)
        return;
    setWindowTitle (_ctl->title ());

    int adf_type = _ctl->adfType();

    adf->setDisabled(adf_type == 0);
    adf->setChecked(_ctl->useAdf ());

    duplex->setChecked(_ctl->duplex ());
    int dpix = _ctl->xDpi ();
    int dpiy = _ctl->yDpi ();
    if ((dpix == dpiy || !dpiy)
         && (dpix == 200 || dpix == 300 || dpix == 400))
         res->setCurrentIndex (dpix / 100 - 2);
    else
         res->setCurrentIndex(3);
    QScanner::format_t f = _ctl->format ();

    /* Auto scans in colour, so a colour scanner is Auto when paperman is to
       decide each page's colour */
    QAbstractButton *b = f == QScanner::colour && xmlConfig
          && xmlConfig->boolValue ("SCAN_AUTO_COLOUR")
       ? autoMode : format->button(f);

    if (b)
        b->setChecked(true);
    setupBright ();
    updateDeskew ();
    updateAutoSize ();

    // the preset chosen before there was a scanner to give it to
    if (_pending >= 0 && _pending < (int)_presets.size() && _ctl->settable())
       {
       int item = _pending;

       _pending = -1;
       presetSelect (item);
       }
    else if (_do_preset_check)
       presetCheck();
    _folders->checkFolders();
}


void Pscan::setMainwidget(Mainwidget *main)
{
    _main = main;
   _folders->setMainwidget(main);

   /* Start from the default preset only the first time, when no scanner
      has been chosen: after that the scanner has the settings last used,
      which are kept */
   if (!xmlConfig || xmlConfig->stringValue("LAST_DEVICE").isEmpty())
      presetSelect(defaultPreset());

   // either way, the list shows the preset the panel matches from now on
   _do_preset_check = true;
   presetCheck();
}


/* The preset the panel starts with on a first run, and goes back to on
   Reset: the second when there is one, which of the standard ones is
   colour at 200dpi. Most papers have some colour on them, a letterhead or
   a signature, and at 200dpi they are read as easily and take far less
   room than at 300 */
int Pscan::defaultPreset(void)
{
   return _presets.size() > 1 ? 1 : 0;
}


void Pscan::source_clicked()
{
   _main->selectScanner ();
}


void Pscan::settings_clicked()
{
   _main->scannerSettings ();
}


void Pscan::on_format_idClicked( int id)
{
   /* Auto scans in colour, and paperman decides from the pixels whether
      each page needs it, so that is a setting of ours rather than one of
      the scanner's */
   QScanner::format_t format = id == AutoId ? QScanner::colour
                                            : (QScanner::format_t)id;

   if (xmlConfig)
      xmlConfig->setBoolValue ("SCAN_AUTO_COLOUR", id == AutoId);
   _ctl->setFormat (format, xmlConfig && xmlConfig->boolValue ("SCAN_USE_JPEG"));
}


void Pscan::pendingDone()
{
   // called when format changed (handle delay)
   setupBright();
}


void Pscan::adf_clicked()
{
   _ctl->setAdf (adf->isChecked ());
}


void Pscan::duplex_clicked()
{
   _ctl->setDuplex (duplex->isChecked ());
}


void Pscan::autosize_clicked()
{
   _ctl->setAutoSize (autosize->isChecked ());

   /* the size the user chose may no longer apply, and where it still
      does it is now the most a page can be rather than what it is */
   updateAutoSize ();
   if (_do_preset_check)
      presetCheck();
}


/* The scanner straightens the sheet and cuts the page down to it,
   which it does better than anything paperman can do to the page
   afterwards, at the cost of reading each page in full before passing
   it on */
void Pscan::deskew_clicked()
{
   _ctl->setDeskewCrop (deskew->isChecked ());

   // the scanner decides the size of a page now
   updateAutoSize ();
   if (_do_preset_check)
      presetCheck();
}


void Pscan::updateDeskew (void)
{
   bool has = _ctl->hasDeskewCrop ();

   deskew->setVisible (has);
   if (has)
      deskew->setChecked (_ctl->deskewCrop ());
}


/* likewise paperman turns the pages itself */
void Pscan::sideways_activated(int how)
{
   if (xmlConfig)
      xmlConfig->setIntValue ("SCAN_SIDEWAYS", how);

   if (_do_preset_check)
      presetCheck();
}


void Pscan::updateAutoSize (void)
{
   bool has = _ctl->hasAutoSize ();
   bool deskewing = _ctl->hasDeskewCrop () && _ctl->deskewCrop ();

   autosize->setVisible (has);

   /* with the scanner cutting each page down to the sheet, the size
      the user chose is the window it scans within: a page comes out at
      that size or smaller, never larger, so say so */
   bool cutting = deskewing || (has && _ctl->autoSize ());

   sizeLabel->setText (cutting ? tr ("Max size") : tr ("Size"));

   /* Only leave the size out of the user's hands when the scanner pays
      no heed to it: the finet back end's auto-size makes the window's
      settings inactive. The fujitsu back end's ald trims only the
      length, and its straightening crops within the window, so for both
      the window is still the most a page can be, and it is the setting
      to reach for when one comes out short */
   if (has)
      autosize->setChecked (_ctl->autoSize ());
   pageSize->setDisabled (has && autosize->isChecked ()
                          && _ctl->autoSizeTrimsWidth ());
   updateLongSize (cutting);

   /* grey the label with the box it belongs to, so that a size which
      is not ours to set does not look as though it is */
   sizeLabel->setEnabled (pageSize->isEnabled ());
}


void Pscan::res_activated( int id)
{
    static int dpi_lookup [] = {200, 300, 400};

    if (id < 3)
      _ctl->setDpi (dpi_lookup [id]);
}


void Pscan::brightChanged(int bright)
{
    if (!_ctl->present ())
       return;
    if (_ctl->format () == QScanner::mono)
       _ctl->setExposure (bright);
    else
       _ctl->setBrightness (bright);
    if (_do_preset_check)
       presetCheck();
}


void Pscan::contrastChanged(int contrast)
{
    if (!_ctl->present ())
       return;
    if (_ctl->format () != QScanner::mono)
       _ctl->setContrast (contrast);
    if (_do_preset_check)
       presetCheck();
}


void Pscan::reset_clicked()
{
   if (_presets.size()) {
      presetSelect(defaultPreset());
   } else if (_ctl->present ()) {
      _ctl->setFormat (QScanner::mono, false);
      _ctl->setExposure (128);
      _ctl->setAdf (true);
      _ctl->setDuplex (false);
      _ctl->setDpi (300);
   }
   _ctl->setSize(_default_papersize_id);
   pageSize->setCurrentIndex(_default_papersize_id);
   presetCheck();
}

void Pscan::scan_clicked()
{
   QModelIndex ind;

   /* while the scan waits for a misfeed to be cleared, this says that
      the paper path is clear, as the scanner's own Scan button does */
   if (_waiting)
      {
      _main->resumeScan ();
      return;
      }

   QString path;

   /* a folder on a server need not be in the folder tree yet, so is found
      by its path */
   if (!_folders->getSelected(ind, false, &path))
      return;
   if (ind.isValid() || path.isEmpty())
      _main->scanInto(ind);
   else
      _main->scanIntoPath(path);
}


void Pscan::cancel_clicked()
{
   _main->stopScan (true);
}


void Pscan::on_stop_clicked()
{
   _main->stopScan (false);
}


void Pscan::warning (const QString &warning)
{
    progressStr->setText (warning);
}


void Pscan::progress (const char *str)
{
    progressStr->setText (str);
    progressBar->setEnabled (false);
    progressBar->setMaximum(100);
    progressBar->setValue(0);
}



void Pscan::progress (int percent)
{
    progressBar->setEnabled (true);
    progressBar->setValue(percent);
}


QString Pscan::getStackName (void)
{
    return stackName->text ().trimmed ();
}


QString Pscan::getPageName (void)
{
    return pageName->text ().trimmed ();
}


/* The scanner's list of sizes changes as the page size changes and
   holds the long size whether or not it is offered here, so a row of
   ours is found in it by name */
void Pscan::size_activated( int id)
{
   QString name = pageSize->itemText (id);
   QString other;

   for (int i = 0; !(other = _ctl->sizeName (i)).isEmpty (); i++)
      if (other == name)
         {
         _ctl->setSize (i);
         break;
         }
   if (_do_preset_check)
      presetCheck();
}


/* A sheet longer than any paper size, such as a till receipt, needs a
   window as long as the scanner takes. That is only of use while the
   scanner ends each page at the foot of the sheet: otherwise every page
   would be the whole length of the window, most of it the scanner's own
   backing. So offer it only when it is of use, and put the usual size
   back if it was chosen when it stops being so.

   It is of use however the sheets are fed: a long sheet fed sideways,
   such as a banner printed along its length, goes through lengthways
   all the same, and it is the size of the window, not of the page, so
   it is not turned round

   \param cutting   true if the scanner is ending each page at the foot
                    of the sheet */
void Pscan::updateLongSize (bool cutting)
{
   int id = _ctl->sizeLong ();
   bool offer = cutting && id != -1;
   int row = _long_name.isEmpty () ? -1 : pageSize->findText (_long_name);

   if (offer && row == -1)
      {
      _long_name = _ctl->sizeName (id);
      pageSize->addItem (_long_name);
      }
   else if (!offer && row != -1)
      {
      bool chosen = pageSize->currentIndex () == row;

      pageSize->removeItem (row);
      if (chosen)
         selectSize (_default_papersize_id);
      }
}


void Pscan::setSizes( PaperSizes *sizes )
{
   _real.setSizes (sizes);
   loadSizes ();
}


/* Fill the size list from the sizes the scanner offers, choosing the
   usual one for where we are */
void Pscan::loadSizes (void)
{
   QString name;
   int i = 0;

   pageSize->clear ();
   _long_name.clear ();
   _papersize_a4 = _ctl->sizeA4();
   _papersize_letter = _ctl->sizeLetter();
   _papersize_legal = _ctl->sizeLegal();
   _default_papersize_id = _papersize_a4;

   QProcess paperconf;
   paperconf.start("paperconf", QStringList());
   if (paperconf.waitForStarted())
   {
      if (paperconf.waitForFinished())
      {
          QString size = QString(paperconf.readAll()).trimmed();

          // We should really look this up by name.
          if (size == "letter")
              _default_papersize_id = _papersize_letter;
          else
              _default_papersize_id = _papersize_a4;
      }
   }

   // the long size is added by updateLongSize(), when it is of use
   int long_id = _ctl->sizeLong ();

   do
   {
      name = _ctl->sizeName (i);
      if (!name.isEmpty() && i != long_id)
         pageSize->addItem (name);
      i++;
   } while (!name.isEmpty());
   if (_default_papersize_id != -1)
      pageSize->setCurrentIndex (_default_papersize_id);
   updateAutoSize ();
}


void Pscan::setScanDialog( ScannerOptions *dialog )
{
   _real.setDialog (dialog);
   updateDeskew ();
   updateAutoSize ();

   // which is what the scanner is set through, and so the time to do so
   if (_pending >= 0)
      refresh ();
}


void Pscan::progressSize( const char *str )
{
    sizeStr->setText (str);
}


void Pscan::progressRate( const QString &str )
{
    rateStr->setText (str);
}


void Pscan::setupBright()
{
    int exp, min, max;

    /* This shows what the scanner has, so must not set it. One slider is
       the threshold in mono and the brightness otherwise, whose ranges
       differ: the new range holds the old value to it, and the slider
       then says the value has changed, which would set the scanner to
       the end of the range, a page of white */
    QSignalBlocker hold_bright(bright);
    QSignalBlocker hold_contrast(contrast);

    if (_ctl->present() && _ctl->format () == QScanner::mono)
    {
        bright->setTitle ("Exposure");
        contrast->setEnabled (false);
        // the range first, else the value is held to the one before
        if (_ctl->exposureRange (&min, &max))
           bright->setRange (min, max);
        exp = _ctl->exposure ();
        if (exp != -1)
           bright->setValue (exp);
    }
    else
    {
        bright->setTitle ("Brightness");
        contrast->setTitle ("Contrast");
        contrast->setEnabled (true);

        if (_ctl->present())
        {
            if (_ctl->brightnessRange (&min, &max))
               bright->setRange (min, max);
            if (_ctl->contrastRange (&min, &max))
               contrast->setRange (min, max);
            exp = _ctl->brightness ();
            if (exp != -1)
               bright->setValue (exp);
            exp = _ctl->contrast ();
            if (exp != -1)
               contrast->setValue (exp);
        }
    }
}




void Pscan::info( const char * str )
{
    infoStr->setText (str);
}



void Pscan::options_clicked()
{
   _main->options ();
}


void Pscan::on_config_clicked()
{
   _ctl->showOptions ();
}


void Pscan::checkEnabled (bool scanning, bool waiting, bool stuck)
   {
   /* a scan waiting for the user to clear the scanner is offered Scan
      as well, since there it means carry on rather than start again.
      A scan left waiting for a scanner which stopped answering still has
      it, so there is nothing to scan with until it answers */
   _waiting = waiting;
   scan->setEnabled ((!scanning || waiting) && !stuck);
   cancel->setEnabled (scanning);
   stop->setEnabled (scanning);
   source->setEnabled (!scanning && !stuck);
   reset->setEnabled (!scanning && !stuck);
   }

void Pscan::reapplyCurrentPreset()
{
   int item = preset->currentIndex();
   if (item >= 0 && item < (int)_presets.size())
      presetSelect(item);
}


void Pscan::presetSelect(int item)
{
   Preset pre = _presets[item];

   /* with no scanner, or none yet to be set, only the panel can be set:
      keep the preset to give to the scanner when it can be, as on a
      first run */
   _pending = _ctl->settable() ? -1 : item;
   _do_preset_check = false;

   /* the scanner's other settings first, if the preset kept them, so that
      its own settings go on top of them */
   if (!pre._options.isEmpty() && pre._device == _ctl->deviceName())
      _ctl->setSettings(pre._options);

   duplex->setChecked(pre._duplex);
   _ctl->setDuplex (pre._duplex);

   if (pre._dpi == 200 || pre._dpi == 300 || pre._dpi == 400)
      res->setCurrentIndex (pre._dpi / 100 - 2);
   else
      res->setCurrentIndex(3);
   _ctl->setDpi (pre._dpi);

   QAbstractButton *b = pre._auto ? autoMode : format->button(pre._format);
   if (b)
      b->setChecked(true);
   if (xmlConfig)
      xmlConfig->setBoolValue ("SCAN_AUTO_COLOUR", pre._auto);
   _ctl->setFormat (pre._format,
                              xmlConfig->boolValue ("SCAN_USE_JPEG"));

   setupBright ();
   pre = presetResolve(pre);

   /* The rest, as though clicked, in the
      order they depend on each other: the feed and whether the scanner
      cuts the page decide which sizes are offered, Long among them */
   if (pre._feed != Preset::Any && pre._feed < sideways->count()) {
      sideways->setCurrentIndex(pre._feed);
      sideways_activated(pre._feed);
   }
   if (pre._autosize != Preset::Any && _ctl->hasAutoSize()) {
      autosize->setChecked(pre._autosize);
      autosize_clicked();
   }
   if (pre._deskew != Preset::Any && _ctl->hasDeskewCrop()) {
      deskew->setChecked(pre._deskew);
      deskew_clicked();
   }
   int row = pre._size.isEmpty() ? -1 : pageSize->findText(pre._size);
   if (row != -1) {
      pageSize->setCurrentIndex(row);
      size_activated(row);
   }
   if (pre._bright != Preset::Any) {
      bright->setValue(pre._bright);
      brightChanged(pre._bright);
   }
   if (pre._contrast != Preset::Any && contrast->isEnabled()) {
      contrast->setValue(pre._contrast);
      contrastChanged(pre._contrast);
   }

   _chosen = item;
   _do_preset_check = true;
   presetCheck();
}

void Pscan::on_preset_activated( int item )
{
   bool menu = item >= (int)_presets.size();

   if (!menu)
      presetSelect(item);
   else if (item == (int)_presets.size() + Preset::add)
      presetAddUser();
   else if (item == (int)_presets.size() + Preset::update)
      presetUpdateUser();
   else if (item == (int)_presets.size() + Preset::rename)
      presetRenameUser();
   else if (item == (int)_presets.size() + Preset::delete_it)
      presetDeleteUser();

   // show the preset rather than the menu item, whatever became of it
   if (menu)
      presetCheck();
}

void Pscan::presetSetEnabled(enum Preset::preset_item_t index, bool enabled)
{
   QStandardItemModel *model =
         qobject_cast<QStandardItemModel *>(preset->model());
   Q_ASSERT(model != nullptr);

   QStandardItem *item = model->item(_presets.size() + index);
   item->setFlags(enabled ? item->flags() | Qt::ItemIsEnabled :
                            item->flags() & ~Qt::ItemIsEnabled);
}

Preset Pscan::presetCreate(QString name, bool keep)
{
   int dpix = _ctl->xDpi ();
   int dpiy = _ctl->yDpi ();

   QScanner::format_t format = _ctl->format();
   Preset preset(name, format, dpix, _ctl->duplex(),
                 format == QScanner::colour && xmlConfig
                    && xmlConfig->boolValue ("SCAN_AUTO_COLOUR"));

   /* and the rest of what the panel shows, leaving out what the scanner
      does not have */
   preset._size = pageSize->currentText();
   preset._feed = sideways->currentIndex();
   if (_ctl->hasAutoSize())
      preset._autosize = autosize->isChecked();
   if (_ctl->hasDeskewCrop())
      preset._deskew = deskew->isChecked();
   preset._bright = bright->value();
   if (contrast->isEnabled())
      preset._contrast = contrast->value();

   preset._valid = !dpiy || dpix == dpiy;
   if (keep) {
      preset._device = _ctl->deviceName();
      preset._options = _ctl->settings();
   }

   return preset;
}

int Pscan::presetLocate()
{
   if (!_ctl->present())
      return -1;

   Preset to_find = presetCreate("");

   // where two are the same, keep to the one chosen
   if (_chosen >= 0 && _chosen < (int)_presets.size()
       && presetResolve(_presets[_chosen]).matches(to_find))
      return _chosen;

   for (uint i = 0; i < _presets.size(); i++) {
      if (presetResolve(_presets[i]).matches(to_find))
         return i;
   }

   return -1;
}


/* A preset without one of the settings, as the standard ones are and those
   saved before they were kept, means the usual one: the usual paper size,
   fed upright, without auto-size or straightening, and the brightness and
   contrast in the middle of the scanner's range. Those are only known
   from the scanner, so a setting stays Any while they are not. The middle
   is rounded up, so that for an exposure from 0 to 255 it is 128, which
   is what a Fujitsu scanner starts at */
Preset Pscan::presetResolve(const Preset &pre)
{
   Preset res = pre;
   int min, max;

   if (res._size.isEmpty())
      res._size = _ctl->sizeName(_default_papersize_id);
   if (res._feed == Preset::Any)
      res._feed = 0;
   if (res._autosize == Preset::Any && _ctl->hasAutoSize())
      res._autosize = 0;
   if (res._deskew == Preset::Any && _ctl->hasDeskewCrop())
      res._deskew = 0;
   if (_ctl->present()) {
      bool mono = res._format == QScanner::mono;

      if (res._bright == Preset::Any
          && (mono ? _ctl->exposureRange(&min, &max)
                   : _ctl->brightnessRange(&min, &max)))
         res._bright = (min + max + 1) / 2;
      if (res._contrast == Preset::Any && !mono
          && _ctl->contrastRange(&min, &max))
         res._contrast = (min + max + 1) / 2;
   }

   return res;
}

void Pscan::presetCheck()
{
   int item = presetLocate();

   // with no scanner yet, the panel is the preset waiting for one
   if (item < 0 && _pending >= 0 && _pending < (int)_presets.size())
      item = _pending;

   if (item >= 0)
      _chosen = item;
   preset->setCurrentIndex(item >= 0 ? item : _presets.size() + Preset::custom);
   presetMenuUpdate();
}


/* Update, Rename and Delete act on the preset last chosen, which is still
   the one to update once the settings are changed from it */
void Pscan::presetMenuUpdate()
{
   bool have = _chosen >= 0 && _chosen < (int)_presets.size();

   preset->setItemText(_presets.size() + Preset::update, have
         ? QString("Update '%1'").arg(_presets[_chosen]._name)
         : QString("Update preset"));
   presetSetEnabled(Preset::update, have);
   presetSetEnabled(Preset::rename, have);
   presetSetEnabled(Preset::delete_it, have);
}


void Pscan::presetUpdateUser()
{
   if (!_ctl->present() || _chosen < 0 || _chosen >= (int)_presets.size())
      return;

   // kept up to date with all of the scanner's settings, if it keeps them
   Preset now = presetCreate(_presets[_chosen]._name,
                             !_presets[_chosen]._options.isEmpty());

   if (!now._valid) {
      QMessageBox msg;
      msg.setText("A preset cannot have different horizontal and vertical "
                  "resolutions");
      msg.exec();
      presetCheck();
      return;
   }
   _presets[_chosen] = now;
   presetTip(_chosen);
   saveSettings();
   presetCheck();
}


void Pscan::presetRenameUser()
{
   if (_chosen < 0 || _chosen >= (int)_presets.size())
      return;

   bool ok;
   QString name = QInputDialog::getText(this, "Rename preset", "Name:",
                                        QLineEdit::Normal,
                                        _presets[_chosen]._name, &ok);
   if (ok && !name.trimmed().isEmpty())
      presetRename(_chosen, name.trimmed());
   presetCheck();
}


void Pscan::presetRename(int item, const QString &name)
{
   _presets[item]._name = name;
   preset->setItemText(item, name);
   saveSettings();
   presetMenuUpdate();
}

void Pscan::presetAddUser()
{
   if (!_ctl->present())
      return;

   Presetadd add;

   uint next_id = _presets.size();
   QString msg;
   if (next_id < 5)
      msg = QString("Press Ctrl-%1 to activate your new preset").arg(next_id + 1);
   else
      msg = "Shortcuts Ctrl-1 to Ctrl-5 are in use already";
   add.msg->setText(msg);
   if (!add.exec())
      return;

   QString error = presetAddNamed(add.name->text(), add.keep->isChecked());

   if (!error.isEmpty()) {
      QMessageBox msg;
      msg.setText(error);
      msg.exec();
   }
}


QString Pscan::presetAddNamed(const QString &name, bool keep)
{
   if (!_ctl->present())
      return "There is no scanner to take the settings from";
   if (name.isEmpty())
      return "The name cannot be empty";

   int existing = keep ? -1 : presetLocate();

   if (existing != -1)
      return QString("An existing preset has the same settings (%1)")
            .arg(_presets[existing]._name);

   Preset to_create = presetCreate(name, keep);

   preset->insertItem(_presets.size(), to_create._name);
   _chosen = _presets.size();
   _presets.push_back(to_create);
   presetTip(_chosen);
   saveSettings();
   presetCheck();

   return QString();
}

void Pscan::presetDeleteUser()
{
   int item;

   // the preset last chosen, which the settings may have been changed from
   item = _chosen;
   if (item < 0 || item >= (int)_presets.size())
      return;

   QMessageBox msg;
   msg.setStandardButtons(QMessageBox::Ok | QMessageBox::Cancel);
   msg.setText(QString("Delete preset %1?").arg(_presets[item]._name));
   if (msg.exec() == QMessageBox::Ok)
      presetDelete(item);
}


void Pscan::presetDelete(int item)
{
   _presets.erase(_presets.begin() + item);
   preset->removeItem(item);
   _chosen = -1;
   presetCheck();
   saveSettings();
}

void Pscan::presetShortcut(uint item)
{
   // subtract one, since the presets are numbered from 1
   item--;
   if (item >= _presets.size())
      return;

   presetSelect(item);
   preset->setCurrentIndex(item);
}

void Pscan::presetShortcut1()
{
   presetShortcut(1);
}

void Pscan::presetShortcut2()
{
   presetShortcut(2);
}

void Pscan::presetShortcut3()
{
   presetShortcut(3);
}

void Pscan::presetShortcut4()
{
   presetShortcut(4);
}

void Pscan::presetShortcut5()
{
   presetShortcut(5);
}

void Pscan::selectSize(int id)
{
   if (id == -1)
      return;

   // Capture the name before setSize(), which changes the scanner's list
   // of sizes and may shift the numbers out from under us
   QString name = _ctl->sizeName(id);
   _ctl->setSize(id);

   // Mirror the choice in our own combo by name, since its index does not
   // line up with the scanner's list
   int row = pageSize->findText(name);
   if (row != -1)
      pageSize->setCurrentIndex(row);
}

void Pscan::selectA4()
{
   selectSize(_ctl->sizeA4());
}

void Pscan::toggleLetter()
{
   // Fetch the current indices rather than the values cached when the
   // sizes were loaded: applying a size changes the scanner's list, so
   // the cached indices go stale after the first toggle and a later toggle
   // would otherwise send the wrong size to the scanner
   int letter = _ctl->sizeLetter();
   int legal = _ctl->sizeLegal();
   if (letter == -1 || legal == -1)
      return;

   // Decide the target from what the user currently sees, comparing by name
   bool on_legal = pageSize->currentText() == _ctl->sizeName(legal);
   selectSize(on_legal ? letter : legal);
}

Presetadd::Presetadd(QWidget* parent, Qt::WindowFlags fl)
   : QDialog(parent, fl)
{
   setupUi (this);
}

Presetadd::~Presetadd()
{
}

void Pscan::showEvent(QShowEvent *event)
{
   QDialog::showEvent(event);
   showFileType();
   emit shown(true);
}


void Pscan::showFileType (void)
{
   fileType->setCurrentIndex (ScanFormat::pdf () ? 0 : 1);
}


void Pscan::hideEvent(QHideEvent *event)
{
   QDialog::hideEvent(event);
   emit shown(false);
}


void Pscan::focusFind()
{
   activateWindow();
   folderName->setFocus(Qt::ShortcutFocusReason);
   folderName->setSelection(0, folderName->text().size());
}
