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

#include "sliderbox.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>


SliderBox::SliderBox (QWidget *parent)
      : QWidget (parent)
   {
   QHBoxLayout *row = new QHBoxLayout (this);

   row->setSpacing (5);
   _title = new QLabel (this);
   _slider = new QSlider (Qt::Horizontal, this);
   _slider->setObjectName ("slider");
   _box = new QSpinBox (this);
   _box->setObjectName ("box");
   _title->setBuddy (_box);
   row->addWidget (_title);
   row->addWidget (_slider, 1);
   row->addWidget (_box);

   // dragging only shows the number; letting go sets it
   _slider->setTracking (false);
   connect (_slider, &QSlider::sliderMoved, this,
            [this] (int value) { follow (_slider, value); });
   connect (_slider, &QSlider::valueChanged, this, [this] (int value)
      {
      follow (_slider, value);
      emit valueChanged (value);
      });
   connect (_box, QOverload<int>::of (&QSpinBox::valueChanged), this,
            [this] (int value)
      {
      follow (_box, value);
      emit valueChanged (value);
      });
   }


void SliderBox::follow (QWidget *from, int value)
   {
   if (from == _slider)
      {
      const QSignalBlocker quiet (_box);

      _box->setValue (value);
      }
   else
      {
      const QSignalBlocker quiet (_slider);

      _slider->setValue (value);
      }
   }


void SliderBox::setTitle (const QString &title)
   {
   _title->setText (title);
   }


void SliderBox::setRange (int min, int max)
   {
   _slider->setRange (min, max);
   _slider->setPageStep (qMax (1, (max - min) / 10));
   _box->setRange (min, max);
   }


int SliderBox::value () const
   {
   return _box->value ();
   }


void SliderBox::setValue (int value)
   {
   _box->setValue (value);
   }

