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

#include "help.h"

#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QKeySequence>
#include <QPushButton>
#include <QShortcut>


Help::Topic Help::topic (Id id)
   {
   // in the order of Help::Id
   static const Topic topics[Count] = {
      {"", ""},
      {"keys", ""},
      {"troubleshooting", ""},
      {"viewer", ""},
      {"options", "scan"},
      {"options", "look"},
      {"options", "files"},
      {"options", "updates-and-reports"},
      {"options", "assistant"},
      {"scanning", "scanners-on-each-platform"},
      {"scanning", "the-scan-panel"},
      {"filing", "suggesting-a-name"},
      {"filing", "suggesting-a-folder"},
      {"filing", "splitting-a-pile-into-documents"},
      {"finding", "asking-about-your-papers"},
      {"desktop", "work-which-takes-a-while"},
      {"desktop", "what-has-been-done"},
      {"troubleshooting", "when-paperman-crashes"},
      {"network", "connecting-the-desktop"},
      {"scanning", "naming-new-stacks"},
      {"mail", ""},
   };

   return id >= 0 && id < Count ? topics[id] : Topic ();
   }


bool Help::show (Id id)
   {
   return show (topic (id));
   }


QUrl Help::base ()
   {
   return QUrl ("https://paperman.readthedocs.io/en/latest/");
   }


QUrl Help::url (const Topic &topic)
   {
   QUrl url = base ();

   if (!topic.page.isEmpty ())
      url = url.resolved (QUrl (topic.page + ".html"));
   if (!topic.section.isEmpty ())
      url.setFragment (topic.section);
   return url;
   }


bool Help::show (const Topic &topic)
   {
   return QDesktopServices::openUrl (url (topic));
   }


QString Help::anchor (const QString &title)
   {
   QString out;
   bool gap = false;

   for (const QChar ch : title.toLower ())
      {
      if (ch.isLetterOrNumber ())
         {
         if (gap && !out.isEmpty ())
            out += '-';
         out += ch;
         gap = false;
         }
      else
         gap = true;
      }
   return out;
   }


void Help::addShortcut (QWidget *widget, std::function<Topic ()> topic)
   {
   QShortcut *key = new QShortcut (QKeySequence::HelpContents, widget);

   key->setContext (Qt::WidgetWithChildrenShortcut);
   QObject::connect (key, &QShortcut::activated, widget,
                     [topic] { show (topic ()); });
   }


/** sets up a Help button, and F1 in its window, to show a topic */
static void setUp (QPushButton *button, QWidget *window,
                   std::function<Help::Topic ()> topic)
   {
   button->setObjectName ("help");
   button->setToolTip (QObject::tr ("Open the user guide at this part, "
                                    "in the web browser (F1)"));
   button->setAutoDefault (false);
   QObject::connect (button, &QPushButton::clicked, button,
                     [topic] { Help::show (topic ()); });
   Help::addShortcut (window, topic);
   }


QPushButton *Help::addButton (QDialogButtonBox *box,
                              std::function<Topic ()> topic)
   {
   // the Help role does not close the dialog
   QPushButton *button = box->addButton (QDialogButtonBox::Help);

   setUp (button, box->window (), topic);
   return button;
   }


QPushButton *Help::makeButton (QWidget *dialog, Id id)
   {
   QPushButton *button = new QPushButton (QObject::tr ("&Help"), dialog);

   setUp (button, dialog, [id] { return topic (id); });
   return button;
   }


QPushButton *Help::addButton (QDialogButtonBox *box, Id id)
   {
   return addButton (box, [id] { return topic (id); });
   }
