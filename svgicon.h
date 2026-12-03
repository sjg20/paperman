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
*/

#ifndef SVGICON_H
#define SVGICON_H

#include <QIcon>
#include <QPixmap>
#include <QString>

/* These need only Qt GUI and Qt SVG, not Qt Widgets, so that a program
   which leaves out the parts of Paperman which reach into its main window
   can still have its icons */

/** One of Paperman's icons, from images/icons, drawn in the theme's text
 *  colour as it is shown, so that it suits the theme, light or dark
 *
 * @param name   the icon's name, its file name without .svg */
QIcon utilIcon (const QString &name);

/** One of Paperman's icons as a pixmap, drawn in the theme's colours as
 *  they are now
 *
 * @param name   the icon's name
 * @param size   its width and height, in pixels */
QPixmap utilIconPixmap (const QString &name, int size);

#endif
