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

#include <QUrl>

#include "assistant.h"

/** Asks Claude over the network, with an API key which the user gets from
    Anthropic, so that nothing else need be installed.

    The key is the user's own, and what is asked is charged to their
    account with Anthropic. It is kept by Secrets, and read from there when
    there is something to ask. It is only ever sent to Anthropic */
class ClaudeApiBackend : public AssistantBackend
   {
public:
   /** \param model  the model to ask
       \param key    the key to use; empty for the one which is kept */
   explicit ClaudeApiBackend (const QString &model,
                              const QString &key = QString ());

   void ask (const QString &system, const QString &prompt,
             const QJsonObject &schema, QObject *context,
             Done done) override;

   //! what is sent to ask a question
   static QJsonObject request (const QString &model, const QString &system,
                               const QString &prompt,
                               const QJsonObject &schema);

   /** read a reply

      \param status  its HTTP status
      \param body    what came with it
      \param answer  returns the answer
      \returns empty if ok, else why there is no answer */
   static QString parse (int status, const QByteArray &body,
                         QJsonObject &answer);

   //! whether a reply says to try again later
   static bool isBusy (int status);

   //! keep a key, or forget the one kept if it is empty
   static void setKey (const QString &key, QObject *context,
                       std::function<void (const QString &error)> done);

   //! whether a key is kept, which is known without asking for it
   static bool hasKey ();

   //! ask this address from now on, for testing; an empty one goes back
   static void setUrl (const QUrl &url);

   //! where the user makes a key
   static const char *key_page;

   //! how long to wait for an answer in all, in milliseconds
   static constexpr int timeout_ms = 120 * 1000;

   //! the most an answer can be, thinking included, in tokens
   static constexpr int max_tokens = 16000;

   //! how many times to ask when Anthropic is busy
   static constexpr int max_tries = 3;

   //! what the key is called where it is kept
   static const char *secret_name;

private:
   QString _model;
   QString _key;
   };
