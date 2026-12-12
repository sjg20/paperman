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

#ifndef VIEWERWINDOW_H
#define VIEWERWINDOW_H

#include <QMainWindow>

class QAction;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPrinter;
class QSpinBox;
class QSplitter;
class QStackedWidget;
class QTimer;
class QToolButton;
class QWidget;

class Viewerdoc;
class Viewerpages;

/** A window showing one file's pages: a list of them down the side, the
    pages themselves to scroll through, and a bar to find text in them.

    It only shows the file: nothing in it changes the file. It can print
    the pages and save them as a PDF */
class Viewerwindow : public QMainWindow
   {
   Q_OBJECT

public:
   explicit Viewerwindow (QWidget *parent = nullptr);
   ~Viewerwindow ();

   /** show a file

      \param path   the file
      \returns true if it is shown; if not, the window says why */
   bool openFile (const QString &path);

   //! the file being shown, or empty
   QString path () const;

   /** show a file in a window which has been given nothing to show, or else
      in a new one, and bring it to the front

      \param path   the file
      \returns the window */
   static Viewerwindow *showFile (const QString &path);

   //! the file's pages and their images
   Viewerdoc *doc () const { return _doc; }

   //! the pages, as shown
   Viewerpages *pages () const { return _pages; }

   //! the list of pages down the side
   QListWidget *thumbs () const { return _thumbs; }

   //! show the bar to find text, ready for typing
   void showFind ();

   //! look for text, as if typed in the bar
   void find (const QString &text);

   //! go to the next place the text is found, or the one before
   void findNext ();
   void findPrevious ();

   /** print the pages to a printer which has been set up

      \param printer  the printer
      \param from     the first page, from 0
      \param to       the last page
      \returns true if every page was printed */
   bool printTo (QPrinter *printer, int from, int to);

   //! a line saying what was found, as shown in the bar
   QString findStatus () const;

protected:
   void closeEvent (QCloseEvent *event) override;
   void dragEnterEvent (QDragEnterEvent *event) override;
   void dropEvent (QDropEvent *event) override;
   void keyPressEvent (QKeyEvent *event) override;

private slots:
   void chooseFile ();
   void print ();
   void saveAsPdf ();
   void showProperties ();
   void showAbout ();
   void toggleFullScreen ();
   void pageChanged (int page);
   void pageEntered ();
   void zoomChosen (int index);
   void zoomTyped ();
   void showZoom ();
   void thumbChosen ();
   void thumbsScrolled ();
   void thumbRendered (int page, int kind);
   void findTyped ();
   void findFound ();
   void hideFind ();

private:
   void setupActions ();
   void setupToolbar ();
   QWidget *setupFindBar ();
   void fillThumbs ();
   void setOpen (bool open);
   void updateTitle ();
   void showMessage (const QString &text);

   Viewerdoc *_doc;
   Viewerpages *_pages;
   QListWidget *_thumbs;
   QSplitter *_split;
   QStackedWidget *_stack;      //!< the pages, or a message instead
   QLabel *_message;

   QToolButton *_sidebar_btn;
   QLineEdit *_page_edit;
   QLabel *_page_count;
   QComboBox *_zoom;

   QWidget *_find_bar;
   bool _asked = false;         //!< a file has been given to show
   QLineEdit *_find_edit;
   QLabel *_find_status;
   QTimer *_find_timer;
   bool _find_moved = false;    //!< the user has moved through the places

   QAction *_act_open;
   QAction *_act_print;
   QAction *_act_pdf;
   QAction *_act_props;
   QAction *_act_guide;   //!< opens the user guide at the viewer's page
   QAction *_act_find;
   QAction *_act_zoom_in;
   QAction *_act_zoom_out;
   QAction *_act_fit_width;
   QAction *_act_fit_page;
   QAction *_act_actual;
   QAction *_act_rot_left;
   QAction *_act_rot_right;
   QAction *_act_sidebar;
   QAction *_act_full;
   QList<QAction *> _need_file;  //!< actions which need a file open
   };

/** Shows the files macOS asks the program to open, as when one is opened
    in the Finder. macOS sends those as events rather than naming them on
    the command line. Install it on the application */
class Viewerfileopen : public QObject
   {
   Q_OBJECT

public:
   using QObject::QObject;

protected:
   bool eventFilter (QObject *watched, QEvent *event) override;
   };

#endif
