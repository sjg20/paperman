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

#ifndef VIEWERDOC_H
#define VIEWERDOC_H

#include <functional>

#include <QBitArray>
#include <QHash>
#include <QImage>
#include <QList>
#include <QMutex>
#include <QObject>
#include <QPair>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QThread>
#include <QWaitCondition>

/** A word on a page, with where it is as a fraction of the page's width
    and height, so that it can be drawn at any size */
struct Viewerword
   {
   QString text;    //!< the word, without spaces
   QRectF box;      //!< where it is, from (0, 0) to (1, 1); empty if not known
   int line;        //!< which line of the page it is on, from 0
   };

/** Where some text was found */
struct Viewerhit
   {
   int page;              //!< the page, from 0
   QList<QRectF> boxes;   //!< where on the page, one for each line it
                          //!< spans, as fractions of the page; none if
                          //!< the page has text but not where it is
   };

/** Somewhere pages come from: a .max stack, a PDF or an image file. Only
    the viewer's worker thread uses one, once it is open */
class Viewersource
   {
public:
   virtual ~Viewersource () {}

   /** open the file

      \param error  returns why it cannot be opened
      \returns true if it is open */
   virtual bool open (QString &error) = 0;

   //! the number of pages
   virtual int pageCount () = 0;

   //! the size of a page in points (1/72 of an inch)
   virtual QSizeF pageSize (int page) = 0;

   /** draw a page

      \param page   the page, from 0
      \param width  how many pixels wide it is wanted, roughly
      \returns the page, or a null image if it cannot be drawn */
   virtual QImage render (int page, int width) = 0;

   /** draw a page small, for a list of pages. This may be quicker than
       render(), from a smaller copy kept in the file */
   virtual QImage thumbnail (int page, int width)
      {
      return render (page, width);
      }

   //! the words on a page, in reading order
   virtual QList<Viewerword> words (int page) = 0;

   //! the same, read once and then kept
   QList<Viewerword> wordsOf (int page);

   //! the name of a page, if it has one
   virtual QString pageName (int /* page */) { return QString (); }

   //! what can be said about the file: a name and value for each
   virtual QList<QPair<QString, QString>> properties () = 0;

   /** write the pages as a PDF

      \param dest   where to write it
      \param error  returns what went wrong
      \returns true if it is written */
   virtual bool savePdf (const QString &dest, QString &error) = 0;

   /** make a source for a file, from its name

      \param path   the file
      \returns the source, or nullptr if the file is not one which can be
               shown */
   static Viewersource *create (const QString &path);

private:
   QHash<int, QList<Viewerword>> _words;   //!< read by wordsOf()
   };

/** Runs a document's work, one job at a time, on a thread of its own: the
    files are not safe to use from more than one thread at once, and the
    window must not wait while a large page is decoded */
class Viewerworker : public QThread
   {
   Q_OBJECT

public:
   typedef std::function<void ()> Job;

   explicit Viewerworker (QObject *parent = nullptr);
   ~Viewerworker ();

   /** ask for something to be done. A newer job goes before older ones,
       so that what is wanted now is done first

      \param key  names the job; a job with the same key which has not
                  started is replaced
      \param job  what to do */
   void add (const QString &key, Job job);

   //! drop the jobs which have not started and whose keys begin with
   //! @prefix
   void drop (const QString &prefix);

   //! do something and wait until it is done, after the job running now
   void runNow (Job job);

   //! finish the job running now, drop the rest and stop
   void shutdown ();

protected:
   void run () override;

private:
   QMutex _lock;
   QWaitCondition _wake;
   QList<QPair<QString, Job>> _jobs;   //!< the newest first
   bool _stop = false;
   };

/** A file being viewed: its pages, drawn at the sizes asked for, and the
    text on them.

    The pages are drawn on a thread of their own and kept, so that the
    window asks for what it needs to show and draws it when rendered()
    says it is there */
class Viewerdoc : public QObject
   {
   Q_OBJECT
   friend class TestViewer;

public:
   //! what an image of a page is for
   enum e_kind
      {
      Kind_page,     //!< to show the page
      Kind_thumb,    //!< for the list of pages

      Kind_count
      };

   explicit Viewerdoc (QObject *parent = nullptr);
   ~Viewerdoc ();

   /** open a file, closing any which is open

      \param path   the file
      \param error  returns why it cannot be opened
      \returns true if it is open */
   bool open (const QString &path, QString &error);

   //! close the file
   void close ();

   //! true if a file is open
   bool isOpen () const { return _source != nullptr; }

   //! the file which is open
   QString path () const { return _path; }

   //! the number of pages
   int pageCount () const { return _sizes.size (); }

   //! the size of a page in points (1/72 of an inch)
   QSizeF pageSize (int page) const;

   //! the name of a page, if it has one
   QString pageName (int page) const;

   /** ask for a page to be drawn; rendered() says when it is there. Asking
       again before it is done does nothing more

      \param page   the page, from 0
      \param width  how many pixels wide it is wanted
      \param kind   what it is for */
   void request (int page, int width, e_kind kind);

   //! forget the pages asked for but not started, of one kind
   void dropRequests (e_kind kind);

   /** the newest image of a page there is, which may be of another width
       than the one asked for, or null if there is none yet */
   QImage image (int page, e_kind kind) const;

   /** forget the images of pages which are not wanted, to keep the memory
       used down

      \param keep   the pages to keep */
   void forgetImagesExcept (const QList<int> &keep);

   /** draw a page now, waiting for it, as for printing

      \param page   the page
      \param width  how many pixels wide
      \returns the page, or a null image */
   QImage renderNow (int page, int width);

   /** look for text on every page. found() says as each page is looked
       at, and findDone() when all have been

      \param text   what to look for; case is ignored, and words may be
                    split by any space or line break */
   void find (const QString &text);

   //! stop looking for text, and forget what was found
   void clearFind ();

   //! the text being looked for
   QString findText () const { return _find_text; }

   //! where the text has been found so far, in page order
   const QList<Viewerhit> &hits () const { return _hits; }

   //! true while still looking
   bool finding () const { return _finding; }

   /** true if a page has been looked at for the text, as the pages are
       not necessarily looked at in order */
   bool searched (int page) const
      { return page >= 0 && page < _searched.size () && _searched [page]; }

   //! what can be said about the file: a name and value for each
   QList<QPair<QString, QString>> properties ();

   /** write the pages as a PDF

      \param dest   where to write it
      \param error  returns what went wrong
      \returns true if it is written */
   bool savePdf (const QString &dest, QString &error);

   /** find where some text is in a page's words

      \param words  the words, in reading order
      \param text   what to look for
      \returns the places, each with a box for each line it spans; a
               place has no boxes when the words have none */
   static QList<QList<QRectF>> match (const QList<Viewerword> &words,
                                      const QString &text);

   /** whether a file is one which can be viewed, from its name

      \param path  the file
      \returns true if it is a .max stack, a PDF or an image Qt reads */
   static bool canView (const QString &path);

   //! the patterns for the file types which can be viewed, for an open
   //! window
   static QString fileFilter ();

signals:
   //! an image of a page is there
   void rendered (int page, int kind);

   //! a page has been looked at for the text being found
   void found ();

   //! every page has been looked at; @count places were found
   void findDone (int count);

private slots:
   void imageReady (int page, int kind, int width, const QImage &image,
                    int generation);
   void pageSearched (int page, const QList<Viewerhit> &hits,
                      int generation);

private:
   Viewersource *_source = nullptr;
   Viewerworker *_worker = nullptr;
   QString _path;
   QList<QSizeF> _sizes;
   QStringList _names;

   //! images of pages, for each kind
   QHash<int, QImage> _images [Kind_count];

   //! the width asked for each page of each kind, while it is being drawn
   QHash<int, int> _pending [Kind_count];

   //! counts the files opened, so that work for one closed is ignored
   int _generation = 0;

   QString _find_text;
   QList<Viewerhit> _hits;
   bool _finding = false;
   int _find_generation = 0;
   int _find_left = 0;

   //! the pages looked at so far
   QBitArray _searched;
   };

#endif
