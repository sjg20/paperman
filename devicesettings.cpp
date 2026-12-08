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


#include <QDomDocument>
#include <QFile>
#include <QTextStream>

#include "devicesettings.h"
#include "qscanner.h"
#include "qxmlconfig.h"

namespace {

const char *const docType = "maxview_device_settings";
const char *const version = "1";

// an empty settings file, with the root element the rest goes in
QDomDocument emptyDoc()
{
   QDomDocument doc(docType);
   QDomElement root = doc.createElement(docType);

   root.setAttribute("version", version);
   doc.appendChild(root);
   return doc;
}

/* A vector, such as a gamma table, is kept in a file of its own beside
   the settings, so it goes when the settings it belongs to go */
void removeVectors(const QDomElement &device)
{
   QDomNodeList opts = device.elementsByTagName("sane_option");

   for (int i = 0; i < opts.count(); i++)
   {
      QString val = opts.item(i).toElement().attribute("value");

      if (val.endsWith(".vec"))
         QFile::remove(val);
   }
}

}  // namespace

namespace DeviceSettings {

const char *const last = "Last settings";

QString path()
{
   return xmlConfig->absConfDirPath() + "devicesettings.xml";
}

bool save(QScanner *scanner, const QString &name)
{
   QDomDocument doc(docType);
   QFile f(path());

   /* start afresh if there is no file yet, or it cannot be read, but
      leave alone a file which is something else than ours */
   if (!f.open(QIODevice::ReadOnly) || !doc.setContent(&f))
      doc = emptyDoc();
   else if (doc.doctype().name() != docType)
      return false;
   f.close();

   QDomElement root = doc.documentElement();
   QDomNodeList devices = root.elementsByTagName("sane_device");
   QString device = scanner->deviceSettingsName();

   for (int i = 0; i < devices.count(); i++)
   {
      QDomElement ele = devices.item(i).toElement();

      if (ele.attribute("name") == device && ele.attribute("username") == name)
      {
         removeVectors(ele);
         root.removeChild(ele);
         break;
      }
   }

   QDomElement ele = doc.createElement("sane_device");

   ele.setAttribute("name", device);
   ele.setAttribute("username", name);
   scanner->settingsDomElement(doc, ele);
   root.appendChild(ele);

   if (!f.open(QIODevice::WriteOnly))
      return false;

   QTextStream ts(&f);

   doc.save(ts, 0);
   return f.error() == QFile::NoError;
}

QMap<QString, QString> load(const QString &device, const QString &name)
{
   QMap<QString, QString> opts;
   QDomDocument doc;
   QFile f(path());

   if (!f.open(QIODevice::ReadOnly) || !doc.setContent(&f)
       || doc.documentElement().tagName() != docType)
      return opts;

   QDomNodeList devices = doc.documentElement().elementsByTagName(
      "sane_device");

   for (int i = 0; i < devices.count(); i++)
   {
      QDomElement ele = devices.item(i).toElement();

      if (ele.attribute("name") != device || ele.attribute("username") != name)
         continue;

      QDomNodeList list = ele.elementsByTagName("sane_option");

      for (int j = 0; j < list.count(); j++)
      {
         QDomElement opt = list.item(j).toElement();

         opts.insert(opt.attribute("name"), opt.attribute("value"));
      }
      break;
   }
   return opts;
}

}  // namespace DeviceSettings
