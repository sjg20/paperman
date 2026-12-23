/*
License: GPL-2
  An electronic filing cabinet: scan, print, stack, arrange
 Copyright (C) 2009 Simon Glass, chch-kiwi@users.sourceforge.net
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
/*
   Project:    Maxview
   Author:     Simon Glass
   Copyright:  2001-2009 Bluewater Systems Ltd, www.bluewatersys.com
   File:       pagemodel.h
   Started:    5/6/09

   This file implements the model for pages within a stack. It supports
   obtaining pixmaps for display at various required scales

   The model has a fairly fixed layout with a fixed number of columns.
   Pages are simply spread from left to right, top to bottom.

   The view is in pageview.
*/


#include <QAbstractItemModel>
#include <QHash>
#include <QImage>
#include <QPixmap>
#include <QSize>
#include <QVector>
#include <QThread>
#include <QMutex>
#include <QWaitCondition>
#include <QPersistentModelIndex>
#include "iostats.h"


class QPixmap;
class QTimer;

class Desktopmodel;
/** Decodes page images on a single background thread so the GUI thread
    is not blocked while a large page is decoded and scaled. The .max
    files are not thread-safe, so one worker (not a pool) is used and
    Desktopmodel serialises file access. QPixmap cannot be made off the
    GUI thread, so the worker produces a QImage and the model converts
    it. */
class PageRenderer : public QThread
   {
   Q_OBJECT
public:
   PageRenderer (QObject *parent = 0) : QThread (parent) {}
   ~PageRenderer () { shutdown (); }

   //! the stack model to decode from (set when the displayed stack changes)
   void setContents (const Desktopmodel *contents) { _contents = contents; }

   /** ask for a page to be rendered. This replaces any request not yet
       started, so wait for rendered() before asking for another */
   void render (int itemnum, const QPersistentModelIndex &stack, int pagenum,
                const QSize &size, bool blank, quint64 gen);

   /** wait for any in-progress render to finish (before the model
       changes), dropping a request not yet started

      \returns true if one was dropped, for which rendered() never comes */
   bool flush (void);

   //! stop the thread and wait for it to exit
   void shutdown (void);

signals:
   void rendered (int itemnum, QImage image, quint64 gen);

protected:
   void run (void) override;

private:
   const Desktopmodel *_contents = 0;
   QMutex _mutex;
   QWaitCondition _cond;
   bool _stop = false;
   bool _have = false;      //!< a request is waiting
   bool _busy = false;      //!< a render is in progress
   int _itemnum = 0;
   int _pagenum = 0;
   QPersistentModelIndex _stack;
   QSize _size;
   bool _blank = false;
   quint64 _gen = 0;
   };


class Pagemodel;



class Pageinfo
   {
   friend class Pagemodel;   /* needs direct access to _scan_image so two
                                pages can be drawn in parallel during a
                                progressive duplex scan */
   friend class TestSearchServer;
   friend class TestPagewidget;
   friend class TestDesktopUi;
public:
   Pageinfo ();
   ~Pageinfo ();

   void setup (const Pagemodel *model, int itemnum);

   /** returns a pixmap for the page. Hopefully this will require very
       little action as the correctly scaled pixmap is already stored.
       However, if the scale has since changed, then this function will
       rescale the pixmap that it returns as a temporary measure */
   QPixmap pixmap (bool &dodgy);

   /** the size the page's pixmap has at the current page size, without
       asking for one to be made, as pixmap() does

      \returns the size, or an invalid size if there is no pixmap yet, or
               the page has not been set up */
   QSize knownPixmapSize (void) const;

   int pagenum (void) { return _pagenum; }
   int itemnum (void) { return _itemnum; }

   /** the page has moved to item number @p itemnum: its number follows,
       and its name, which may be made from its place, is found again when
       next wanted, since that can mean reading the file */
   void moveTo (int itemnum);
   QString pagename (void);

   /** mark the page as invalid so that it will be recreated. This happens
       when we change the stack that is being used */
   void invalidate (void);

   /** complete a scan on a page

      \param rotate   degrees the page was turned as it was stored, so the
                      preview can be turned to match */
   void scanDone (QString coverage, bool mark_blank, int rotate = 0);

   /** Stop any rescale that is pending. This happens when we change the
       scale of all the pages at once - any preview rescale is therefore
       now a waste of time */
   void haltRescale (void);

   /** checks if it is necessary to update the page's pixmap (due to a scale
       change). If so, does so.

      \returns true if an update was necessary, false if not */
   bool updatePixmap (void);

   //! true if this page is waiting for its pixmap to be regenerated
   bool wantsRescale (void) const { return _rescale; }

   //! ask for its pixmap to be made, when its turn comes
   void wantRescale (void) { _rescale = true; }

   //! true if this page is set up but has no pixmap to show yet
   bool isWaiting (void) const { return _valid && _pixmap.isNull (); }

   //! mark that a background render has been dispatched for this page
   void markRendering (void) { _rescale = false; }

   /** store a pixmap made elsewhere, such as by the background render
       thread, with the page size it was made for, so that it is scaled
       when it is shown at another

      \param pm    the pixmap
      \param size  the page size it was made for */
   void setPixmap (const QPixmap &pm, QSize size)
      { _pixmap = pm; _size = size; _rescale = false; _provisional = false; }

   /** If this page is still showing the preview built up while it was
       scanned, ask for the proper thumbnail to be generated instead

      \returns true if a rescale was requested */
   bool finishProvisional (void);

   /** returns the string with information on page coverage

      \returns    coverage string */
   QString getCoverage (void) const { return _coverage; }

   /* set the coverage for a page

      \param coverageStr   coverage string */
   void setCoverage (const QString &coverageStr) { _coverage = coverageStr; }

   /* mark a page as blank and to be removed */
   void markBlank (void);

   /** check if a page is blank

      \returns true if blank, else false */
   bool isBlank (void) const { return _blank; }

   /** check if a page is to be removed

      \returns true if marked for removal, else false */
   bool toRemove (void) const { return _remove; }

   //! true if the page is the stack's cover, as found when it was set up
   bool isCover (void) const { return _cover; }

   //! look again at whether the page is the cover, if it is set up
   void updateCover (void);

   /** set if a page is to be removed

      \returns true if marked for removal, else false */
   void setRemove (bool remove);

   /** mark the mark as still being scanned */
   void setScanning (bool scanning, int pagenum = -1);

   /** check if this page is currently being scanned

      \returns true if being scanned, else false */
   bool scanning (void) const { return _scanning; }

   /** update the scan image (called while scan is in progress

      \param image      scan image
      \param size       the page size the image was scaled for */
   void updateScanImage (const QImage &image, const QSize &size);

private:
   bool _valid;            //!< true if this page has been set up
   QPixmap _pixmap;        //!< page image
   QImage _scan_image;     //!< per-page accumulating draw surface used
                           //!< while this page is being scanned. Lets two
                           //!< pages fill in concurrently in progressive
                           //!< duplex mode.
   int _itemnum;           //!< item number (used to construct index)
   const Pagemodel *_model; //!< page model
   int _pagenum;           //!< the page number
   QString _pagename;      //!< the page name
   bool _pagename_stale = false;  //!< _pagename is to be found again
//   int _scale_down;          //!< scale factor at which the pixmap was done (e.g. 24 means 1/24)
   QSize _size;            //!< image size
   bool _rescale;          //!< true if this page's pixmap needs to be rescaled
   int _scan_painted;      //!< rows of the scan preview painted so far
   bool _provisional;      //!< the pixmap is the live scan preview, to be
                           //!< regenerated from the file once the scan ends
   QString _coverage;      //!< information about page coverage
   bool _blank;            //!< true if page is blank
   bool _remove;           //!< marked for removal
   bool _cover = false;    //!< the page is the stack's cover
   bool _scanning;         //!< true if the page is still being scanned
   };

Q_DECLARE_METATYPE(Pageinfo *)



class Pagemodel : public QAbstractItemModel
   {
   Q_OBJECT
   friend class TestPagewidget;
   friend class TestDesktopUi;
   friend class TestSearchServer;
public:
   Pagemodel (QObject *parent);
   ~Pagemodel ();

   /** reset the model to point to no stack */
   void clear (void);

   /** reset the model to point to the given stack */
   /** Stop the background render thread for good

       It decodes from the Desktopmodel, which it holds only as a
       pointer, so it has to be stopped before that model is destroyed.
       Qt destroys children in its own order, so waiting for this
       model's own destructor is too late */
   void stopRendering (void);

   void reset (const Desktopmodel *model, const QModelIndex &index,
      int start, int count);

   /** mark a single page as changed so its thumbnail is recreated

      \param pagenum  page which has changed */
   void updatePage (int pagenum);

   /** look again at whether pages are the stack's cover, as they are
       set up, rather than reading every page's properties

      \param pagenum  page whose properties have changed, or -1 for
                      every page */
   void updateCover (int pagenum);

   /** read from the stack whether a page is its cover

      \param item  the page's row
      \returns true if it is */
   bool readCover (int item) const;

   enum e_role
      {
/* roles available in this model:

   Qt::DisplayRole         QString  stack name
   Qt::EditRole            QString  stack name (same as display)
   Qt::DecorationRole      QIcon    a QIcon of the pixmap

*/
      Role_pageinfo   = Qt::UserRole,  // Pageinfo *    the page info pointer
      Role_pagenum,                    // int           the page number
      Role_coverage,                   // QString       page coverage
      Role_blank,                      // bool          true if page is blank
      Role_remove,                     // bool          true if page is marked to remove
      Role_scanning,                   // bool          true if the page is being scanned
      Role_cover,                      // bool          true if the page is the stack's cover

      Role_count
      };

   /************************ MODEL ACCESS FUNCTIONS *******************/
   /** retrieve data from the model

      \param index   index to retrieve
      \param role    role required

      \returns data from the model */
   QVariant data (const QModelIndex &index, int role = Qt::DisplayRole) const;

   /** set data in the model and update the view

      \param index   index to update
      \param value   data value
      \param role    role required */
   bool setData (const QModelIndex &index, const QVariant &value, int role = Qt::EditRole);

   /** returns flags for a given model index

      \param index   index to check

      \returns flags for the given index */
   Qt::ItemFlags flags (const QModelIndex &index) const;

   /** returns the number of rows under a given parent

      \param parent     the parent index to check

      \returns number of rows under the parent */
   int rowCount (const QModelIndex &parent) const;

   /** returns the number of columns under a given parent

      \param parent     the parent index to check

      \returns number of columns under the parent */
   int columnCount (const QModelIndex &parent) const;

   /** returns the drop actions supported by this model

      \returns drop actions */
   Qt::DropActions supportedDropActions() const;

   /** returns an index given the parent, row and column

      \param row     row to retrieve
      \param column  column to retrieve
      \param parent  parent index

      \returns the index of the item, or QModelIndex() if none was found */
   QModelIndex index (int row, int col, const QModelIndex& parent) const;

   /** looks up a filename and returns its index

      \param fname   filename to look up
      \returns the model index for that filename, which is null if not found */
   QModelIndex index (QString &fname) const;

   /** returns the parent of a given index

      \param index   index to check

      \returns the parent of the item */
   QModelIndex parent (const QModelIndex& index) const;

   //* returns a list of mime types that we can generate */
   QStringList mimeTypes() const;

   QMimeData *mimeData (const QModelIndexList &list) const;

   /************************* scanning *******************************/
public:
   /** indicate that we are starting a scan, which we will own */
   void beginningScan (void);

   /** indicate that a new page is being scanned. We add it to the model
       and await updates through newScaledImage() */
   void beginningPage (void);

   /** indicate that a new scaled image is available for the page currently
       being scanned. We record it and provide it to the view

      \param image            scaled image to display
      \param scaled_linenum  destination start line for this fragment
      \param pagenum         page index in our _pages list to update
      \param surface         size of the whole scaled page: the preview
                             surface is made this size, or brought to it
                             if the page's height has since been learnt */
   void newScaledImage (const QImage &image, int scaled_linenum, int pagenum,
                        const QSize &surface);

   /** tell the model to disassociate itself with the scanning, since the
       user has clicked on another stack. This will halt previews */
   void disownScanning (void);

   /** indicate that we are ending a scan */
   void endingScan (void);

public slots:
   /** handle new pages being scanned into our 'scanning' stack

      \param coverageStr   coverage string
      \param mark_blank    true if page should be marked blank
      \returns the row of the page that was just completed, or -1 */
   int slotNewScannedPage (const QString &coverageStr, bool mark_blank,
                           int rotate);

signals:
   /* indicate that part of a page has changed

      \param index      page which has changed
      \param image      the new partial image
      \param scaled_linenum the start line number for the new image */
   void pagePartChanged (const QModelIndex &index, const QImage &image, int scaled_linenum);

   /************************* other functions **************************/

public:
   /** sets the maximum size for each page image. The preview images shown
       will match this in at least one dimension, and exceed it in neither

      \param size    maximum pixel size */
   void setPagesize (QSize size);

   /** sets the scale factor to use for the pages list - the actual factor
       used is 1/n. So 24 means 1/24 scale.

      \param scale_down    scale down factor */
   void setScale (int scale_down);

   int scale (void) const { return _scale_down; }

   QSize pagesize (void) const { return _pagesize; }

   /** the height of the tallest page's pixmap, of the pages set up so
       far, without setting any up: setting up a page clears its pixmap,
       which may have come from the render thread already

      \returns the height, or 0 if no page has a pixmap */
   int tallestPixmap (void) const;

   /** gets a pixmap for the given page

      \param ind     index of page
      \param size    required size in pixels
      \param pixmap  returns pixmap
      \param blank   true if the pixmap should be modified to show the page as blank */
   void getPixmap (const QModelIndex &ind, QSize &size, QPixmap &pixmap, bool blank = false) const;

   /** indicates that one or more pages need rescaling. This will start doing
       this in the background */
   void scheduleRescale (void);

   /** ensure that we are rescaling, and start doing so if not */
   void ensureRescale (void);

   /** commit any changes to the stack

      \return error, or NULL if none */
   struct err_info *commit (void);

   /** mark all pages as kept */
   void keepAllPages (void);

   /** updates the annotation string for the current stack

      \param type    type to update (MAXA_...)
      \param str     string */
   void updateAnnot (int type, QString str);

   /** put the pages in a new order, as a stack's pages have just been,
       keeping each page's image and mark, so that nothing is read again.
       A page coming into a list showing only part of a stack starts afresh

      \param order  the old number of each page, in its new place */
   void movePages (const QVector<int> &order);

protected:
   /** ensures that the given item number is set up ready for use, and
       returns a pointer to it */
   Pageinfo *ensurePage (int item);

   /** remove rows from the model */
   bool removeRows (int row, int count, const QModelIndex &parent);

protected slots:
   void nextUpdate (void);    //!< do the next rescale update

   //! receive a page image from the background render thread
   void slotRendered (int itemnum, QImage image, quint64 gen);

   //! receive a small image of a page from the server
   void slotPagePreview (const QModelIndex &stack, int pagenum,
                         const QImage &image);

private:
   /** stop the render thread working on a page, before something changes.
       A page which it has not started on is asked for again */
   void flushRender (void);

   const Desktopmodel *_contents;    //!< stack model
   QPersistentModelIndex _stackindex;  //!< index of stack in _model that we are displaying
   int _column_count;      //!< number of columns
   int _start;             //!< start page to show
   int _count;             //!< number of pages to show
   int _row_count;         //!< number of rows
   QSize _pagesize;        //!< max pixel size of the page images
   QVector<Pageinfo> _pages;   //!< the pages in the file
   int _scale_down;        //!< scale factor (e.g. 24 means 1/24)

   /** these fields are for rescaling operations */
   QTimer *_updateTimer;   //!< timer for background scaling operations
   int _update_upto;       //!< where we are up to with updating
   bool _rescaling;        //!< true if we are rescaling in the background

   //! what filling the strip with the stack's pages has read and written
   IoMeasure _ioStrip;
   bool _ioStripLogged = false;  //!< _ioStrip has been logged
   PageRenderer *_renderer;   //!< background image decoder
   int _render_row;           //!< the row it has been given, or -1 if none
   quint64 _generation;       //!< bumped when the page set changes, to
                              //!< drop render results that are now stale
   /* (per-page _scan_image lives in Pageinfo now to support progressive
    * duplex; see Pageinfo for details) */
   bool _own_scan;         //!< true if we own the scanning operation
   bool _lost_scan;        //!< true if we did own the scanning operation, but lost it
   const Desktopmodel *_lost_contents;    //!< lost stack model
   QVector<Pageinfo> _scan_pages;   //!< scanned pages
   QHash<int, QString> _annot_updates;
   };
