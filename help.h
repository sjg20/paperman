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

#include <functional>

#include <QString>
#include <QUrl>

class QDialogButtonBox;
class QPushButton;
class QWidget;

/** Opens the user guide, which is on the web, at the part which describes
    what the user is looking at

    A topic is a page of the guide, named as its file is in doc/ without the
    .rst, and optionally a section of it, named as Sphinx names the
    section's anchor: its title in lower case, with a hyphen for each run of
    anything other than letters and digits */
namespace Help
   {
   /** a page of the guide and a section of it, which may be empty to mean
       the top of the page */
   struct Topic
      {
      QString page;
      QString section;
      };

   /** the parts of the guide which Paperman opens. Each is in topics() in
       help.cpp, and a test checks that the guide has them all */
   enum Id
      {
      Guide,            //!< the start of the guide
      Keys,             //!< keyboard shortcuts
      Troubleshooting,
      Viewer,           //!< Paperman Viewer
      OptionsScan,      //!< the tabs of the Options dialog, in order
      OptionsLook,
      OptionsFiles,
      OptionsUpdates,
      OptionsAssistant,
      ChooseScanner,
      ScannerOptions,
      Names,            //!< suggested names
      Folders,          //!< suggested folders
      Split,            //!< splitting a pile into documents
      Ask,              //!< asking a question about the papers
      Background,       //!< work which takes a while
      Activity,         //!< what has been done
      Crash,            //!< when Paperman crashes
      Login,            //!< logging in to a server
      StackNames,       //!< how new stacks are named
      Mail,             //!< finding papers in Gmail

      Count
      };

   /** the topic for an Id */
   Topic topic (Id id);

   /** the address of the guide's start, which the others are under */
   QUrl base ();

   /** the address of a topic in the guide */
   QUrl url (const Topic &topic);

   /** shows a topic in the web browser, returning false if it could not */
   bool show (const Topic &topic);

   /** the anchor Sphinx gives a section with the given title */
   QString anchor (const QString &title);

   /** adds a Help button to a dialog's button box, which shows the topic
       given by @p topic, asked for each time so that it can follow what the
       dialog shows. F1 does the same anywhere in the dialog

       @return the button */
   QPushButton *addButton (QDialogButtonBox *box,
                           std::function<Topic ()> topic);

   /** as above, for a part of the guide which does not change */
   QPushButton *addButton (QDialogButtonBox *box, Id id);

   /** shows a part of the guide in the web browser */
   bool show (Id id);

   /** makes a Help button for a dialog without a button box, to be put
       where the dialog's buttons are. F1 anywhere in @p dialog does the
       same as pressing it

       @return the button */
   QPushButton *makeButton (QWidget *dialog, Id id);

   /** makes F1 anywhere in @p widget show the topic */
   void addShortcut (QWidget *widget, std::function<Topic ()> topic);
   }
