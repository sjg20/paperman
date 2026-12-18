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
#ifndef __pagewidget_h
#define __pagewidget_h

#include <QAbstractScrollArea>
#include <QLabel>
#include <QModelIndex>
#include <QPointer>
#include <QScrollArea>
#include <QStackedWidget>


class Docfacts;
class File;
class QAbstractModelIndex;
class QImage;
class QPixmap;
class QSplitter;
class QTextEdit;
class QTimer;
class QFrame;
class QMenu;
class QShortcut;
class QToolButton;
class QWidget;

class Ui_Ocrbar;
class Ui_Pageattr;

class Desktopmodel;
class Desktopmodelconv;
class Desk;
class Mainwidget;
class Pagedelegate;
class Pagetools;
class Pagemodel;
class Pageview;

struct file_info;

#include "qgraphicsview.h"
#include "desk.h"
#include "file.h"
#include "iostats.h"

struct err_info;


/* a hint which uses only the space left over, showing nothing when its text
   does not fit, so it never holds the window wide */

class HintLabel : public QLabel
   {
   Q_OBJECT

public:
   HintLabel (const QString &text, QWidget *parent);

   QSize minimumSizeHint () const override;

   //! true if all of the text fits in the space given
   bool fits () const;

protected:
   void paintEvent (QPaintEvent *event) override;
   };


/* this class manages a scrolling page image. It supports scaling by holding ctrl and moving the wheel */

class MyScrollArea : public QAbstractScrollArea
   {
   Q_OBJECT
   friend class TestPagewidget;

public:
   /** constructor

      \param parent  the parent widget into which this draws */
   MyScrollArea (QWidget *parent);

   //! destructor
   ~MyScrollArea ();

   /** set the scale of the image

      \param scale   the scale to set (1.0 is normal) */
   void setScale (double scale);

   /** set the pixmap or image to display

      \param pixmap  the pixmap to display
      \param image   the image to display (if the pixmap is too big)
      \param too_big true to display the image instead of the pixmap */
   void setPixmapImage (QPixmap &pixmap, QImage &image, bool too_big, int rotate);

   /** set the size of the page as shown, which sets the scrollbars' range

      \param size    the size, as drawn at the current scale */
   void setSize (const QSize &size);

   /** start letting the user mark the part of the page to keep

      \param area    the part to start with, as proportions of the page */
   void startCrop (const QRectF &area);

   //! stop marking the part of the page to keep
   void endCrop (void);

   //! change the part of the page marked
   void setCropArea (const QRectF &area);

   //! the part of the page marked, as proportions of the page
   QRectF cropArea (void) const { return _crop; }

   //! true if the user is marking the part of the page to keep
   bool isCropping (void) const { return _cropping; }

signals:
   /* signal emitted when the user changes the scale */
   void signalNewScale (double scale, bool delay_smoothing);

   /* signal emitted when we paint something */
   void signalPainting ();

protected:
   /** called to paint the window

      \param event      info about paint required, including clip area */
   void paintEvent (QPaintEvent * event) override;

   /** returns the size of the pixmap being displayed, used by QT to size the widget

      \returns    the pixmap size */
   QSize sizeHint () const override;

   /** handle a mouse wheel event - we use this to scroll

      \param e    the mouse wheel event */
   void wheelEvent (QWheelEvent *e) override;

   void mousePressEvent ( QMouseEvent * e ) override;

   void mouseMoveEvent ( QMouseEvent * e ) override;

   void mouseReleaseEvent ( QMouseEvent * e ) override;

   //! set the scrollbars' range again for the new size of the viewport
   void resizeEvent (QResizeEvent *event) override;

private:
   //! let the scrollbars reach each edge of the page as shown
   void updateRange (void);

   //! what a drag of the crop rectangle is changing
   enum
      {
      Crop_left = 1,
      Crop_right = 2,
      Crop_top = 4,
      Crop_bottom = 8,
      Crop_new = 16
      };

   //! where the crop rectangle is in the viewport
   QRectF cropOnScreen (void) const;

   //! which part of the crop rectangle is at a point: Crop_... flags
   int cropHit (const QPoint &pos) const;

   //! where a point is, as proportions of the page
   QPointF pageFraction (const QPoint &pos) const;

   //! apply a drag of the crop rectangle to a new position
   void dragCrop (const QPoint &pos);

   //! show what a press at this point would do
   void updateCropCursor (const QPoint &pos);

   //! draw the crop rectangle and shade what is outside it
   void paintCrop (QPainter &painter);

   bool _cropping;   //!< true if marking the part of the page to keep
   QRectF _crop;     //!< the part marked, as proportions of the page
   QRectF _crop_start;  //!< the part marked when the drag began
   int _crop_drag;   //!< Crop_... flags for the drag going on, else 0
   double _scale;    //!< scale of the image
   QPixmap _pixmap;  //!< current pixmap being displayed
   QImage _image;    //!< current image being displayed, for when the pixmap is too big
   QSize _size;      //!< size of current pixmap
   bool _too_big;      //!< true if the scaling is too big to use a pixmap
   QPoint _scroll_origin;   //!< scroll origin
   QPoint _mouse_origin;   //!< scroll origin
   int _rotate;         //!< rotation amount: 0, 90, 180, 270
   };


class Pagewidget : public QWidget
   {
   Q_OBJECT
   friend class TestAsync;
   friend class TestDesktopUi;
   friend class TestPagewidget;
   friend class TestTraffic;
   friend class TestScreenshots;
   friend class TestVideo;

public:
   /** which mode the viewer is in */
   enum e_mode
      {
      Mode_select,         //!< allows selection of items
      Mode_move,           //!< allows selection and reordering
      Mode_scan,           //!< allows viewing of scanning as it happens
      Mode_info,           //!< display stack information

      Mode_none            //!< mode not set
      };

   //! the mode the view is in
   e_mode mode (void) const { return _mode; }

   /** create a new page widget

      \param modelconv     conversion class for changing from proxy to source models
      \param base          base string for settings, e.g. "desktopwidget/"
      \param parent        parent widget */
   Pagewidget (Desktopmodelconv *modelconv, QString base, QWidget *parent = 0);
   ~Pagewidget ();

   /** init the widget - must be called immediately after creation */
   void init (void);

   /** stop the background render thread, before the stack model it
       decodes from is destroyed */
   void stopRendering (void);

   /** convert a mode to a tool button */
   QToolButton *modeToTool (e_mode mode);

   /** convert a tool button to a mode */
   e_mode toolToMode (QObject *tb);

   /** display a page from a maxdesk. This function checks the current page in f.

      \param model       the model containing the file (maybe a proxy)
      \param index       the file index (the current page number will be shown)
      \param delay_smoothing  delay smoothing to allow the user to perform another action first */
//    void showPage (const QAbstractItemModel *model, const QModelIndex &index,
//          bool delay_smoothing = false);

   /** display a set of pages from a maxdesk.

      \param model       the model containing the file (maybe a proxy)
      \param index       the file index
      \param start       start page (0 for first)
      \param count       number of pages (-1 for all)
      \param curpage     page to display (-1 for the stack's current page) */
   void showPages (const QAbstractItemModel *model, const QModelIndex &index,
         int start, int count, int curpage, bool reset = false);

   void pageLeft (void);
   void pageRight (void);

   /** returns the index of the page currently being displayed

      \param index   returns the index
      \param source  true to return a source index, else returns whatever
                     model is in use (maybe a proxy) */
   bool getCurrentIndex (QModelIndex &index, bool source = false);
   int getCurrentPage () { return _pagenum; }
   void checkSubsystem (int subsystem);

   //! returns true if the page area is visible (and therefore needs redrawing)
   bool isVisible (void);

   enum
      {
      SUBSYS_pixmap,    // use pixmaps am MyScrollArea
      SUBSYS_gview,     // use QGraphicsView
      SUBSYS_opengl,    // use OpenGL
      };

   struct err_info *operation (Desk::operation_t type, int ival);

   /** transform the page being shown, with undo */
   void transformPage (File::e_transform op);

   /** refresh a single page whose content has changed: reload its
       thumbnail and, if it is the page being shown, the main image

      \param pagenum  page which has changed */
   void refreshPage (int pagenum);

   /** redisplay the current page - can be used if the smoothing setting
       has been changed, for example */
   void redisplay (void);

   /** set whether we are smoothing or not

      \param smooth     true to smooth the image */
   void setSmoothing (bool smooth);

   /** called when the widget is closing to save window settings */
   void closing (void);

   /** \returns true if the stack shown has changes not yet saved, such
       as blank pages from a scan which the user has yet to decide about */
   bool isModified (void) const { return _modified; }

signals:
   void newContents (QString);

   //! the changes to the stack shown have been saved
   void stackCommitted ();

   /** stacks dragged from the stack view have been dropped among the
       pages shown, and are going into the stack shown */
   void droppedIntoStack ();

   /** indicate that the mode is changing - this allows the parent window
       to save and adjust its window sizes if it wants to */
   void modeChanging (int new_mode, int old_mode);

public slots:
   /***************************** scanning ***************************/

   /** indicates that a scan is beginning into the given stack.

       This signal comes from Desktopmodel via a connect() in Desktopwidget */
   void beginningScan (const QModelIndex &ind);

   /** indicates that scanning into the current stack is ending

      \param cancel true if the scan was cancelled, and the stack will be
                    deleted */
   void endingScan (bool cancel);

   /** indicate that a scan is complete */
   void scanComplete (void);

   /** handle a new page being scanned. We update our page model and store
       the coverage information

       This signal comes from Desktopmodel via a connect() in Desktopwidget

       \param coverageStr  page coverage string
       \param blank        true if page is marked blank */
   void slotNewScannedPage (const QString &coverageStr, bool blank,
                            int rotate);

   /******************************************************************/
   /** handle an item being clicked

      \param index      item clicked
      \param which      which part of it was clicked (e_point) */
   void slotItemClicked (const QModelIndex &index, int which);

   /** show information about a page in the status bar */
   void slotShowInfo (const QModelIndex &index);

   /** the user has moved pages in the strip: put the stack's pages in
       that order, with the marks of those to be removed going with them

      \param rows  the rows of the pages moved
      \param dest  the row they go before, or the number of rows for last */
   void slotPagesMoved (const QList<int> &rows, int dest);

   /** stacks from the stack view have been dropped in the strip: put
       them into the stack shown, as pages

      \param names  the filename of each stack
      \param dest   the row they go before, or the number of rows for last */
   void slotStacksDropped (const QStringList &names, int dest);

   /** files from another program have been dropped in the strip: add
       them to the stack shown, as pages

      \param paths  the path of each file
      \param dest   the row they go before, or the number of rows for last */
   void slotFilesDropped (const QStringList &paths, int dest);

   /** a stack's pages have a new order: if it is the stack shown, move
       its pages to match, keeping what is known about each

      \param stack  the stack (in the Desktopmodel)
      \param order  the old number of each page, in its new place */
   void slotPagesReordered (const QModelIndex &stack,
                            const QVector<int> &order);

   /** a page's properties have changed: if it is in the stack shown,
       show whether it is the cover

      \param stack    the stack (in the Desktopmodel)
      \param pagenum  the page, from 0 */
   void slotPagePropsChanged (const QModelIndex &stack, int pagenum);

   /** reset the view and model so no pages are shown. Also existing page
       will be committed */
   void slotReset (void);

   /** handle a message that the current scan stack is being committed */
   void slotCommitScanStack (void);

protected:
   /** update the viewport to allow a change of page or scale

      \param update_scale  the scale has changed, or the pixmap needs regeneration for some other reason
      \param force_smoothing   force smoothing regardless of the setting
      \param delay_smoothing   rather than setting a timer to smooth immediately after this this call,
                                 delay it for 300ms */
   void updateViewport (bool update_scale = false, bool force_smoothing = false, bool delay_smoothing = false);

   //! draw @p small, the page scaled to the pixmap, into the pixmap
   void drawScaled (const QImage &small);

   /** scale the page smoothly to @p size in the background, and draw it
       once done, unless the page has been drawn again meanwhile */
   void smoothLater (QSize size);

   /** clear the viewport so that it shows no image */
   void clearViewport (void);

   /** sets the page size to use for the page images. The grid size is set
       to slightly larger than this also

      \param size    max size of each page image */
   void setPagesize (QSize size);

   /** revert to the mode we were in before we started scanning */
   void revertMode (void);

   /** change the view mode of the widget */
   void setMode (e_mode mode);

   /** Give the list of pages and the preview their first-run shares for a
       mode which has no sizes saved. The shares wait for a width if there
       is none yet */
   void defaultSplit (e_mode mode);

   //! apply a first-run share which was waiting for a width
   void resizeEvent (QResizeEvent *event) override;

   /** \returns the name of a mode, for the log */
   static const char *modeStr (e_mode mode);

   /** toggle the remove flag on a page */
   void toggleRemove (const QModelIndex &index);

   /** commit any changes to the current stack */
   void commit (void);

protected slots:
   void slotNewScale (double scale, bool delay_smoothing);
   void updateWindow (void);
   void slotDelayedUpdate (void);
   void slotCropTool (bool on);
   void slotCropFit (void);
   void slotCropFull (void);
   void slotCropPage (void);
   void slotCropAll (void);
   void slotCropEach (void);
   void slotCropCancel (void);

   /** stop cropping and make the part marked the stack's cover, or the
       whole page if nothing less is marked */
   void slotSetCover (void);

   //! stop the page chosen from the page list's menu being the cover
   void slotClearCover (void);

   //! show all of the page chosen in the page list's menu, with undo
   void slotUncropPage (void);

   //! show the menu for the page in the page list at @p pos
   void slotPageMenu (const QPoint &pos);
   void slotZoomFit (void);
   void slotZoomOrig (void);
   void slotZoomIn (void);
   void slotZoomOut (void);
   void slotZoom (void);

   void slotNewScale (int new_scale);

   /** display a new page in the preview window */
   void slotPreviewPage (const QModelIndex &ind);

   //! show an image of the page shown, made for display, as it comes
   void slotPageView (const QModelIndex &stack, int pagenum,
                      const QImage &image);

   /** called when there is a new scaled image for the page currently being
       scanned

      \param image           image fragment
      \param scaled_linenum  destination start line for this fragment
      \param pagenum         which page this fragment belongs to
      \param surface         size of the whole scaled page */
   void slotNewScaledImage (const QImage &image, int scaled_linenum,
                            int pagenum, const QSize &surface);

   /** called when we are beginning to scan a new page. We display it and
       monitor progress with calls we receive to slotNewScaledImage() */
   void slotBeginningPage (void);

   /** save changes to a paper stack */
   void slotSave (void);

   /** revert paper stack to original state */
   void slotRevert (void);

   /** handle a stack being changed - if it is the one we are previewing then
       we need to update our view

       \param from   start index of stack that changed
       \param to     end index of stack that changed */
   void slotStackChanged (const QModelIndex &from, const QModelIndex &to);

   /** slot to change mode according to the sender tool button */
   void slotChangeMode (bool selected);

   /** slot to handle annotation text being changed. We mark the stack as
       modified */
   void slotAnnotChanged (void);

   /** flip between horizontal and vertical view for OCR */
   void ocrFlipView (void);

   /** run ocr on a page. This produces some text */
   void ocrPage (void);

   /** clear the ocr text */
   void ocrClear (void);

   /** copy the ocr test to the clipboard */
   void ocrCopy (void);

   /** rotate the current page image right 90 degrees */
   void slotRotateRight (void);

   /** rotate the current page image left 90 degrees */
   void slotRotateLeft (void);

   /** flip the current page image horizontally */
   void slotFlipHorizontal (void);

   /** flip the current page image vertically */
   void slotFlipVertical (void);

public:
   QAction *_returnToDesktop;

private:
   /** update the 'enabled' status of the toolbar icons */
   void updatePagetools (void);

   /** update the annotation text editor with text from the stack */
   void updateAttr (void);

   /** show the facts kept with the stack shown in the info form, which is
       greyed out for a stack which cannot keep any */
   void loadFacts ();

   //! the facts about the document, as they are in the info form's boxes
   Docfacts factsShown () const;

   //! put facts about the document in the info form's boxes
   void showFacts (const Docfacts &facts);

   /** keep the facts in the info form with the stack shown, if any was
       changed there, as a step which can be undone; then show what was
       kept, since a fact which is not in its form is dropped */
   void saveFacts ();

   /** update the ocr text editor with text from the current page */
   void updateOcrText (void);

public slots:
   /** a page has been read in the background; show its text if it is
       the page being shown

      \param file     the stack
      \param pagenum  the page, from 0 */
   void slotPageRead (File *file, int pagenum);

private:
   /** work out where a drop among the pages shown goes

      \param dest      the row dropped before, or the number of rows
      \param contents  returns the model the stack shown is in
      \param sindex    returns the stack shown, in that model
      \param pagenum   returns the page of it the drop goes before, or its
                       number of pages to go last
      \returns true if a stack is shown which is not being scanned into */
   bool stackForDrop (int dest, Desktopmodel *&contents, QModelIndex &sindex,
                      int &pagenum);

private:
   //! create the buttons shown while cropping
   void createCropBar (void);

   //! the part of the page with something on it, as proportions of _image
   QRectF contentArea (void) const;

   //! the part of the page marked, as proportions of the page
   QRectF markedArea (void) const;

   /** where a part of the page is, as proportions of _image: the
       opposite of markedArea()

      \param area  the part, as proportions of the page */
   QRectF shownArea (const QRectF &area) const;

   /** show a cropped page whole while cropping it, so that the crop can
       grow as well as shrink

      \param ind  source model index of the stack
      \returns true if the page is shown whole, false if it is not
               cropped, or cannot be cropped afresh */
   bool showWhole (const QModelIndex &ind);

   //! the crop of the page shown whole, as proportions of the page
   QRectF wholeCrop (void) const;

   /** the menu for a page in the page list

      \param index  the page, in the page list
      \returns the menu, for the caller to delete, or NULL if there is
               nothing to offer for the page */
   QMenu *pageMenu (const QModelIndex &index);

   /** stop cropping and crop a page, or every page

      \param pagenum  page to crop, or -1 for every page
      \param area     as for Desktopmodel::cropPage() */
   void cropTo (int pagenum, const QRectF &area);

   QScrollArea *_page;
   const QAbstractItemModel *_model;   // model containing the stacks
   QPersistentModelIndex _index;        // index of current stack displayed
/*   struct Desk *_desk;
   struct file_info *_file;*/
   QPixmap _pixmap;
   QImage _image;
   int _pagenum;             //!< current page number being displayed
   int _start;             //!< start page to show
   int _count;             //!< number of pages to shoe
   bool _smoothing;          //!< true to display with smoothing
   double _scale;           //!< display scale
   /** the number of pixels along its longest side an image of a page of
       @p trueSize needs at the scale shown, rounded up to one of a few
       sizes, or 0 if only the page itself will do */
   int viewPixels (const QSize &trueSize) const;

   /** ask for an image of the page shown, made for display, if that is
       worth it; true if it is on its way */
   bool askForView (Desktopmodel *contents, const QModelIndex &sindex);

   /** the page's true size over the size of _image, which is more than
       1 while an image of a remote page made for display stands in for
       the page itself */
   double _imageScale = 1.0;
   QSize _page_size;          //!< size of the page, as _image may be padded
   QFrame *_crop_bar;         //!< the buttons shown while cropping
   QToolButton *_set_cover;   //!< in the crop bar: make the part the cover

   /** while the crop tool shows a cropped page whole, the page's crop, in
       the pixels of the whole page; else a null rectangle */
   QRect _crop_whole;
   QAction *_clear_cover;     //!< in the page list's menu: not the cover
   QAction *_uncrop;          //!< in the page list's menu: show it all
   QList<QShortcut *> _crop_keys;   //!< the keys which work while cropping
//    QGraphicsScene *_scene;
//    QGraphicsPixmapItem *_pitem;
//    QGraphicsView *_view;
   MyScrollArea *_area;
   int _subsys;         // display subsystem to use
   bool _too_big;      //!< true if the scaling is too big to use a pixmap

   /** timer used to handle updates */
   QTimer *_timer;

   /** counts each drawing of the page, so that a smooth one made in the
       background is only drawn if nothing has been drawn since */
   int _drawn = 0;

   /** true if a delayed update is set - we will update when the page is visible on screen */
   bool _delayed_update;

   /** delayed value for update_scale */
   bool _delayed_update_scale;

   /** delayed value for force_smooth */
   bool _delayed_force_smooth;

   /** size to use for pixmap */
   //QSize _pixmap_size;

   Pagetools *_tools;            //!< the toolbar
   Desktopmodelconv *_modelconv; //!< the model converter

   Pageview *_pageview;        //!< page viewer
   Pagemodel *_pagemodel;      //!< page model
   Pagedelegate *_pagedelegate; //!< page delegate
   int _scale_down;           //!< scale down to use 1/n
   int _rotate;               //!< clockwise rotation amount in degrees (0, 90, 180, 270)
   QStackedWidget *_stack;    //!< the stack widget which holds the splitter and text details
   QSplitter *_splitter;      //!< the splitter between page selector and preview
   QFrame *_textframe;        //!< frame containing text information
   e_mode _mode;              //!< which mode we are in (selection or move)
   bool _split_pending;       //!< a first-run share waits for a width
   QString _settings_base;    //!< base string for saving window settings
   bool _modified;            //!< true if we have modified the current stack
   bool _scanning;            //!< are we scanning?
   e_mode _prescan_mode;      //!< the mode we were using before we started scanning
   Ui_Pageattr *_pageattr;    //!< page attribute dialogue fields
   QPointer<QObject> _facts_model;  //!< the model whose facts are shown
   QMetaObject::Connection _facts_conn;  //!< hears of changes to its stacks
   bool _keeps_facts = false; //!< true if the stack shown can keep facts
   bool _facts_edited = false; //!< true if a fact is changed and not saved
   QSplitter *_ocr_split;     //!< ocr / image splitter
   QTextEdit *_ocr_edit;      //!< OCR text editor
   Ui_Ocrbar *_ocr_bar;       //!< OCR toolbar

   /** the OCR editor shows the words read from the page, rather than
       the stack's OCR annotation, so it is not saved as the annotation */
   bool _ocr_page = false;
   bool _committing;          //!< true if currently committing a stack

   //! what showing the current stack has read and written (see IoStats)
   IoMeasure _ioShow;
   bool _ioShowLogged = false;  //!< _ioShow has been logged
   };

#endif

