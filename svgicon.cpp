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

#include <QFile>
#include <QGuiApplication>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPalette>
#include <QSvgRenderer>

#include "svgicon.h"


/* Paperman's icons are SVGs, in images/icons, drawn in 'currentColor' for
   the lines and in fixed colours only where the colour means something,
   as for the page status marks. This draws one with 'currentColor' taken
   from the palette, so that it follows the theme, light or dark, and the
   mode: greyed when disabled, and in the highlight's text colour when
   selected, sharp at any size and screen scale.

   A button asks for its icon every time it is painted, so each pixmap is
   kept once drawn, by its size and colour: an icon is drawn once for each
   size it is shown at and each colour it is shown in, and after that
   showing it costs no more than a bitmap's would */
class SvgIconEngine : public QIconEngine
{
public:
   explicit SvgIconEngine (const QString &path)
      {
      QFile file (path);

      if (file.open (QIODevice::ReadOnly))
         _svg = file.readAll ();
      }

   void paint (QPainter *painter, const QRect &rect, QIcon::Mode mode,
               QIcon::State state) override
      {
      qreal ratio = painter->device ()
            ? painter->device ()->devicePixelRatioF () : 1.0;
      QPixmap pm = pixmap (rect.size () * ratio, mode, state);

      pm.setDevicePixelRatio (ratio);
      painter->drawPixmap (rect, pm);
      }

   QPixmap pixmap (const QSize &size, QIcon::Mode mode,
                   QIcon::State) override
      {
      QColor colour = colourFor (mode);
      QString key = QString ("%1x%2 %3").arg (size.width ())
                       .arg (size.height ()).arg (colour.name ());
      auto it = _drawn.constFind (key);

      if (it != _drawn.constEnd ())
         return *it;

      QByteArray svg = _svg;
      QSvgRenderer renderer (svg.replace ("currentColor",
                                          colour.name ().toLatin1 ()));
      QPixmap pixmap (size);

      pixmap.fill (Qt::transparent);
      QPainter painter (&pixmap);
      renderer.render (&painter, QRectF (QPointF (0, 0), size));
      painter.end ();
      _drawn.insert (key, pixmap);
      return pixmap;
      }

   QIconEngine *clone () const override
      {
      return new SvgIconEngine (*this);
      }

private:
   static QColor colourFor (QIcon::Mode mode)
      {
      QPalette pal = QGuiApplication::palette ();

      if (mode == QIcon::Disabled)
         return pal.color (QPalette::Disabled, QPalette::WindowText);
      if (mode == QIcon::Selected)
         return pal.color (QPalette::HighlightedText);
      return pal.color (QPalette::WindowText);
      }

   QByteArray _svg;
   QHash<QString, QPixmap> _drawn;   // what has been drawn, by size and colour
};


QIcon utilIcon (const QString &name)
{
   return QIcon (new SvgIconEngine (":/images/images/icons/" + name
                                    + ".svg"));
}


QPixmap utilIconPixmap (const QString &name, int size)
{
   return utilIcon (name).pixmap (size, size);
}
