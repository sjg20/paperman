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

#include "scancontrol.h"
#include "qscandialog.h"
#include "previewwidget.h"

QScanControl::QScanControl()
   : _scanner(nullptr), _dialog(nullptr), _preview(nullptr)
{
}

bool QScanControl::present()
{
   return _scanner != nullptr;
}

/* A preset sets the paper size too, and the sizes are in the preview
   which the option dialog makes, so wait for that */
bool QScanControl::settable()
{
   return _scanner && _dialog;
}

/* The option dialog shows the scanner's settings as they were when it
   last looked, so a change made from the panel while it is open has to be
   shown there too */
void QScanControl::refreshDialog()
{
   if (_dialog && _dialog->isVisible())
      _dialog->refresh();
}

QString QScanControl::title()
{
   return _scanner ? _scanner->vendor() + " " + _scanner->model() + ": "
                     + _scanner->name() : QString();
}

int QScanControl::adfType()
{
   return _scanner ? _scanner->adfType() : 0;
}

bool QScanControl::useAdf()
{
   return _scanner && _scanner->useAdf();
}

void QScanControl::setAdf(bool adf)
{
   if (_scanner)
      _scanner->setAdf(adf);
   refreshDialog();
}

bool QScanControl::duplex()
{
   return _scanner && _scanner->duplex();
}

void QScanControl::setDuplex(bool duplex)
{
   if (_scanner)
      _scanner->setDuplex(duplex);
   refreshDialog();
}

int QScanControl::xDpi()
{
   return _scanner ? _scanner->xResolutionDpi() : 0;
}

int QScanControl::yDpi()
{
   return _scanner ? _scanner->yResolutionDpi() : 0;
}

void QScanControl::setDpi(int dpi)
{
   if (_scanner)
      _scanner->setDpi(dpi);
   refreshDialog();
}

QScanner::format_t QScanControl::format()
{
   return _scanner ? _scanner->format() : QScanner::other;
}

void QScanControl::setFormat(QScanner::format_t format, bool jpeg)
{
   if (_scanner)
      _scanner->setFormat(format, jpeg);
   refreshDialog();
}

int QScanControl::exposure()
{
   return _scanner ? _scanner->getExposure() : -1;
}

int QScanControl::brightness()
{
   return _scanner ? _scanner->getBrightness() : -1;
}

int QScanControl::contrast()
{
   return _scanner ? _scanner->getContrast() : -1;
}

bool QScanControl::exposureRange(int *minp, int *maxp)
{
   return _scanner && _scanner->getRangeExposure(minp, maxp);
}

bool QScanControl::brightnessRange(int *minp, int *maxp)
{
   return _scanner && _scanner->getRangeBrightness(minp, maxp);
}

bool QScanControl::contrastRange(int *minp, int *maxp)
{
   return _scanner && _scanner->getRangeContrast(minp, maxp);
}

void QScanControl::setExposure(int value)
{
   if (_scanner)
      _scanner->setExposure(value);
   refreshDialog();
}

void QScanControl::setBrightness(int value)
{
   if (_scanner)
      _scanner->setBrightness(value);
   refreshDialog();
}

void QScanControl::setContrast(int value)
{
   if (_scanner)
      _scanner->setContrast(value);
   refreshDialog();
}

bool QScanControl::hasAutoSize()
{
   return _scanner && _scanner->hasAutoSize();
}

bool QScanControl::autoSize()
{
   return _scanner && _scanner->autoSize();
}

/* the scanner marks the scan-area options inactive, or active again,
   which the dialog keeps track of for the paper sizes, so it looks again
   whether or not it is showing */
void QScanControl::setAutoSize(bool on)
{
   if (_scanner)
      _scanner->setAutoSize(on);
   if (_dialog)
      _dialog->refresh();
}

bool QScanControl::autoSizeTrimsWidth()
{
   return _scanner && _scanner->autoSizeTrimsWidth();
}

bool QScanControl::hasDeskewCrop()
{
   return _scanner && _scanner->hasDeskewCrop();
}

bool QScanControl::deskewCrop()
{
   return _scanner && _scanner->deskewCrop();
}

// as with auto-size, the scanner now decides the scan area
void QScanControl::setDeskewCrop(bool on)
{
   if (_scanner)
      _scanner->setDeskewCrop(on);
   if (_dialog)
      _dialog->refresh();
}

void QScanControl::showOptions()
{
   if (_dialog)
      _dialog->slotShowOptionsWidget();
}

void QScanControl::setPreview(PreviewWidget *preview)
{
   _preview = preview;
}

QString QScanControl::sizeName(int id)
{
   return _preview && id >= 0 ? _preview->getSizeName(id) : QString();
}

void QScanControl::setSize(int id)
{
   if (_preview && id >= 0)
      _preview->setSize(id);
}

int QScanControl::sizeA4()
{
   return _preview ? _preview->getPreDefA4() : -1;
}

int QScanControl::sizeLetter()
{
   return _preview ? _preview->getPreDefLetter() : -1;
}

int QScanControl::sizeLegal()
{
   return _preview ? _preview->getPreDefLegal() : -1;
}

int QScanControl::sizeLong()
{
   return _preview ? _preview->getPreDefLong() : -1;
}
