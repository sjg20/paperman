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

#include <QByteArray>
#include <QString>
#include <QStringList>

/** Writes a report when the program crashes, so that the user can be
    offered the chance to send it the next time the program starts.

    The report is a short text file: the program and its version, the
    system, what went wrong and where, as a list of places each given as
    a module and an offset into it, and the last few warnings the program
    gave. It holds no part of any document, though a warning may name a
    file. On Windows a minidump is written beside it, which holds the
    stacks of every thread, so it may hold parts of whatever was open.

    Each place in the report is turned into a function and a line by
    scripts/crash-read.py, given the program built with its debug
    information.

    The reports are kept in defaultDir() until they are dealt with, when
    they are kept as done, a few at most */
class CrashReport
   {
public:
   /** catch crashes from now on, writing a report for each

      The directory and everything the report says about the program and
      system are worked out here, so that as little as possible is done
      once the program has crashed.

      If PAPERMAN_CRASH_TEST is set, crash at once, as crashNow() does

      \param program  the program's name, as the report gives it
      \param dir      where to write reports, or empty for defaultDir() */
   static void install (const char *program, const QString &dir = QString ());

   /** where the reports are kept: PAPERMAN_CRASH_DIR if that is set,
       otherwise 'paperman/crashes' in the user's data directory, which
       Paperman and Paperman Viewer share */
   static QString defaultDir ();

   /** the reports in a directory which have not been dealt with

      \returns their paths, the newest first */
   static QStringList pending (const QString &dir);

   /** the minidump written with a report

      \returns its path, or an empty string if there is none */
   static QString dumpFor (const QString &report);

   /** note that a report has been dealt with, whether sent or not, so
       that it is not offered again. It is kept with its dump, beside the
       few most recent others, for anyone looking into a crash by hand */
   static void done (const QString &report);

   /** crash on purpose, to try out the reports

      \param how  "abort" to abort, "throw" to throw an exception which
                  nothing catches, "thread" to crash in another thread,
                  anything else to read from a bad address */
   static void crashNow (const QByteArray &how);
   };
