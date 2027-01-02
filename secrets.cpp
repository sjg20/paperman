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


#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSaveFile>
#include <QStandardPaths>

#include "secrets.h"

#ifdef CONFIG_keychain
#if QT_VERSION >= 0x060000
#include <qt6keychain/keychain.h>
#else
#include <qt5keychain/keychain.h>
#endif

/** The password store of the system, through the QtKeychain library */
class KeychainStore : public SecretStore
   {
public:
   void read (const QString &name, Done done) override
      {
      auto *job = new QKeychain::ReadPasswordJob (service ());

      job->setKey (name);
      QObject::connect (job, &QKeychain::Job::finished, job,
                        [job, done] (QKeychain::Job *) {
         bool none = job->error () == QKeychain::EntryNotFound;
         e_result result = none ? R_ok : resultOf (job->error ());

         done (result, result == R_ok && !none ? job->textData ()
                                               : QString (),
               job->errorString ());
      });
      job->start ();
      }

   void write (const QString &name, const QString &value, Done done) override
      {
      QKeychain::Job *job;

      if (value.isEmpty ())
         job = new QKeychain::DeletePasswordJob (service ());
      else
         {
         auto *writer = new QKeychain::WritePasswordJob (service ());

         writer->setTextData (value);
         job = writer;
         }
      job->setKey (name);
      QObject::connect (job, &QKeychain::Job::finished, job,
                        [job, done] (QKeychain::Job *) {
         // one which is not there needs no removing
         bool none = job->error () == QKeychain::EntryNotFound;

         done (none ? R_ok : resultOf (job->error ()), QString (),
               job->errorString ());
      });
      job->start ();
      }

private:
   //! what the secrets are listed under there
   static QString service () { return "Paperman"; }

   static e_result resultOf (QKeychain::Error error)
      {
      switch (error)
         {
         case QKeychain::NoError : return R_ok;
         case QKeychain::AccessDeniedByUser :
         case QKeychain::AccessDenied : return R_refused;
         case QKeychain::NoBackendAvailable :
         case QKeychain::NotImplemented : return R_missing;
         default : return R_failed;
         }
      }
   };
#endif

// what a test uses in place of the user's own file and store
static QString test_path;
static SecretStore *test_store;


SecretStore *Secrets::store ()
   {
   if (!test_path.isEmpty ())
      return test_store;
#ifdef CONFIG_keychain
   static KeychainStore keychain;

   return &keychain;
#else
   return nullptr;
#endif
   }


void Secrets::setForTest (const QString &path, SecretStore *store)
   {
   test_path = path;
   test_store = store;
   }


QString Secrets::filePath ()
   {
   if (!test_path.isEmpty ())
      return test_path;
   return QStandardPaths::writableLocation (
               QStandardPaths::GenericConfigLocation)
          + "/paperman/secrets.json";
   }


//! everything in the file
static QJsonObject readAll (const QString &path)
   {
   QFile file (path);

   if (!file.open (QIODevice::ReadOnly))
      return QJsonObject ();
   return QJsonDocument::fromJson (file.readAll ()).object ();
   }


QString Secrets::fromFile (const QString &name)
   {
   return readAll (filePath ()).value (name).toString ();
   }


bool Secrets::inFile (const QString &name)
   {
   return !fromFile (name).isEmpty ();
   }


bool Secrets::toFile (const QString &name, const QString &value)
   {
   QString path = filePath ();
   QJsonObject all = readAll (path);

   // leave it alone if there is nothing to take out of it
   if (value.isEmpty () && !all.contains (name))
      return true;
   if (value.isEmpty ())
      all.remove (name);
   else
      all [name] = value;
   QDir ().mkpath (QFileInfo (path).path ());

   QSaveFile file (path);

   // for the user's eyes only, from before there is anything in it
   return file.open (QIODevice::WriteOnly)
          && file.setPermissions (QFile::ReadOwner | QFile::WriteOwner)
          && file.write (QJsonDocument (all).toJson ()) > 0
          && file.commit ();
   }


void Secrets::read (const QString &name, QObject *context, GotValue done)
   {
   /* a secret is only in the file when there was nowhere better to put it,
      and is taken out of it when there is, so the file comes first */
   QString value = fromFile (name);

   if (!value.isEmpty () || !store ())
      {
      done (value, QString ());
      return;
      }

   QPointer<QObject> waiting (context);

   store ()->read (name, [waiting, done] (SecretStore::e_result result,
                                          const QString &kept,
                                          const QString &error) {
      if (!waiting)
         return;
      if (result == SecretStore::R_ok || result == SecretStore::R_missing)
         done (kept, QString ());
      else
         done (QString (), QCoreApplication::translate ("Secrets",
                  "Cannot read from the password store: %1").arg (error));
   });
   }


void Secrets::write (const QString &name, const QString &value,
                     QObject *context, Done done)
   {
   auto use_file = [name] (const QString &kept) {
      return toFile (name, kept) ? QString ()
         : QCoreApplication::translate ("Secrets", "Cannot write to %1")
              .arg (filePath ());
   };

   if (!store ())
      {
      done (use_file (value));
      return;
      }

   QPointer<QObject> waiting (context);

   store ()->write (name, value,
                    [waiting, done, use_file, value] (
                          SecretStore::e_result result, const QString &,
                          const QString &error) {
      QString why;

      // someone who says no does not want it put somewhere less safe
      if (result == SecretStore::R_refused)
         why = QCoreApplication::translate ("Secrets",
                  "Cannot write to the password store: %1").arg (error);

      // it is in one place only, so that an old one is never used
      else
         why = use_file (result == SecretStore::R_ok ? QString () : value);
      if (waiting)
         done (why);
   });
   }
