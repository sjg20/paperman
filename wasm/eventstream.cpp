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

#include "eventstream.h"

#include <emscripten.h>
#include <emscripten/em_js.h>

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>

/* the streams there are, by id: the browser may still have something to
   say about one which has been deleted */
static QHash<int, EventStream *> streams;

/* Queue a signal, rather than emit it here: the browser calls these at any
   time it is not running the program, which includes while a dialog waits
   for its answer, when only Qt's event loop can be relied on */
template <typename Func>
static void later (int id, Func func)
   {
   EventStream *stream = streams.value (id);

   if (stream)
      QMetaObject::invokeMethod (stream, [stream, func] () { func (stream); },
                                 Qt::QueuedConnection);
   }

extern "C" {

EMSCRIPTEN_KEEPALIVE void paperman_stream_answered (int id, int status)
   {
   later (id, [status] (EventStream *s) { emit s->answered (status); });
   }

EMSCRIPTEN_KEEPALIVE void *paperman_stream_alloc (int size)
   {
   return malloc (size);
   }

//! takes over @p data, which is from paperman_stream_alloc()
EMSCRIPTEN_KEEPALIVE void paperman_stream_received (int id, char *data,
                                                    int size)
   {
   QByteArray piece (data, size);

   free (data);
   later (id, [piece] (EventStream *s) { emit s->received (piece); });
   }

EMSCRIPTEN_KEEPALIVE void paperman_stream_finished (int id)
   {
   later (id, [] (EventStream *s) { emit s->finished (); });
   }

}

EM_JS (void, stream_open, (int id, const char *url, const char *headers), {
   const control = new AbortController ();
   const all = Module.papermanStreams || (Module.papermanStreams = {});

   all[id] = control;
   (async () => {
      try {
         const reply = await fetch (UTF8ToString (url), {
            headers: JSON.parse (UTF8ToString (headers)),
            cache: 'no-store',
            signal: control.signal
         });

         _paperman_stream_answered (id, reply.status);

         const reader = reply.body.getReader ();

         for (;;) {
            const { done, value } = await reader.read ();

            if (done)
               break;

            const data = _paperman_stream_alloc (value.length);

            HEAPU8.set (value, data);
            _paperman_stream_received (id, data, value.length);
         }
      } catch (e) {
         // it was given up on, or the connection was lost
      }
      delete all[id];
      _paperman_stream_finished (id);
   }) ();
});

EM_JS (void, stream_close, (int id), {
   const all = Module.papermanStreams;

   if (all && all[id])
      all[id].abort ();
});


EventStream::EventStream (const QUrl &url, const Headers &headers,
                          QObject *parent)
      : QObject (parent)
   {
   static int next_id;
   QJsonArray list;

   for (const auto &header : headers)
      list << QJsonArray ({ QString::fromUtf8 (header.first),
                            QString::fromUtf8 (header.second) });
   _id = ++next_id;
   streams[_id] = this;

   // the strings are read before this returns
   stream_open (_id, url.toEncoded ().constData (),
                QJsonDocument (list).toJson (QJsonDocument::Compact)
                   .constData ());
   }


EventStream::~EventStream ()
   {
   streams.remove (_id);
   stream_close (_id);
   }
