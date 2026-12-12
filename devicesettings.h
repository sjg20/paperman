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


#pragma once

#include <QMap>
#include <QString>

class QScanner;

/** The settings kept for each scanner, in devicesettings.xml in the
    program's settings directory

    Each scanner, by vendor and model, has its settings kept under a name.
    The settings in use when the program last closed are kept as "Last
    settings", and given back to the scanner when it is next opened. The
    file keeps the form it has always had, so settings saved by an older
    Paperman are read as before */
namespace DeviceSettings {

//! the name the settings in use at the last close are kept under
extern const char *const last;

//! where the settings are kept
QString path();

/** keep a scanner's settings under a name, in place of any it has kept
    under that name already

    \param scanner   the scanner, which must be open
    \param name      what to keep them under
    \returns true if they were written */
bool save(QScanner *scanner, const QString &name);

/** the settings kept for a scanner under a name

    \param device    the scanner's vendor and model, run together, as
                     QScanner::deviceSettingsName() gives them
    \param name      what they were kept under
    \returns each setting's value by the setting's name, or nothing if
             none are kept */
QMap<QString, QString> load(const QString &device, const QString &name);

}  // namespace DeviceSettings
