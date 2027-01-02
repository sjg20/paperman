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

class QObject;

/** Somewhere to keep secrets, such as the system's own password store */
class SecretStore
   {
public:
   //! how asking for something went
   enum e_result
      {
      R_ok,
      R_refused,     //!< the user, or the system, said no
      R_missing,     //!< there is no such store here
      R_failed,      //!< it went wrong in some other way
      };

   //! called with how it went, the secret if it was asked for, and words
   //! for what went wrong
   typedef std::function<void (e_result result, const QString &value,
                               const QString &error)> Done;

   virtual ~SecretStore () {}

   //! read a secret, giving an empty one if there is none
   virtual void read (const QString &name, Done done) = 0;

   //! keep a secret, in place of any before; an empty one is removed
   virtual void write (const QString &name, const QString &value,
                       Done done) = 0;
   };


/** Keeps secrets which the user gives, such as a key for a service.

    They go in the system's own password store, which is the Keychain on a
    Mac, the Credential Manager on Windows and GNOME Keyring or KWallet on
    Linux. Where there is none, as on a bare Linux system or in a build
    without the QtKeychain library, they go in a file which only the user
    can read.

    The password store may ask the user to unlock it, which can take as
    long as they like, so these report when they are done */
class Secrets
   {
public:
   //! called with the secret, or an empty one and perhaps why not
   typedef std::function<void (const QString &value,
                               const QString &error)> GotValue;

   //! called with why something failed, or an empty string if it did not
   typedef std::function<void (const QString &error)> Done;

   /** read a secret

      \param name     what it is called
      \param context  nothing is called once this has gone
      \param done     called with it. There is no error if none is kept */
   static void read (const QString &name, QObject *context, GotValue done);

   /** keep a secret, in place of any kept before

      \param name     what it is called
      \param value    the secret, or an empty string to keep none
      \param context  nothing is called once this has gone
      \param done     called when it is kept, or cannot be */
   static void write (const QString &name, const QString &value,
                      QObject *context, Done done);

   //! whether a secret is in the file, rather than the password store
   static bool inFile (const QString &name);

   //! the file used where there is no password store
   static QString filePath ();

   /** use another file and store from now on, for testing

      \param path   the file
      \param store  the store, which must outlast its use; nullptr for
                    none, so that the file is always used */
   static void setForTest (const QString &path, SecretStore *store = nullptr);

private:
   //! the system's password store, or nullptr if this build has none
   static SecretStore *store ();

   //! the secret in the file, if there is one
   static QString fromFile (const QString &name);

   //! keep a secret in the file, or remove it if empty
   static bool toFile (const QString &name, const QString &value);
   };
