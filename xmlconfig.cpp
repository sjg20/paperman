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

#include <QDebug>
#include <QDomDocument>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>

#include "xmlconfig.h"

XmlConfig *xmlConfig;

//! the name of the document type, which is also the root element's
static const char *const doc_type = "QXmlConfig";

XmlConfig::XmlConfig ()
{
   if (xmlConfig)
      qWarning () << "XmlConfig: there is one already";
   xmlConfig = this;
}

XmlConfig::~XmlConfig ()
{
   if (xmlConfig == this)
      xmlConfig = nullptr;
}

void XmlConfig::readConfigFile ()
{
   QFile file (_path);

   if (!file.exists ())
      {
      writeConfigFile ();
      return;
      }
   if (!file.open (QIODevice::ReadOnly))
      return;

   QDomDocument doc;

   if (!doc.setContent (&file) || doc.doctype ().name () != doc_type)
      return;

   QDomElement root = doc.documentElement ();

   if (root.attribute ("creator") != _creator)
      return;
   for (QDomElement item = root.firstChildElement ("config_item");
        !item.isNull (); item = item.nextSiblingElement ("config_item"))
      if (item.hasAttribute ("key") && item.hasAttribute ("value"))
         _values[item.attribute ("key")] = item.attribute ("value");
}

void XmlConfig::writeConfigFile ()
{
   QDomDocument doc (doc_type);
   QDomElement root = doc.createElement (doc_type);

   root.setAttribute ("version", _version);
   root.setAttribute ("creator", _creator);
   for (auto it = _values.cbegin (); it != _values.cend (); ++it)
      {
      QDomElement item = doc.createElement ("config_item");

      item.setAttribute ("key", it.key ());
      item.setAttribute ("value", it.value ());
      root.appendChild (item);
      }
   doc.appendChild (root);

   QFile file (_path);

   if (!file.open (QIODevice::WriteOnly | QIODevice::Truncate))
      return;

   QTextStream out (&file);

   doc.save (out, 0);
}

const QString &XmlConfig::filepath () const
{
   return _path;
}

void XmlConfig::setFilePath (const QString &path)
{
   _path = path;
}

void XmlConfig::setCreator (const QString &creator)
{
   _creator = creator;
}

void XmlConfig::setVersion (const QString &version)
{
   _version = version;
}

QString XmlConfig::absConfDirPath () const
{
   QString dir = QFileInfo (_path).absolutePath ();

   if (!dir.endsWith ('/'))
      dir += '/';
   return dir;
}

QString XmlConfig::value (const QString &key, const QString &def)
{
   auto it = _values.find (key);

   if (it == _values.end ())
      it = _values.insert (key, def);
   return *it;
}

QString XmlConfig::stringValue (const QString &key, const QString &def)
{
   return value (key, def);
}

void XmlConfig::setStringValue (const QString &key, const QString &value)
{
   _values[key] = value;
}

bool XmlConfig::boolValue (const QString &key, bool def)
{
   return value (key, def ? "true" : "false") == "true";
}

void XmlConfig::setBoolValue (const QString &key, bool value)
{
   _values[key] = value ? "true" : "false";
}

int XmlConfig::intValue (const QString &key, int def)
{
   return value (key, QString::number (def)).toInt ();
}

void XmlConfig::setIntValue (const QString &key, int value)
{
   _values[key] = QString::number (value);
}
