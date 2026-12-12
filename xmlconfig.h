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

#include <QMap>
#include <QString>

class XmlConfig;

//! the settings which Paperman keeps in its own file, or null before any
extern XmlConfig *xmlConfig;

/** Settings kept as keys and values in an XML file, in this form:

      <!DOCTYPE QXmlConfig>
      <QXmlConfig version="0.3" creator="MaxView">
       <config_item key="SCAN_SINGLE" value="0"/>
      </QXmlConfig>

    Values are kept as text: a flag is "true" or "false" and a number is in
    decimal. Asking for a key which is not set gives the default asked for,
    which is then kept as the key's value, so it is written to the file.

    Only one may exist at a time: it puts itself in xmlConfig, and takes
    itself out again when deleted */
class XmlConfig
   {
public:
   XmlConfig ();
   ~XmlConfig ();

   /** Reads the settings from the file, over those already set. If there
       is no file yet, this writes one with the settings there are. A file
       which is not of this form, or from another creator, is ignored */
   void readConfigFile ();

   //! writes the settings to the file, replacing it
   void writeConfigFile ();

   const QString &filepath () const;
   void setFilePath (const QString &path);

   //! sets the creator, which a file must name to be read
   void setCreator (const QString &creator);

   //! sets the version written into the file
   void setVersion (const QString &version);

   //! returns the directory which holds the file, ending in '/'
   QString absConfDirPath () const;

   QString stringValue (const QString &key, const QString &def = QString ());
   void setStringValue (const QString &key, const QString &value);

   bool boolValue (const QString &key, bool def = false);
   void setBoolValue (const QString &key, bool value);

   //! gives 0 for a value which is not a number
   int intValue (const QString &key, int def = 0);
   void setIntValue (const QString &key, int value);

private:
   //! returns the value of @p key, first setting it to @p def if unset
   QString value (const QString &key, const QString &def);

   QString _path;
   QString _creator;
   QString _version;
   QMap<QString, QString> _values;
   };
