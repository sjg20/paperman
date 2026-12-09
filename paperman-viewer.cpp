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

/* Paperman Viewer: shows the pages of a stack, a PDF or an image, quickly
   and without the rest of Paperman */

#include <QApplication>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QTimer>

#include "config.h"
#include "crashdialog.h"
#include "crashreport.h"
#include "viewerpages.h"
#include "viewerwindow.h"

int main (int argc, char *argv[])
   {
   QApplication app (argc, argv);

   // write a report if the viewer crashes, as Paperman does
   CrashReport::install ("paperman-viewer");

   QCoreApplication::setOrganizationName ("paperman");
   QCoreApplication::setApplicationName ("paperman-viewer");
   QCoreApplication::setApplicationVersion (CONFIG_version_str);
   QGuiApplication::setApplicationDisplayName ("Paperman Viewer");
   QGuiApplication::setDesktopFileName ("io.github.sjg20.paperman-viewer");

   QCommandLineParser parser;
   QCommandLineOption page_opt ({"p", "page"},
      QCoreApplication::translate ("main", "Show page <n> first"), "n");

   parser.setApplicationDescription (QCoreApplication::translate ("main",
      "Shows the pages of Paperman stacks (.max), PDFs and images"));
   parser.addHelpOption ();
   parser.addVersionOption ();
   parser.addOption (page_opt);
   parser.addPositionalArgument ("files",
      QCoreApplication::translate ("main", "The files to show"),
      "[files...]");
   parser.process (app);

   QStringList files = parser.positionalArguments ();
   int page = parser.value (page_opt).toInt () - 1;

   // the files macOS asks to open, which it sends once this is running
   app.installEventFilter (new Viewerfileopen (&app));

   // a window for each file, or an empty one, which a file macOS sends
   // is then shown in
   if (files.isEmpty ())
      (new Viewerwindow)->show ();
   for (const QString &file : files)
      {
      Viewerwindow *win = Viewerwindow::showFile (QFileInfo (file)
                                                  .absoluteFilePath ());

      if (!win->path ().isEmpty () && page > 0)
         win->pages ()->goToPage (page);
      }

   // offer to send the reports of any crashes since the user was asked
   QTimer::singleShot (0, &app, [] () { CrashDialog::offer (nullptr); });

   return app.exec ();
   }
