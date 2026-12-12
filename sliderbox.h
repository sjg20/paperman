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

#include <QWidget>

class QLabel;
class QSlider;
class QSpinBox;

/** A setting chosen from a range of whole numbers: a title, a slider to
    drag and a box in which to type the number, kept in step

    valueChanged() is emitted when the number is typed, when the slider is
    let go or moved by a key or click, and when setValue() changes it, but
    not while the slider is being dragged, so that a change which is slow
    to take effect is made once */
class SliderBox : public QWidget
   {
   Q_OBJECT

public:
   explicit SliderBox (QWidget *parent = nullptr);

   void setTitle (const QString &title);
   void setRange (int min, int max);

   int value () const;
   void setValue (int value);

signals:
   void valueChanged (int value);

private:
   //! puts @p value in the other of the two, without it telling anyone
   void follow (QWidget *from, int value);

   QLabel *_title;
   QSlider *_slider;
   QSpinBox *_box;
   };
