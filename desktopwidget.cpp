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

#include <memory>

#include <assert.h>

#include "blockwatch.h"
#include "backendstats.h"

#include <QtGui>
#include <QCheckBox>
#include <QDialog>
#include <QEventLoop>
#include <QPointer>
#include <QtConcurrent>
#include <QFutureWatcher>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>
#include <QPushButton>
#include <QFrame>
#include <QLineEdit>
#include <QKeyEventTransition>
#include <QStateMachine>
#include <QState>
#include <QMenu>
#include <QMessageBox>
#include <QSettings>
#include <QItemSelectionModel>
#include <QStackedWidget>
#include <QToolBar>
#include <QToolButton>

#include "help.h"
#include "qapplication.h"
#include "qcursor.h"
#include "qdir.h"
#include "qfileinfo.h"
#include "qpointer.h"
#include "qinputdialog.h"
#include "qevent.h"
#include "qsplitter.h"
#include "qtimer.h"
#include <QPixmap>

#include "err.h"

#include "desktopdelegate.h"
#include "desktopdetails.h"
#include "desktopmodel.h"
#include "desktopview.h"
#include "desktopundo.h"
#include "desktopwidget.h"
#include "dirmodel.h"
#include "dirview.h"
#include "folderlist.h"
#include "foldersel.h"
#include "op.h"
#include "assistant.h"
#include "askpane.h"
#include "foldersdialog.h"
#include "localasksource.h"
#include "namesdialog.h"
#include "backgroundwork.h"
#include "splitdialog.h"
#include "desk.h"
#include "file.h"
#include "ocrpage.h"
#include "ocr.h"
#include "mainwidget.h"
#include "ocrreader.h"
#include "ocrtess.h"
#include "searchindex.h"
#include "mainwindow.h"
#include "maxview.h"
#include "pagewidget.h"
#include "remoteasksource.h"
#include "remotebackend.h"
#include "senddialog.h"
#include "utils.h"
#include "ui_search.h"

/* Calls a function when the widget it watches is clicked */
class ClickFilter : public QObject
{
public:
   ClickFilter(QObject *parent, std::function<void()> clicked)
      : QObject(parent), _clicked(clicked) {}

protected:
   bool eventFilter(QObject *, QEvent *e) override
   {
      if (e->type() != QEvent::MouseButtonRelease)
         return false;
      _clicked();
      return true;
   }

private:
   std::function<void()> _clicked;
};


Desktopwidget::Desktopwidget (QWidget *parent)
      : QSplitter (parent)
   {
   _act_duplicate = nullptr;
   _assistant = nullptr;
   _showing_imports = false;
   _model = new Dirmodel ();
//    _model->setLazyChildCount (true);
   _dir = new Dirview (this);

   _dir_proxy = new Dirproxy();
   _dir_proxy->setSourceModel(_model);
   _dir->setModel(_dir_proxy);

   _contents = new Desktopmodel (this);
   _contents->setDirmodel(_model);

   _toolbar = new Toolbar();

   /* A network-activity indicator, which the main window shows on the
    * right of its status bar (see netStatus()).  It starts in the
    * toolbar, though not in its layout, since a child of this splitter
    * would become one of its panes */
   _netStatus = new QLabel(_toolbar);
   _netStatus->setObjectName("netStatus");
   _netStatus->setVisible(false);
   _netStatus->setContentsMargins(4, 0, 4, 0);
   _netStatus->setTextFormat(Qt::RichText);

   // a click shows the details, kept up to date
   _netStatus->setCursor(Qt::PointingHandCursor);
   _netStatus->installEventFilter(new ClickFilter(_netStatus, [this]() {
      showNetDetails();
   }));

   /* Throttle: BackendStats emits changed() on every request +
    * every byte boundary, which can be many times per second
    * during thumbnail bursts.  Repainting a rich-text QLabel on
    * each one is wasted work.  Cap at one update per second. */
   _netStatusTimer = new QTimer(this);
   _netStatusTimer->setSingleShot(true);
   _netStatusTimer->setInterval(1000);
   connect(_netStatusTimer, &QTimer::timeout,
           this, &Desktopwidget::flushNetStatus);
   connect(_model->stats(), &BackendStats::changed,
           this, &Desktopwidget::scheduleNetStatusUpdate);

   connect(_toolbar->pPrev, SIGNAL(clicked()), this, SLOT(pageLeft()));
   connect(_toolbar->pNext, SIGNAL(clicked()), this, SLOT(pageRight()));
   connect(_toolbar->prev, SIGNAL(clicked()), this, SLOT(stackLeft()));
   connect(_toolbar->next, SIGNAL(clicked()), this, SLOT(stackRight()));

   // transform the selected stacks (the rotate/flip menu shortcuts
   // share these handlers in Mainwidget)
   connect(_toolbar->rleft, &QPushButton::clicked,
           this, [this]() { _main->rotate(-90); });
   connect(_toolbar->rright, &QPushButton::clicked,
           this, [this]() { _main->rotate(90); });
   connect(_toolbar->hflip, &QPushButton::clicked,
           this, [this]() { _main->flip(true); });
   connect(_toolbar->vflip, &QPushButton::clicked,
           this, [this]() { _main->flip(false); });

   connect(_toolbar->pressed_esc, SIGNAL(triggered()),
           this, SLOT(resetFilter()));
   connect(_toolbar->cancelFilter, SIGNAL(clicked()),
           this, SLOT(resetFilter()));

   connect(_toolbar->match, SIGNAL(textChanged(const QString&)),
           this, SLOT(matchChange(const QString &)));
   _toolbar->match->installEventFilter (this);
   // Use palette colours so the filter input stays readable in dark themes.
   _toolbar->match->setStyleSheet (
      "QLineEdit { background: palette(base); color: palette(text); }");

   QWidget *group = new QWidget(this);

   _view = new Desktopview (group);
   QVBoxLayout *lay = new QVBoxLayout (group);
   lay->setContentsMargins (0, 0, 0, 0);
   lay->setSpacing (2);
   /* don't let the toolbar's many buttons set a minimum width for the
      desktop pane, since that would squeeze the folder tree out of the
      splitter; the toolbar just clips if space is really short */
   _toolbar->setSizePolicy (QSizePolicy::Ignored, QSizePolicy::Fixed);
   lay->addWidget (_toolbar);

   _details = new Desktopdetails (group);
   _views = new QStackedWidget (group);
   _views->addWidget (_view);
   _views->addWidget (_details);
   lay->addWidget (_views);

   connect (_view, SIGNAL (itemPreview (const QModelIndex &, int, bool)),
         this, SLOT (slotItemPreview (const QModelIndex &, int, bool)));
   connect(_view, SIGNAL(escapePressed()), this, SLOT(exitSearch()));
   connect(_view, SIGNAL(newSelection()), this, SLOT(updateActions()));

   _contents_proxy = new Desktopproxy (this);
   _contents_proxy->setSourceModel (_contents);
   _view->setModel (_contents_proxy);
//    printf ("contents=%p, proxy=%p\n", _contents, _proxy);

   // set up the model converter
   _modelconv = new Desktopmodelconv (_contents, _contents_proxy);

   // setup another one for Desktopmodel, which only allows assertions
   _modelconv_assert = new Desktopmodelconv (_contents, _contents_proxy, false);

   _view->setModelConv (_modelconv);
   _details->follow (_view);
   connect (_details, &Desktopdetails::popupMenu, this,
            &Desktopwidget::slotPopupMenu);
   connect (_details, &Desktopdetails::stackOpened, this,
            &Desktopwidget::openStack);
   connect (_details, &Desktopdetails::escapePressed, this,
            &Desktopwidget::exitSearch);
   showDetails (QSettings ().value ("desktop/details").toBool ());

   /* the count beside the Find box follows the selection, and the stacks
      as they come, go and are renamed */
   connect (_view->selectionModel (), &QItemSelectionModel::selectionChanged,
            this, &Desktopwidget::showFindCount);
   connect (_contents_proxy, &QAbstractItemModel::rowsInserted,
            this, &Desktopwidget::showFindCount);
   connect (_contents_proxy, &QAbstractItemModel::rowsRemoved,
            this, &Desktopwidget::showFindCount);
   connect (_contents_proxy, &QAbstractItemModel::dataChanged,
            this, &Desktopwidget::showFindCount);
   connect (_contents_proxy, &QAbstractItemModel::modelReset,
            this, &Desktopwidget::showFindCount);

   _contents->setModelConv (_modelconv_assert);

   _delegate = new Desktopdelegate (_modelconv, this);
   _view->setItemDelegate (_delegate);

   /* facts offered with a name go with the name if it is accepted, which
      the view sees to before this; either way they lapse when the name box
      closes */
   connect (_delegate, &QAbstractItemDelegate::closeEditor, this,
            &Desktopwidget::nameBoxClosed);
   connect (_delegate, SIGNAL (itemClicked (const QModelIndex &, int)),
         this, SLOT (slotItemClicked (const QModelIndex &, int)));
   connect (_delegate, SIGNAL (itemPreview (const QModelIndex &, int, bool)),
         this, SLOT (slotItemPreview (const QModelIndex &, int, bool)));
   connect (_delegate, SIGNAL (itemDoubleClicked (const QModelIndex &)),
      this, SLOT (openStack (const QModelIndex &)));

   connect (_contents,
            SIGNAL (pageContentChanged (const QModelIndex &, int)),
            this, SLOT (slotPageContentChanged (const QModelIndex &, int)));
   connect (_contents, SIGNAL (undoChanged ()),
      this, SIGNAL (undoChanged ()));
   connect (_contents, SIGNAL (dirChanged (QString&, QModelIndex&)),
      this, SLOT (slotDirChanged (QString&, QModelIndex&)));
   connect (_contents, &Desktopmodel::deskListed,
            this, &Desktopwidget::slotDeskListed);
   connect (_contents, SIGNAL (beginningScan (const QModelIndex &)),
      this, SLOT (slotBeginningScan (const QModelIndex &)));
   connect (_contents, SIGNAL (endingScan (bool)),
      this, SLOT (slotEndingScan (bool)));
   connect (_contents, &Desktopmodel::stackJoined,
            this, &Desktopwidget::slotStackJoined);
   connect (_contents, SIGNAL(updateRepositoryList (QString &, bool)),
            this, SLOT(slotUpdateRepositoryList (QString &, bool)));

    // position the items when the model is reset, otherwise things
    // move and look ugly for a while
    connect (_contents, SIGNAL (modelReset ()), _view, SLOT (setPositions ()));
    connect (_contents, &Desktopmodel::serverStepsDone, this,
             &Desktopwidget::serverStepsDone);

   createPage();

   // and when there are no selected items
   connect (_view, SIGNAL (pageLost()), _page, SLOT (slotReset ()));

   _main = static_cast<Mainwidget *>(parent);

   // setup the preview timer
   _timer = new QTimer ();
   _timer->setSingleShot (true);
   connect (_timer, SIGNAL(timeout()), this, SLOT(updatePreview()));

   connect (_dir, SIGNAL (clicked (const QModelIndex&)),
            this, SLOT (dirSelected (const QModelIndex&)));
   connect (_dir, SIGNAL (activated (const QModelIndex&)),
            this, SLOT (dirSelected (const QModelIndex&)));
   connect (_model, SIGNAL(droppedOnFolder(const QMimeData *, QString &)),
            this, SLOT(slotDroppedOnFolder(const QMimeData *, QString &)));

   /* notice when the current directory is fully displayed so we can handle
      any pending action */
   connect (_contents, SIGNAL (updateDone()), this, SLOT (slotUpdateDone()));

   // connect signals from the directory tree
   connect (_dir->_search, SIGNAL(triggered()), this, SLOT(searchInFolders()));
   connect (_dir->_new, SIGNAL (triggered ()), this, SLOT (newDir ()));
   connect (_dir->_rename, SIGNAL (triggered ()), this, SLOT (renameDir ()));
   connect (_dir->_delete, SIGNAL (triggered ()), this, SLOT (deleteDir ()));
   connect (_dir->_refresh, SIGNAL (triggered ()), this, SLOT (refreshDir ()));
   connect (_dir->_add_recent, SIGNAL (triggered ()), this,
            SLOT (addToRecent ()));
   connect (_dir->_add_repository, SIGNAL (triggered ()), this,
            SLOT (slotAddRepository ()));
   connect (_dir->_remove_repository, SIGNAL (triggered ()), this,
            SLOT (slotRemoveRepository ()));
   connect(_dir->_refresh_cache, SIGNAL(triggered ()), this,
           SLOT(slotRefreshCache()));

   connect(_toolbar->exitSearch, SIGNAL(clicked()), this, SLOT(exitSearch()));

   setStretchFactor(indexOf(_dir), 0);

   QList<int> size;

   /* the page view has set the sizes of its mode, if it has any: those
      saved at the last exit may be another mode's, so are only for when
      this one has none yet. Without either, the default waits for the
      window to have its size (see showEvent()) */
   int mode = _page->mode ();

   if (!getSettingsSizes (QString ("desktopwidget/mode%1/").arg (mode), size))
      {
      _default_mode = mode;
      if (getSettingsSizes ("desktopwidget/", size))
         {
         setSizes (size);
         _default_mode = -1;
         }
      }

   connect (_view, SIGNAL (popupMenu (QModelIndex &)),
         this, SLOT (slotPopupMenu (QModelIndex &)));

   // allow top level to see our view messages
   connect (_view, SIGNAL (newContents (QString)), this, SIGNAL (newContents (QString)));

   addActions();

   /* unfortunately when we first run maxview it starts with the main window
      un-maximised. This means that scrollToLast() doesn't quite scroll far
      enough for the maximised view which appears soon afterwards. As a hack
      for the moment, we do another scroll 1 second after starting up */
   QTimer::singleShot(1000, _view, SLOT (scrollToLast()));
   }

void Desktopwidget::showEvent (QShowEvent *event)
   {
   QSplitter::showEvent (event);
   if (_default_mode != -1)
      defaultSizes (_default_mode);
   }


/* On a first run, give the stacks most of the room when selecting, and
   leave the page pane enough to show a page whole beside its list of
   pages. When moving pages about, the pages are the point, so give them
   more of it, and when watching them scanned, most of it.

   This waits until there is a width: before the splitter has one, the
   sizes given are not shared out as asked, but the first panes get their
   least and the last all the rest */
void Desktopwidget::defaultSizes (int mode)
   {
   int w = width ();

   _default_mode = mode;
   if (count () != 3 || w <= 0)
      return;
   _default_mode = -1;
   if (mode == Pagewidget::Mode_move)
      setSizes ({w * 12 / 100, w * 34 / 100, w * 54 / 100});
   else if (mode == Pagewidget::Mode_scan)
      setSizes ({w * 12 / 100, w * 14 / 100, w * 74 / 100});
   else
      setSizes ({w * 12 / 100, w * 45 / 100, w * 43 / 100});
   }


void Desktopwidget::createPage(void)
   {
   _page = new Pagewidget (_modelconv, "desktopwidget/", this);
   _page->setSmoothing (false);

   // allow top level to see our preview messages
   connect (_page, SIGNAL (newContents (QString)), this, SIGNAL (newContents (QString)));
   connect (_page, &Pagewidget::droppedIntoStack, _view,
            &Desktopview::cancelHeldPreview);

   connect (_page, SIGNAL (modeChanging (int, int)),
      this, SLOT (slotModeChanging (int, int)));

   _page->init ();

   // alert the page widget whenever a new page is finished scanning
   connect (_contents, SIGNAL (newScannedPage (const QString &, bool, int)),
      _page, SLOT (slotNewScannedPage (const QString &, bool, int)));

   // alert the page widget whenever we start to scan a new page
   connect (_contents, SIGNAL (beginningPage ()),
      _page, SLOT (slotBeginningPage ()));

   // and when we have a new preview image fragment for the page being scanned
   connect (_contents, SIGNAL (newScaledImage (const QImage &, int, int, const QSize &)),
      _page, SLOT (slotNewScaledImage (const QImage &, int, int, const QSize &)));

   // and when we change a stack
   connect (_contents, SIGNAL (dataChanged (const QModelIndex &, const QModelIndex &)),
      _page, SLOT (slotStackChanged (const QModelIndex &, const QModelIndex &)));

   // and when we delete any stacks
   connect (_contents, SIGNAL (rowsRemoved (const QModelIndex &, int, int)),
      _page, SLOT (slotReset ()));

   // and when we want to commit the stack
   connect (_contents, SIGNAL (commitScanStack ()),
      _page, SLOT (slotCommitScanStack ()));

   /* once the user has done with a scanned stack, such as by deciding which
      blank pages go, one waiting to be kept as a PDF becomes one; this may
      come as a row goes, so wait until that is over */
   connect (_page, &Pagewidget::stackCommitted, this, [this] () {
      QTimer::singleShot (0, this, &Desktopwidget::convertScans);
   });
   connect (_contents, &Desktopmodel::scanConverted, this,
            &Desktopwidget::scanConverted);

   connect (_contents, &Desktopmodel::pagesReordered, _page,
            &Pagewidget::slotPagesReordered);
   connect (_contents, &Desktopmodel::pagePropsChanged, _page,
            &Pagewidget::slotPagePropsChanged);
   }


void Desktopwidget::addActions(void)
   {
   // use translatable version of keys
   addAction (_act_duplicate, "&Duplicate", SLOT(duplicate ()), "Ctrl+D");
   addAction (_act_locate, "&Locate folder",  SLOT(locateFolder ()), "Ctrl+Shift+L");
   addAction (_act_delete, "D&elete stack",  SLOT(deleteStacks ()), "Delete");

   addAction (_act_stack, "&Stack", SLOT(stackPages()), "Ctrl+G");
   addAction (_act_unstack_page, "Unstack &page", SLOT(unstackPage()), "Ctrl+I");
   addAction (_act_unstack_all, "&Unstack all", SLOT(unstackStacks ()), "Ctrl+U");
   addAction (_act_reverse, "Re&verse pages", SLOT (reversePages ()), "Ctrl+R");
   addAction (_act_remove_odd, "Remove &odd pages", SLOT (removeOddPages ()),
              "Ctrl+Alt+O");
   addAction (_act_remove_even, "Remove &even pages",
              SLOT (removeEvenPages ()), "Ctrl+Alt+N");
   addAction (_act_rename_stack, "&Rename stack", SLOT(renameStack ()), "F2");  //"F2,Ctrl+R");
   addAction (_act_rename_page, "Re&name page", SLOT (renamePage ()), "Shift+F2");
   addAction (_act_suggest_name, "Su&ggest name", SLOT (suggestName ()),
              "Ctrl+F2");
   addAction (_act_suggest_split, "Spli&t into documents...",
              SLOT (suggestSplit ()), "Ctrl+Shift+U");
   addAction (_act_suggest_folder, "Suggest &folder...",
              SLOT (suggestFolder ()), "Ctrl+F3");
   addAction (_act_read_text, "Read te&xt (OCR)", SLOT (readText ()), "Ctrl+T");

   addAction (_act_duplicate_page, "Duplicate p&age", SLOT (duplicatePage ()), "Ctrl+Shift+I");
   addAction (_act_duplicate_max, "as &Max", SLOT (duplicateMax ()), "Ctrl+Shift+D");
   addAction (_act_duplicate_pdf, "as &PDF", SLOT (duplicatePdf ()), "Ctrl+Shift+P");
   //    addAction (_act_duplicate_tiff, "as &Tiff", SLOT (duplicateTiff ()), "Ctrl+Shift+T");
   addAction (_act_duplicate_odd, "&odd pages only", SLOT (duplicateOdd ()),
              "Ctrl+Shift+O");
   addAction (_act_duplicate_even, "&even pages only", SLOT (duplicateEven ()),
              "Ctrl+Shift+N");
   addAction (_act_duplicate_jpeg, "as &JPEG", SLOT (duplicateJpeg ()), "Ctrl+Shift+J");
   addAction (_act_unfold_booklet, "Unfold &booklet", SLOT (unfoldBooklet ()),
              "Ctrl+Shift+B");

   addAction (_act_email, "&Files", SLOT (email ()), "Ctrl+E");
   addAction (_act_email_pdf, "as &PDF", SLOT (emailPdf ()), "Ctrl+Shift+E");
   addAction (_act_email_max, "as &Max", SLOT (emailMax ()), "Ctrl+Alt+E");
   addAction (_act_copy, "&Copy as PDF", SLOT (copy ()), "Ctrl+C");
   addAction (_act_move, "&Move to folder",  SLOT(moveToFolder ()), "Ctrl+M");
//   addAction (_act_send, "&Send stacks", SLOT (send ()), "Ctrl+S");
//   addAction (_act_deliver_out, "&Delivery outgoing", SLOT (deliverOut ()), "");
   updateActions();
   }

Desktopwidget::~Desktopwidget ()
   {
   /* the preview's page view decodes on a thread of its own, reading the
      stacks of the model about to be deleted, so stop it first, as the
      main window does for its page view */
   _page->stopRendering ();
   delete _timer;
   delete _contents;
   delete _modelconv;
   delete _modelconv_assert;
   delete _dir;
   delete _dir_proxy;
   delete _model;
   }


void Desktopwidget::closing (void)
   {
   QList<int> size = sizes ();

   /* a change, or a scan, still on its way to a server would be lost,
      so let it get there first */
   _contents->finishOps (30000);

   setSettingsSizes ("desktopwidget/", size);
   _page->closing ();
   }

QList<err_info> Desktopwidget::addRepositories(const QStringList& dirs)
{
   QList<err_info> err_list;
   QSettings qs;
   err_info *err;

   int size = qs.beginReadArray ("repository");
   for (int i = 0; i < size; i++) {
      qs.setArrayIndex (i);
      QString path = qs.value ("path").toString ();

      /* a repository on a server is found by asking the server; one
         which was saved here by mistake would be taken for a folder */
      if (Dirmodel::isServerPath (path))
         continue;
      err = addDir (path, true);
      if (err)
         err_list << *err;
   }
   qs.endArray ();

   /* Add dirs for any arguments */
   foreach (auto dirName, dirs) {
      err = addDir(dirName);
      if (err)
         err_list << *err;
   }

   return err_list;
}


bool Desktopwidget::isAuthError(const QString &message)
{
   return message.contains("401")
       || message.contains("authentication", Qt::CaseInsensitive)
       || message.contains("credentials", Qt::CaseInsensitive)
       || message.contains("unauthorized", Qt::CaseInsensitive);
}


void Desktopwidget::addRemoteServer(const QUrl &baseUrl,
                         std::function<void (const QString &error)> done)
{
   _model->addRemoteRepository(baseUrl, [this, baseUrl, done](
                                           const QString &error) {
      if (!isAuthError(error)) {
         done(error);
         return;
      }

      /* No cached token, or the cached one expired (server restart
       * wipes the in-memory token store).  Ask for credentials and
       * retry, offering what the server allows besides a password.
       * This is the reply to a request, so the question must not be
       * waited for here: see askForCredentials() */
      RemoteBackend *probe = new RemoteBackend(baseUrl, this);

      probe->fetchStatus(this, [this, probe, baseUrl, done](
                                  const RemoteBackend::Result &) {
         QStringList features = probe->features();

         probe->deleteLater();
         askForCredentials(baseUrl, features, [this, baseUrl, done](
                              bool ok, const Credentials &creds) {
            if (!ok) {
               done(QStringLiteral("login cancelled"));
               return;
            }
            _model->loginToServer(baseUrl, creds.kind, creds.user,
                                  creds.code, creds.password,
                                  [this, baseUrl, done](
                                     const QString &err,
                                     const QString &recovery) {
               if (!err.isEmpty()) {
                  done(QString("login failed: %1").arg(err));
                  return;
               }
               auto carryOn = [this, baseUrl, done]() {
                  _model->addRemoteRepository(baseUrl, done);
               };
               if (recovery.isEmpty())
                  carryOn();
               else
                  showRecoveryCode(baseUrl, recovery, carryOn);
            });
         });
      });
   });
}


//! a password chosen with an invite or recovery code is at least this long
static const int kMinPassword = 8;


void Desktopwidget::askForCredentials(const QUrl &baseUrl,
      const QStringList &features,
      std::function<void (bool ok, const Credentials &creds)> done)
{
   /* The box is shown and this returns: the answer comes later, when a
      button is pressed.  A box which waits for its answer runs an event
      loop of its own, and this is called from the reply to a request,
      inside which a browser cannot run one */
   QDialog *dlg = new QDialog(this);
   auto kind = std::make_shared<Dirmodel::LoginKind>(
                  Dirmodel::LoginKind::Password);

   dlg->setObjectName("login");
   dlg->setAttribute(Qt::WA_DeleteOnClose);
   dlg->setWindowModality(Qt::WindowModal);
   dlg->setWindowTitle(QString("Log in to %1").arg(baseUrl.authority()));

   auto *userEdit = new QLineEdit(dlg);
   userEdit->setObjectName("user");
   userEdit->setPlaceholderText("username");
   auto *passEdit = new QLineEdit(dlg);
   passEdit->setObjectName("password");
   passEdit->setEchoMode(QLineEdit::Password);
   passEdit->setPlaceholderText("password");

   // for an invite code or the recovery code, with a new password
   auto *codeEdit = new QLineEdit(dlg);
   codeEdit->setObjectName("code");
   auto *newEdit = new QLineEdit(dlg);
   newEdit->setObjectName("newPassword");
   newEdit->setEchoMode(QLineEdit::Password);
   newEdit->setPlaceholderText(QString("at least %1 characters")
                                  .arg(kMinPassword));
   auto *againEdit = new QLineEdit(dlg);
   againEdit->setObjectName("again");
   againEdit->setEchoMode(QLineEdit::Password);
   auto *intro = new QLabel(dlg);
   intro->setObjectName("intro");
   intro->setWordWrap(true);
   auto *problem = new QLabel(dlg);
   problem->setObjectName("problem");
   problem->setWordWrap(true);
   problem->setStyleSheet("color: palette(link)");

   auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok
                                            | QDialogButtonBox::Cancel,
                                        dlg);
   Help::addButton(buttons, Help::Login);
   connect(buttons, &QDialogButtonBox::rejected, dlg, &QDialog::reject);

   auto *inviteBtn = new QPushButton("I have an invite code", dlg);
   inviteBtn->setObjectName("invite");
   inviteBtn->setFlat(true);
   auto *forgotBtn = new QPushButton("Forgot your password?", dlg);
   forgotBtn->setObjectName("forgot");
   forgotBtn->setFlat(true);
   auto *passwordBtn = new QPushButton("Log in with a password", dlg);
   passwordBtn->setObjectName("usePassword");
   passwordBtn->setFlat(true);
   auto *links = new QHBoxLayout;
   links->addWidget(inviteBtn);
   links->addWidget(forgotBtn);
   links->addWidget(passwordBtn);
   links->addStretch();

   auto *form = new QFormLayout(dlg);
   form->addRow(intro);
   form->addRow("User:", userEdit);
   form->addRow("Password:", passEdit);
   form->addRow("Code:", codeEdit);
   form->addRow("New password:", newEdit);
   form->addRow("Again:", againEdit);
   form->addRow(problem);
   form->addRow(links);
   form->addRow(buttons);

   bool canInvite = features.contains("invite");
   bool canRecover = features.contains("recover");

   // show the fields for one way of logging in
   auto show = [=](Dirmodel::LoginKind to) {
      bool password = to == Dirmodel::LoginKind::Password;
      auto row = [form](QWidget *field, bool visible) {
         field->setVisible(visible);
         if (QWidget *label = form->labelForField(field))
            label->setVisible(visible);
      };

      *kind = to;
      row(passEdit, password);
      row(codeEdit, !password);
      row(newEdit, !password);
      row(againEdit, !password);
      form->labelForField(codeEdit)->setProperty("text",
         to == Dirmodel::LoginKind::Invite ? "Invite code:"
                                           : "Recovery code:");
      intro->setText(to == Dirmodel::LoginKind::Invite
         ? "Enter the invite code you were given, and choose a password."
         : to == Dirmodel::LoginKind::Recover
         ? "Enter the recovery code you were given when you joined, and "
           "choose a new password. Other devices logged in with the old "
           "password will need the new one."
         : QString());
      intro->setVisible(!password);
      problem->clear();
      problem->setVisible(false);
      inviteBtn->setVisible(canInvite && to != Dirmodel::LoginKind::Invite);
      forgotBtn->setVisible(canRecover
                            && to != Dirmodel::LoginKind::Recover);
      passwordBtn->setVisible(!password);
      dlg->adjustSize();
   };
   connect(inviteBtn, &QPushButton::clicked, dlg,
           [show]() { show(Dirmodel::LoginKind::Invite); });
   connect(forgotBtn, &QPushButton::clicked, dlg,
           [show]() { show(Dirmodel::LoginKind::Recover); });
   connect(passwordBtn, &QPushButton::clicked, dlg,
           [show]() { show(Dirmodel::LoginKind::Password); });
   show(Dirmodel::LoginKind::Password);

   /* a new password is checked here, where it can be put right; with a
      password, a field left empty gives up, as before */
   connect(buttons, &QDialogButtonBox::accepted, dlg,
           [=]() {
      QString why;

      if (*kind != Dirmodel::LoginKind::Password) {
         if (userEdit->text().isEmpty() || codeEdit->text().isEmpty())
            why = "Please enter your name and the code.";
         else if (newEdit->text().size() < kMinPassword)
            why = QString("The password needs at least %1 characters.")
                     .arg(kMinPassword);
         else if (newEdit->text() != againEdit->text())
            why = "The two passwords are not the same.";
      }
      if (!why.isEmpty()) {
         problem->setText(why);
         problem->setVisible(true);
         return;
      }
      dlg->accept();
   });

   connect(dlg, &QDialog::finished, this,
           [=](int result) {
      Credentials creds;

      creds.kind = *kind;
      creds.user = userEdit->text();
      if (*kind == Dirmodel::LoginKind::Password) {
         creds.password = passEdit->text();
      } else {
         creds.code = codeEdit->text().trimmed();
         creds.password = newEdit->text();
      }
      done(result == QDialog::Accepted && !creds.user.isEmpty()
              && !creds.password.isEmpty(), creds);
   });
   dlg->open();
}


void Desktopwidget::showRecoveryCode(const QUrl &baseUrl, const QString &code,
                                     std::function<void ()> done)
{
   QDialog *dlg = new QDialog(this);

   dlg->setObjectName("recoveryCode");
   dlg->setAttribute(Qt::WA_DeleteOnClose);
   dlg->setWindowModality(Qt::WindowModal);
   dlg->setWindowTitle("Your recovery code");

   auto *text = new QLabel(QString(
      "Your papers on %1 are kept encrypted, and only your password opens "
      "them. If you forget it, this recovery code is the only way back: no "
      "one else can reset your password, not even whoever runs the server."
      "<br><br>Keep the code somewhere safe, such as printed out or in a "
      "password manager. It is not shown again.")
      .arg(baseUrl.authority().toHtmlEscaped()), dlg);
   text->setWordWrap(true);

   auto *codeLabel = new QLabel(code, dlg);
   codeLabel->setObjectName("code");
   codeLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
   codeLabel->setAlignment(Qt::AlignCenter);
   QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
   mono.setPointSizeF(mono.pointSizeF() * 1.4);
   codeLabel->setFont(mono);

   auto *copyBtn = new QPushButton("&Copy", dlg);
   copyBtn->setObjectName("copy");
   auto *saveBtn = new QPushButton("&Save to a file...", dlg);
   saveBtn->setObjectName("save");
   auto *kept = new QCheckBox("I have kept my recovery code safe", dlg);
   kept->setObjectName("kept");
   auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok, dlg);
   buttons->button(QDialogButtonBox::Ok)->setEnabled(false);

   connect(copyBtn, &QPushButton::clicked, dlg, [code]() {
      QGuiApplication::clipboard()->setText(code);
   });
   connect(saveBtn, &QPushButton::clicked, dlg, [dlg, code, baseUrl]() {
      QByteArray text = QString("Paperman recovery code for %1\n\n%2\n")
                           .arg(baseUrl.authority(), code).toUtf8();
#ifdef Q_OS_WASM
      // a browser has no folders to choose from, so it downloads the file
      Q_UNUSED(dlg);
      QFileDialog::saveFileContent(text, "paperman-recovery-code.txt");
#else
      QString path = QFileDialog::getSaveFileName(dlg,
                        "Save the recovery code",
                        QDir::homePath() + "/paperman-recovery-code.txt",
                        "Text files (*.txt)");
      QFile file(path);

      if (path.isEmpty())
         return;
      if (!file.open(QIODevice::WriteOnly | QIODevice::Text)
          || file.write(text) < 0)
         QMessageBox::warning(dlg, "Recovery code",
                              "The recovery code could not be saved to "
                              + path);
#endif
   });
   connect(kept, &QCheckBox::toggled,
           buttons->button(QDialogButtonBox::Ok), &QWidget::setEnabled);
   connect(buttons, &QDialogButtonBox::accepted, dlg, &QDialog::accept);

   // closing it some other way is taken as having seen it
   connect(dlg, &QDialog::finished, this, [done](int) { done(); });

   auto *row = new QHBoxLayout;
   row->addStretch();
   row->addWidget(copyBtn);
   row->addWidget(saveBtn);
   row->addStretch();
   auto *box = new QVBoxLayout(dlg);
   box->addWidget(text);
   box->addSpacing(8);
   box->addWidget(codeLabel);
   box->addLayout(row);
   box->addSpacing(8);
   box->addWidget(kept);
   box->addWidget(buttons);
   dlg->open();
}


static QString formatBytes(qint64 n)
{
   if (n < 1024)               return QString::number(n) + " B";
   if (n < 1024 * 1024)        return QString::number(n / 1024.0, 'f', 1) + " KB";
   if (n < 1024LL * 1024 * 1024)
                               return QString::number(n / (1024.0 * 1024), 'f', 1)
                                      + " MB";
   return QString::number(n / (1024.0 * 1024 * 1024), 'f', 2) + " GB";
}


//! how long a request waits before the status bar says so
static const qint64 kSlowWaitMs = 5000;

//! how long dirIndexLater() looks for a folder before giving up
static const qint64 kFindDirMs = 30000;

void Desktopwidget::scheduleNetStatusUpdate()
{
   /* Leading edge: first change in a quiet window updates the
    * label immediately and starts the throttle window.  Subsequent
    * changes during the window flip a dirty flag; flushNetStatus
    * picks up the final state when the timer fires. */
   if (_netStatusTimer && !_netStatusTimer->isActive()) {
      updateNetStatus();
      _netStatusTimer->start();
   } else {
      _netStatusDirty = true;
   }
}


void Desktopwidget::flushNetStatus()
{
   if (_netStatusDirty) {
      _netStatusDirty = false;
      updateNetStatus();
      _netStatusTimer->start();  // open another throttle window for the next burst
   }
}


/* Say how many requests of each kind are waiting, as "2 listings, 1 page",
   or an empty string if none */
static QString waitingKinds(BackendStats *s)
{
   static const char *const names[][2] = {
      {QT_TRANSLATE_NOOP("Desktopwidget", "listing"),
       QT_TRANSLATE_NOOP("Desktopwidget", "listings")},
      {QT_TRANSLATE_NOOP("Desktopwidget", "thumbnail"),
       QT_TRANSLATE_NOOP("Desktopwidget", "thumbnails")},
      {QT_TRANSLATE_NOOP("Desktopwidget", "page"),
       QT_TRANSLATE_NOOP("Desktopwidget", "pages")},
      {QT_TRANSLATE_NOOP("Desktopwidget", "upload"),
       QT_TRANSLATE_NOOP("Desktopwidget", "uploads")},
      {QT_TRANSLATE_NOOP("Desktopwidget", "change"),
       QT_TRANSLATE_NOOP("Desktopwidget", "changes")},
      {QT_TRANSLATE_NOOP("Desktopwidget", "other request"),
       QT_TRANSLATE_NOOP("Desktopwidget", "other requests")},
   };
   QStringList parts;

   for (int kind = 0; kind < BackendStats::KindCount; kind++) {
      int count = s->activeRequests(BackendStats::Kind(kind));

      if (count)
         parts << QString("%1 %2").arg(count).arg(
            QCoreApplication::translate("Desktopwidget",
                                        names[kind][count != 1]));
   }
   return parts.join(", ");
}


/* Say in full how the connection to a server is going, a line each: what
   is waiting, how quickly the server answers, what has failed, and
   whether other clients' changes come through */
QStringList Desktopwidget::connectionDetails(BackendStats *s)
{
   qint64 waitMs = s->longestWaitMs();
   QStringList tip;
   QString waiting = waitingKinds(s);

   tip << tr("Connected to %1").arg(s->url());
   if (waiting.isEmpty()) {
      tip << tr("Nothing waiting");
   } else {
      tip << tr("Waiting for %1, the longest for %2 s").arg(waiting)
                .arg(waitMs / 1000);
      if (s->bytesToCome() > 0)
         tip << tr("%1 still to come").arg(formatBytes(s->bytesToCome()));
      if (s->lengthsUnknown())
         tip << tr("%1 of unknown length").arg(s->lengthsUnknown());
   }
   if (s->responseMs() >= 0)
      tip << tr("The server answers in %1 ms").arg(s->responseMs());
   if (s->failing())
      tip << tr("The server is not answering: %1").arg(s->lastError());
   else if (s->failures())
      tip << tr("Requests which failed: %1, the last with: %2")
                .arg(s->failures()).arg(s->lastError());
   if (s->eventStreamsDown())
      tip << tr("Changes from other clients: not connected, trying "
                "again");
   else if (s->eventStreams())
      tip << tr("Changes from other clients: connected");
   tip << tr("Sent %1, received %2").arg(formatBytes(s->bytesSent()),
                                         formatBytes(s->bytesReceived()));
   return tip;
}


void Desktopwidget::refreshNetPopup()
{
   BackendStats *s = _model ? _model->stats() : nullptr;

   if (!_netPopup || !s)
      return;
   _netPopupText->setText(connectionDetails(s).join('\n'));
   _netPopup->adjustSize();

   // above the indicator, with their right-hand sides together
   QPoint corner = _netStatus->mapToGlobal(QPoint(_netStatus->width(), 0));

   _netPopup->move(corner - QPoint(_netPopup->width(), _netPopup->height()));
}


void Desktopwidget::showNetDetails()
{
   if (!_netPopup) {
      _netPopup = new QFrame(this, Qt::Popup);
      _netPopup->setObjectName("netDetails");
      _netPopup->setFrameShape(QFrame::StyledPanel);

      QVBoxLayout *lay = new QVBoxLayout(_netPopup);

      _netPopupText = new QLabel(_netPopup);
      _netPopupText->setTextInteractionFlags(Qt::TextSelectableByMouse);
      lay->addWidget(_netPopupText);

      // start the counts again, to see what something costs
      QPushButton *reset = new QPushButton(tr("&Reset counters"),
                                           _netPopup);
      QHBoxLayout *buttons = new QHBoxLayout;

      reset->setObjectName("reset");
      connect(reset, &QPushButton::clicked, this, [this]() {
         if (BackendStats *s = _model->stats())
            s->reset();
         updateNetStatus();
      });
      buttons->addStretch();
      buttons->addWidget(reset);
      lay->addLayout(buttons);
   }
   refreshNetPopup();
   _netPopup->show();
}


void Desktopwidget::updateNetStatus()
{
   if (!_netStatus || !_model)
      return;
   BackendStats *s = _model->stats();
   if (!s || s->url().isEmpty()) {
      _netStatus->setVisible(false);
      return;
   }

   /* ● green when idle, amber when one or more requests are in flight,
    * red when the server is not answering or the stream of changes
    * from other clients is down */
   int active = s->activeRequests();
   bool down = s->failing() || s->eventStreamsDown() > 0;
   QString colour = down ? "#d03030" : active ? "#cc8800" : "#0aaa3a";
   QString dot = QString("<span style='color:%1'>●</span>").arg(colour);
   QUrl url(s->url());
   QString host = url.host().isEmpty() ? s->url() : url.host();
   QString sep = QStringLiteral(" &nbsp;&nbsp; ");
   QString text;

   // what is waiting, and for how long, when anything is
   qint64 waitMs = s->longestWaitMs();

   if (active) {
      text += QString("⇅ %1").arg(active);
      if (s->bytesToCome() > 0)
         text += " · " + tr("%1 to come").arg(formatBytes(s->bytesToCome()));
      if (waitMs >= kSlowWaitMs)
         text += " · " + tr("waiting %1 s").arg(waitMs / 1000);
      text += sep;
   }
   text += QString("↑ %1%2↓ %3%2%4 %5")
           .arg(formatBytes(s->bytesSent()), sep,
                formatBytes(s->bytesReceived()), host.toHtmlEscaped(), dot);
   _netStatus->setText(text);

   // and the details, for a look, or in full on a click
   QStringList details = connectionDetails(s);

   _netStatus->setToolTip(details.join('\n') + "\n\n"
                          + tr("Click for the details, kept up to date"));
   if (_netPopup && _netPopup->isVisible())
      refreshNetPopup();
   _netStatus->setVisible(true);

   /* while anything is waiting, keep the time it has waited up to date,
      though nothing else changes */
   if (active) {
      _netStatusDirty = true;
      if (_netStatusTimer && !_netStatusTimer->isActive())
         _netStatusTimer->start();
   }
}

void Desktopwidget::slotModeChanging (int new_mode, int old_mode)
   {
//    qDebug () << "slotModeChanging" << new_mode << old_mode;

   // get the current sizes and save them
   if (old_mode != Pagewidget::Mode_none)
      {
      QList<int> size = sizes ();
      QString str = QString ("desktopwidget/mode%2/").arg (old_mode);

      setSettingsSizes (str, size);
      }

   if (new_mode != Pagewidget::Mode_none)
      {
      QList<int> size;
      QString str = QString ("desktopwidget/mode%2/").arg (new_mode);

      if (getSettingsSizes (str, size))
         setSizes (size);
      else
         defaultSizes (new_mode);
      }
   }


void Desktopwidget::slotStackJoined (const QModelIndex &sind)
   {
   QModelIndex ind = sind;

   // the view shows one folder, and this may be in another
   _modelconv->indexToProxy (ind.model (), ind);
   if (!ind.isValid () || ind.parent () != _view->rootIndex ())
      return;

   /* the stacks which went in are gone, leaving whichever stack was
      beside them as the current one: show the one they went into */
   _view->scrollTo (ind);
   _view->setSelectionRange (ind.row (), 1);

   /* if it was the current one already, nothing shows it again, and the
      page list was cleared when the stacks which went in were removed */
   _timer->stop ();
   _update_index = ind;
   slotItemPreview (ind, 0, true);
   }


/***************************** scanning *********************************/

void Desktopwidget::slotBeginningScan (const QModelIndex &sind)
   {
//    qDebug () << "slotBeginningScan";
   _modelconv->assertIsSource (0, &sind, 0);

   // convert to a proxy index, since that is what _view uses
   QModelIndex ind = sind;
   _modelconv->indexToProxy (ind.model (), ind);

   // scroll so the new stack is visible
   _view->scrollTo (ind);

   // select this new stack
   _view->setSelectionRange (ind.row (), 1);

   // advise the page widget that we are starting a scan
   _page->beginningScan (ind);
   }


void Desktopwidget::slotEndingScan (bool cancel)
   {
//    qDebug () << "slotEndingScan";
   _page->endingScan (cancel);
   }


void Desktopwidget::scanComplete (void)
   {
   _page->scanComplete ();
   convertScans ();
   }


void Desktopwidget::convertScans (void)
   {
   // the user may still be deciding which blank pages go
   if (_page->isModified ())
      return;

   QModelIndex shown;

   _follow_from.clear ();
   _follow_to = QModelIndex ();
   if (_page->getCurrentIndex (shown, true) && _contents->getFile (shown))
      _follow_from = _contents->getFile (shown)->pathname ();
   _main->complain (_contents->convertScans ());
   _follow_from.clear ();

   // a stack which was shown is shown again as its PDF
   QModelIndex to = _follow_to;

   _follow_to = QModelIndex ();
   _modelconv->indexToProxy (_contents, to);
   if (to.isValid ())
      {
      _view->setCurrentIndex (to);
      _page->showPages (to.model (), to, 0, -1, -1);
      }
   }


void Desktopwidget::scanConverted (const QString &from, const QModelIndex &to)
   {
   if (!_follow_from.isEmpty () && from == _follow_from)
      _follow_to = to;
   }


/***************************************************************************/

void Desktopwidget::addAction (QAction *&act, const char *text, const char *slot, const QString &shortcut,
      QWidget *parent, const char *image)
   {
   if (!parent)
      parent = _view;
   act = new QAction (tr (text), parent);
   if (!shortcut.isEmpty ())
      act->setShortcut (tr (shortcut.toLatin1()));
   if (image)
      {
      act->setIcon (utilIcon (image));
//       act->setIconSize(QSize(24, 24));
      act->setAutoRepeat (true);
      }
   parent->addAction (act);
   connect (act, SIGNAL (triggered()), this, slot);
   }


bool Desktopwidget::getCurrentFile (QModelIndex &index)
   {
   index = _view->getSelectedItem ();

   return index.isValid ();
   }


err_info *Desktopwidget::addDir (QString in_dirname, bool ignore_error)
   {
   err_info *err = NULL;

   QDir dir (in_dirname);

//    dirname = dir.absPath () + "/";
   QString dirname = dir.canonicalPath ();
   if (dirname.isEmpty ())
      {
      dirname = in_dirname;
      if (dirname.endsWith ("/"))
         dirname.chop (1);
      err = err_make (ERRFN, ERR_directory_not_found1,
                       qPrintable(dirname));
      }

   // Check that the dirname isn't overlapping another
   CALL (_model->checkOverlap (dirname, in_dirname));
   dirname += "/";

   QModelIndex index = _model->index (dirname, 0);

   if (index != QModelIndex ())
      return err_make (ERRFN, ERR_directory_is_already_present_as2,
                       qPrintable(in_dirname), qPrintable(dirname));
   else if (err && !ignore_error)
      ;
   else if (_model->addDir (dirname, ignore_error))
      {
      QModelIndex src_ind = _model->index(dirname);
      if (src_ind.isValid()) {
         index = _dir_proxy->mapFromSource(src_ind);
         selectDir(index);
      } else {
         err = err_make (ERRFN, ERR_directory_not_found1,
                        qPrintable(dirname));
      }
   } else
      err = err_make (ERRFN, ERR_directory_could_not_be_added1,
                       qPrintable(in_dirname));
   return err;
   }


void Desktopwidget::selectDir(const QModelIndex &target, bool forceChange)
   {
//    int count = _model->rowCount (QModelIndex ());

   /* use the second directory if there is nothing supplied, since the first
      is 'Recent items' */
   QModelIndex ind = target;

   if (ind == QModelIndex())
      ind = _dir_proxy->index(0, 0, QModelIndex());

   //QModelIndex src_ind = _dir_proxy->mapToSource(ind);
   //qDebug () << "Desktopwidget::selectDir" << _model->data(src_ind, Dirmodel::FilePathRole).toString ();
   _dir->setCurrentIndex(ind);
   _dir->setExpanded(ind, true);
    dirSelected(ind, false, forceChange);
   }

QString Desktopwidget::getSelectedPath()
{
   QModelIndex ind = _dir->currentIndex();
   QModelIndex src_ind = _dir_proxy->mapToSource(ind);
   QString path = _model->data(src_ind, Dirmodel::FilePathRole).toString();

   return path;
}

void Desktopwidget::slotDroppedOnFolder(const QMimeData *data, QString &dir)
   {
   QByteArray encodedData = data->data("application/vnd.text.list");
   QDataStream stream(&encodedData, QIODevice::ReadOnly);
   QStringList newItems;

   while (!stream.atEnd()) {
      QString text;
      stream >> text;
      newItems << text;
   }

   QModelIndexList list = _contents->listFromFilenames (newItems, _view->rootIndexSource ());

   dir += "/";
   QStringList sl;
   _contents->moveToDir (list, _view->rootIndexSource (), dir, sl);
//    event->acceptAction ();
   }


void Desktopwidget::renameDir ()
   {
   QString path = _dir->menuGetPath ();
   QString fullPath;
   bool ok;
   QString oldName = _dir->menuGetName ();
   QModelIndex index;

   index = _dir->menuGetModelIndex ();
   QModelIndex src_ind = _dir_proxy->mapToSource(index);
   if (_model->findIndex(src_ind) != -1)
      {
      QMessageBox::warning (0, "Paperman", "You cannot rename a root directory");
      return;
      }
   QString text = QInputDialog::getText(
            this, "Paperman", "Enter new directory name:", QLineEdit::Normal,
            oldName, &ok);
   if ( ok && !text.isEmpty() && text != oldName)
      {
      QDir dir;

      QModelIndex src_parent = _model->parent(src_ind);

//       if (!_model->setData (index, QVariant (text)))
      path.truncate (path.length () - oldName.length () - 1);
      fullPath = path + "/" + text;
      if (dir.rename (path + "/" + oldName, fullPath))
         {
         _model->recordFolder (Activity::A_folder_move, fullPath,
                               path + "/" + oldName);
         _model->refresh(src_parent);
         }
//          _dir->refreshItemRename (text);  // indicates current item has new children
      else
         QMessageBox::warning (0, "Paperman", "Could not rename directory");
      }
   }


void Desktopwidget::refreshDir()
   {
   QModelIndex index = _dir->menuGetModelIndex ();
   QModelIndex src_ind = _dir_proxy->mapToSource(index);

   // update the model with this new directory
   _model->refresh(src_ind);

   /* Now refresh the Desktopview  */
   QModelIndex sind = _contents->refresh(_path);

   QModelIndex ind = sind;
   _modelconv->indexToProxy(ind.model (), ind);
   _view->setRootIndex(ind);
   }


void Desktopwidget::addToRecent ()
   {
   QModelIndex index = _dir->menuGetModelIndex ();
   QModelIndex src_ind = _dir_proxy->mapToSource(index);

   // update the model with this new directory
   _model->addToRecent(src_ind);
   }

void Desktopwidget::updateSettings ()
   {
   // only the folders on this machine: a server lists its own
   const QStringList roots = _model->localRoots ();
   QSettings qs;

   qs.remove ("repository");
   qs.beginWriteArray ("repository");
   for (int i = 0; i < roots.size (); i++)
      {
      qs.setArrayIndex (i);
      qs.setValue("path", roots [i]);
      }
   qs.endArray ();
   }

void Desktopwidget::slotUpdateRepositoryList (QString &dirname, bool add_not_delete)
   {
   err_info *err = NULL;

   if (add_not_delete)
      err = addDir (dirname);
   else
      {
      QModelIndex index = _model->index (dirname, 0);

      if (index != QModelIndex ())
         {
         _contents->removeDesk (dirname);
         _model->removeDirFromList (index);
         _contents->resetDirPath ();
         }
      else
         qDebug () << "slotUpdateRepositoryList: Could not find dirname"
               << dirname << "in model index: ";
      }
   if (!_main->complain (err))
      updateSettings ();
   }

void Desktopwidget::slotAddRepository ()
   {
   QString dir = QFileDialog::getExistingDirectory(this,
        tr("Select folder to use as a new repository"));

   if (!dir.isEmpty ())
      _contents->addRepository (dir);
   }

void Desktopwidget::slotRemoveRepository ()
   {
   QString dir = _dir->menuGetPath ();

   _contents->removeRepository (dir);
   }

void Desktopwidget::slotRefreshCache()
{
   QModelIndex index = _dir->menuGetModelIndex();
   QModelIndex src_ind = _dir_proxy->mapToSource(index);

   Operation op ("Refreshing cache", 0, this);
   _model->refreshCacheFrom(src_ind, &op);
}

void Desktopwidget::deleteDir ()
   {
   QMessageBox::warning (0, "Paperman",
                         "Please use the file manager to delete files, then "
                         "use the refresh option here");
   return;
#if 0
   QString path = _dir->menuGetPath ();
   QString fullPath;
   int ok;
   QString oldName = _dir->menuGetName ();
   QModelIndex index = _dir->menuGetModelIndex ();
   QModelIndex src_ind = _dir_proxy->mapToSource(index);

   // find out how many files are in the directory
   QString str = _model->countFiles(src_ind, 10);

   ok = QMessageBox::question(
            this,
            tr("Confirmation -- Paperman"),
            tr("Do you want to delete directory %1 (which contains %2)?")
               .arg (path).arg (str),
            QMessageBox::Ok, QMessageBox::Cancel);
   if ( ok == QMessageBox::Ok)
      {
      printf ("delete dir\n");
      err_info *err;
      QDir dir;

      qDebug () << "remove dir" << _model->filePath(src_ind);
      err = _model->rmdir(src_ind);
      if (err)
          QMessageBox::warning (0, "Paperman", err->errstr);
      }
#endif
   }

QStringList Desktopwidget::findFolders(const QString& text, QString& dirPath,
                                       QStringList& missing)
{
   dirPath = getRootDirectory();
   if (dirPath.isEmpty())
      return QStringList();
   QModelIndex root = getRootIndex();

   Operation op ("Scanning folders", 0, this);
   QStringList found = _model->findFolders(text, dirPath, root, missing, &op);

   // suggest no folders to make on a server which cannot make them
   RemoteBackend *remote = dynamic_cast<RemoteBackend *>(
                              _model->backendForRoot(dirPath));

   if (remote && !remote->hasMakeFolders())
      missing.clear();
   return found;
}

bool Desktopwidget::fetchFolders(QObject *context,
                                 std::function<void(const QString &error)> done)
{
   QModelIndex root = getRootIndex();

   return root.isValid() && _model->fetchFolders(root, context, done);
}

bool Desktopwidget::makeFolderLater(const QString &path, QObject *context,
                                    std::function<void(const QString &)> done)
{
   return _model->mkdirLater(path, context, done);
}

void Desktopwidget::startSearch(const QString& path, const QString& match)
{
   nameSearchLater(path, match, [](bool) {});
}

void Desktopwidget::nameSearchLater(const QString& path, const QString& match,
                                    std::function<void(bool ok)> done)
{
   // Create a 'virtual' maxdesk which holds files from a number different dirs
   _toolbar->match->clear ();

   QModelIndex root = getRootIndex();
   QString root_path = _model->data(root, Dirmodel::FilePathRole).toString ();
   QPointer<Desktopwidget> self(this);

   auto show = [self, done](err_info *err, const QModelIndex &sind, int,
                            bool) {
      if (!self)
         return;
      if (self->_main->complain(err)) {
         done(false);
         return;
      }

      QModelIndex ind = sind;
      self->_modelconv->indexToProxy(ind.model (), ind);
      self->_view->setRootIndex(ind);

      // Set the focus so that Escape works
      self->_views->currentWidget()->setFocus();

      self->_view->scrollToTop();
      done(true);
   };

   // a server searches its own stacks' names, without waiting for it
   if (_contents->findNamesLater(path, root_path, match, _view->getMeasure(),
                                 show))
      return;

   Operation op("Scanning folders", 0, this);
   QStringList matches = _model->findFiles(match, path, root, &op);

   show(NULL, _contents->finishFileSearch(path, root_path, matches,
                                          _view->getMeasure()),
        matches.size(), true);
}

void Desktopwidget::focusWhenShown(QWidget *box)
{
   /* Set before the window is shown, the focus can go elsewhere as it
      opens: a box with buttons gives it to the default one. So give it
      once the window is up, and make the window the one with the
      keyboard. What is selected in the box stays as it is */
   QTimer::singleShot(0, box, [box]() {
      box->window()->activateWindow();
      box->setFocus(Qt::OtherFocusReason);
   });
}


void Desktopwidget::searchInFolders()
{
   Ui::Search ui;
   QDialog diag;

   _toolbar->setFilterEnabled(false);
   ui.setupUi(&diag);
   ui.stackName->setText(_search_text);
   ui.stackName->setSelection(0, _search_text.size());

   auto setMode = [&ui] (bool by_text) {
      ui.label->setText(by_text ? tr("Words:") : tr("Stack name:"));
      ui.stackName->setToolTip(by_text
         ? tr("Enter words to look for on the stacks' pages; the last may "
              "be the start of a word")
         : tr("Enter the name of the stack to search for; partial matches "
              "are allowed"));
   };
   ui.byText->setChecked(_search_by_text);
   setMode(_search_by_text);
   connect(ui.byText, &QRadioButton::toggled, &diag, setMode);

   QModelIndex index = _dir->menuGetModelIndex ();
   QModelIndex src_ind = _dir_proxy->mapToSource(index);
   QString path = _model->filePath(src_ind);

   ui.folderPath->setText(path);
   focusWhenShown(ui.stackName);
   diag.show();
   if (!diag.exec()) {
      _toolbar->setFilterEnabled(true);
      return;
   }

   _search_text = ui.stackName->text();
   _search_by_text = ui.byText->isChecked();
   if (_search_by_text) {
      QString text = _search_text;

      // a server is searched without waiting, so show the stacks once found
      textSearchLater(path, text, [this, text](int count, bool complete) {
         if (count >= 0)
            specialView(tr("Showing %n stack(s) with '%1' on a page", "",
                           count).arg(text)
                        + (complete ? QString()
                           : tr(" (the server is still reading its stacks, "
                                "so some may be missing)")));
         else
            _toolbar->setFilterEnabled(true);
      });
      return;
   }
   // a server is searched without waiting, so show the stacks once found
   nameSearchLater(path, _search_text, [this](bool ok) {
      if (ok)
         specialView("Showing the results of folder search");
      else
         _toolbar->setFilterEnabled(true);
   });
}

int Desktopwidget::startTextSearch(const QString& path, const QString& text,
                                   bool *complete)
{
   int count = -1;
   bool finished = false;
   QEventLoop loop;

   textSearchLater(path, text, [&](int num, bool all) {
      count = num;
      if (complete)
         *complete = all;
      finished = true;
      loop.quit();
   });
   if (!finished) {
      BlockWatch::note("search");
      loop.exec();
   }
   return count;
}

void Desktopwidget::textSearchLater(const QString& path, const QString& text,
                                    std::function<void(int count,
                                                       bool complete)> done)
{
   QModelIndex root = getRootIndex();
   QString root_path = _model->data(root, Dirmodel::FilePathRole).toString();
   // only a local index is brought up to date, which is done before this returns
   Operation op(tr("Indexing text"), 0, this);

   // stopping it searches what has been indexed so far
   op.setCancellable(true);
   QPointer<Desktopwidget> self(this);

   _toolbar->match->clear ();
   _contents->findTextLater(path, root_path, text, _view->getMeasure(), &op,
                            [self, done](err_info *err,
                                         const QModelIndex &found, int count,
                                         bool complete) {
      if (!self)
         return;
      if (self->_main->complain(err)) {
         done(-1, complete);
         return;
      }

      QModelIndex ind = found;
      self->_modelconv->indexToProxy(ind.model(), ind);
      self->_view->setRootIndex(ind);
      self->_views->currentWidget()->setFocus();
      self->_view->scrollToTop();
      done(count, complete);
   });
}

void Desktopwidget::specialView(const QString& prompt)
{
   // it can have what the user typed in it
   _toolbar->searchLabel->setTextFormat(Qt::PlainText);
   _toolbar->searchLabel->setText(prompt);
   _toolbar->setSearchEnabled(true);
   _view->setStyleSheet("QListView { background: palette(alternate-base); }");
   _dir->setEnabled(false);
   _main->getMainwindow()->setSearchEnabled(false);
   updateActions();
}

void Desktopwidget::normalView()
{
   _view->setStyleSheet("QListView { background: palette(mid); }");
   _dir->setEnabled(true);
   _toolbar->setFilterEnabled(true);
   _toolbar->setSearchEnabled(false);
   _main->getMainwindow()->setSearchEnabled(true);
   updateActions();
}

void Desktopwidget::exitSearch()
{
   /* This can be called for the Escape key even if there is no search active */
   if (!_toolbar->searchEnabled())
      return;

   normalView();
   QModelIndex index = _model->index (_path);
   _toolbar->match->clear ();
   QModelIndex root = _model->findRoot (index);
   QString root_path = _model->data (root, Dirmodel::FilePathRole).toString ();
   QModelIndex sind = _contents->showDir(_path, root_path, _view->getMeasure());
   QModelIndex ind = sind;
   _modelconv->indexToProxy (ind.model (), ind);
   _view->setRootIndex (ind);
}

QModelIndex Desktopwidget::doNewDir(const QString& name, QString& path)
{
   QModelIndex index = _dir->menuGetModelIndex ();
   QModelIndex src_ind = _dir_proxy->mapToSource(index);
   QString parentPath = _model->data(src_ind,
                                     Dirmodel::FilePathRole).toString();
   path = parentPath + QDir::separator() + name;

   Operation op("Creating directory", 0, this);
   QModelIndex new_ind = _model->mkdir(src_ind, name, &op);

   // mkdir() refreshes the QDirModel, which can invalidate the
   // proxy model's persistent indices, including _context in Dirview.
   // Re-select the parent so that getRootIndex() and other operations
   // that depend on _context still work.
   src_ind = _model->index(parentPath);
   if (src_ind.isValid()) {
      QModelIndex proxy_ind = _dir_proxy->mapFromSource(src_ind);
      _dir->selectContextItem(proxy_ind);
   }

   return new_ind;
}

void Desktopwidget::newDir ()
{
   QString path = _dir->menuGetPath ();
   QString fullPath;
   bool ok;

   QString text = QInputDialog::getText(
            this, "Paperman", "Enter new subdirectory name:", QLineEdit::Normal,
            QString(), &ok);
   if (ok && !text.isEmpty()) {
      QString path;

      // on a server, the folder is made without waiting
      QString parentPath = _model->data(
         _dir_proxy->mapToSource(_dir->menuGetModelIndex()),
         Dirmodel::FilePathRole).toString();

      path = parentPath + "/" + text;
      if (_model->mkdirLater(path, this, [this, path](const QString &err) {
            if (!err.isEmpty())
               QMessageBox::warning(this, "Paperman",
                  tr("Could not make directory %1: %2").arg(path, err));
         }))
         return;

      QModelIndex new_ind = doNewDir(text, path);
      if (new_ind == QModelIndex())
         QMessageBox::warning(0, "Paperman",
                              QString("Could not make directory %1").arg(path));
   }
}

QModelIndex Desktopwidget::findDir(const QString& dir_path)
{
   QModelIndex src_ind = _model->index(dir_path);
   QModelIndex ind = _dir_proxy->mapFromSource(src_ind);

   return ind;
}

bool Desktopwidget::newDir(const QString& dir_path, QModelIndex& index)
{
   QDir parent(dir_path);
   QString dirname = parent.dirName();

   if (!parent.cdUp()) {
      // This really cannot happen
      QMessageBox::warning(0, "Paperman", "Directory does not exist: " +
                           parent.path());
      return false;
   }

   qDebug() << "to_create" << dir_path;
   QModelIndex parent_ind = _model->index(parent.path(), 0);

   Operation op("Creating directory", 0, this);
   QModelIndex src_ind = _model->mkdir(parent_ind, dirname, &op);
   if (src_ind == QModelIndex()) {
      QMessageBox::warning(0, "Paperman", "Could not make directory " +
                           parent.path() + "/" + dirname);
      return false;
   }
   index = _dir_proxy->mapFromSource(src_ind);

   // Select the directory, since Dirview::menuGetModelIndex() becomes invalid
   // when something is added to the proxy model
   selectDir(index);

   return true;
}

void Desktopwidget::dirSelected(const QModelIndex &index, bool allow_undo,
                                bool force_change)
   {
   QModelIndex src_ind = _dir_proxy->mapToSource(index);
   QString path = _model->data(src_ind, Dirmodel::FilePathRole).toString();
   QModelIndex root = _model->findRoot(src_ind);
   QString root_path = _model->data(root, Dirmodel::FilePathRole).toString();

   //qDebug() << "dirSelected" << path << _contents->getDirPath();

   // clear the page preview
   _page->slotReset ();

   // if we have are actually changing directory, do so
   if (force_change || path != _contents->getDirPath ())
      {
      // what was being found was in the folder left behind
      _toolbar->match->clear ();
      _path = path;
      _contents->changeDir (path, root_path, allow_undo);
      }

   /* otherwise just clear the current selection. This avoid confusion with
      keyboard shortcuts which might operate in the directory view and
      item view */
   else
      {
      QItemSelectionModel *sel = _view->selectionModel ();

      sel->clear ();
      }
   }

void Desktopwidget::refreshDirmodelCache(const QString& dirPath)
{
   QModelIndex src_ind = _model->index (dirPath);

   Operation op("Updating cache", 0, this);
   _model->refreshCacheFrom(src_ind, &op);
}

void Desktopwidget::addFileToDirmodelCache(const QString &dirPath,
                                           const QString &filename)
{
   QModelIndex src_ind = _model->index(dirPath);

   _model->addFileToCache(src_ind, filename);
}

void Desktopwidget::slotDirChanged (QString &dirPath, QModelIndex &deskind)
   {
   QModelIndex src_ind = _model->index (dirPath);
   QModelIndex index = _dir_proxy->mapFromSource(src_ind);

//    qDebug () << "Desktopwidget::slotDirChanged" << _dir->currentIndex () << index;
   _dir->setCurrentIndex(index);

   _modelconv->assertIsSource (0, &deskind, 0);
   QModelIndex ind = deskind;
   _modelconv->indexToProxy (ind.model (), ind);

   _view->setRootIndex (ind);

   /* a folder on a server shows once it is listed, when the item is
      looked for again */
   if (!_contents->isListing (deskind))
      scrollToChosen (deskind);
   }


void Desktopwidget::slotDeskListed (const QModelIndex &deskind)
   {
   QModelIndex ind = deskind;

   _modelconv->indexToProxy (ind.model (), ind);
   if (ind == _view->rootIndex ())
      scrollToChosen (deskind);
   }


void Desktopwidget::scrollToChosen (const QModelIndex &deskind)
   {
   // ensure that the correct item is displayed
   // the filename of the required item is held in _scroll_to
   QModelIndex scroll_ind = _contents->index (_scroll_to, deskind);
   QModelIndex stack = scroll_ind;
   int page = _scroll_page;

   _modelconv->indexToProxy (scroll_ind.model (), scroll_ind);
   _scroll_to = "";  // so we don't do the same next time
   _scroll_page = -1;

   if (scroll_ind != QModelIndex ())
      {
      // turned to the page asked for, if any, before it is shown
      if (page >= 0)
         _contents->showAtPage (stack, page);
      _view->setSelectionRange (scroll_ind.row (), 1);
      _view->scrollTo (scroll_ind);
      }

   // if no particular 'scroll to' item is specified, just scroll to the last item
   else
      _view->scrollToLast ();
   }

void Desktopwidget::resetFilter()
{
   _toolbar->match->clear();

   /* what was found is selected, so leave it in view and let the keys
      work on it */
   if (_view->currentIndex ().isValid ())
      _view->scrollTo (_view->currentIndex ());
   _views->currentWidget ()->setFocus ();
}

void Desktopwidget::matchChange(const QString& match)
{
   _view->setFind (match);
   qCDebug (logView).noquote () << QString ("view: find '%1' picks out %2 "
      "stacks").arg (match).arg (_view->found ().size ());
   findStep (0);
   showFindCount ();
}

void Desktopwidget::findStep (int by)
{
   const QModelIndexList found = _view->found ();

   if (found.isEmpty ())
      return;

   /* carry on from the stack selected, if it is one of those found;
      otherwise start at the first, or at the last when going back */
   QModelIndex current = _view->currentIndex ();
   int at = _view->selectionModel ()->isSelected (current)
         ? found.indexOf (current) : -1;

   if (at < 0)
      at = by < 0 ? found.size () - 1 : 0;
   else
      at = (at + by + found.size ()) % found.size ();
   _view->selectionModel ()->setCurrentIndex (found [at],
         QItemSelectionModel::ClearAndSelect);
   _view->scrollTo (found [at]);
}

void Desktopwidget::findAll ()
{
   const QModelIndexList found = _view->found ();
   QItemSelection all;

   if (found.isEmpty ())
      return;
   for (const QModelIndex &ind : found)
      all.select (ind, ind);
   _view->selectionModel ()->setCurrentIndex (found [0],
         QItemSelectionModel::NoUpdate);
   _view->selectionModel ()->select (all, QItemSelectionModel::ClearAndSelect);
}

void Desktopwidget::showFindCount ()
{
   QString text;

   if (!_view->find ().isEmpty ())
      {
      const QModelIndexList found = _view->found ();
      const QModelIndexList sel = _view->selectionModel ()->selectedIndexes ();
      int chosen = 0;

      for (const QModelIndex &ind : sel)
         chosen += found.contains (ind);
      if (found.isEmpty ())
         text = tr ("None");
      else if (chosen == 1 && sel.size () == 1)
         text = tr ("%1 of %2").arg (found.indexOf (sel [0]) + 1)
                               .arg (found.size ());
      else if (chosen > 1)
         text = tr ("%1 selected").arg (chosen);
      else
         text = tr ("%1 found").arg (found.size ());
      }
   _toolbar->matchCount->setText (text);
}

bool Desktopwidget::eventFilter (QObject *watched, QEvent *event)
{
   if (watched != _toolbar->match || event->type () != QEvent::KeyPress)
      return QSplitter::eventFilter (watched, event);

   QKeyEvent *key = static_cast<QKeyEvent *> (event);
   Qt::KeyboardModifiers held = key->modifiers () & ~Qt::KeypadModifier;

   switch (key->key ())
      {
      case Qt::Key_Return :
      case Qt::Key_Enter :
         if (held == Qt::ControlModifier)
            findAll ();
         else
            findStep (held == Qt::ShiftModifier ? -1 : 1);
         return true;
      case Qt::Key_F3 :
         findStep (held == Qt::ShiftModifier ? -1 : 1);
         return true;
      case Qt::Key_Down :
         findStep (1);
         return true;
      case Qt::Key_Up :
         findStep (-1);
         return true;
      default :
         break;
      }
   return QSplitter::eventFilter (watched, event);
}

void Desktopwidget::slotUpdateDone ()
   {
   emit updateDone ();
   }


void Desktopwidget::openStack (const QModelIndex &index)
   {
   emit showPage (index);
   }


/* the image of a page has changed (e.g. it has been rotated):
   redisplay it if it is in the preview pane */
void Desktopwidget::slotPageContentChanged (const QModelIndex &index,
      int pagenum)
   {
   QModelIndex ind = index;

   _modelconv->indexToProxy (_contents, ind);
   if (!ind.isValid () || ind != _update_index)
      return;

   if (pagenum == -1)   // every page changed, so rebuild the whole view
      _page->showPages (ind.model (), ind, 0, -1, -1, true);
   else
      _page->refreshPage (pagenum);
   }


void Desktopwidget::updatePreview (void)
   {
   QModelIndex index = _update_index;

//    _page->showPage (_update_index.model (), index);
   if (index != QModelIndex())
      _page->showPages (_update_index.model(), index, 0, -1, -1);
   }

void Desktopwidget::updateActions()
{
   // This can be called in the constructor, before things are ready
   if (!_act_duplicate)
      return;

   _view->getSelectionSummary ();
   bool at_least_one = _view->isSelection (Desktopview::SEL_at_least_one);

   _act_locate->setEnabled(_toolbar->searchEnabled());
   _act_stack->setEnabled (_view->isSelection (Desktopview::SEL_more_than_one));
   _act_unstack_page->setEnabled (_view->isSelection (Desktopview::SEL_one_multipage));
   _act_unstack_all->setEnabled (_view->isSelection (Desktopview::SEL_at_least_one_multipage));
   _act_reverse->setEnabled (_view->isSelection (Desktopview::SEL_at_least_one_multipage));
   _act_remove_odd->setEnabled (_view->isSelection (Desktopview::SEL_at_least_one_multipage));
   _act_remove_even->setEnabled (_view->isSelection (Desktopview::SEL_at_least_one_multipage));
   _act_duplicate->setEnabled (at_least_one);
   _act_move->setEnabled(at_least_one);
   _act_delete->setEnabled (at_least_one);
   _act_rename_stack->setEnabled (at_least_one);
   _act_rename_page->setEnabled (_view->isSelection (Desktopview::SEL_one_multipage));

   // the assistant is offered only once it is turned on in the options
   _act_suggest_name->setVisible (Assistant::enabled ());
   _act_suggest_name->setEnabled (at_least_one);
   _act_suggest_folder->setVisible (Assistant::enabled ());
   _act_suggest_folder->setEnabled (at_least_one);
   _act_suggest_split->setVisible (Assistant::enabled ());
   _act_suggest_split->setEnabled (
      _view->isSelection (Desktopview::SEL_one_multipage));
   _act_read_text->setEnabled (at_least_one);
   _act_duplicate_page->setEnabled (at_least_one);
   _act_duplicate_max->setEnabled (at_least_one);
   _act_duplicate_pdf->setEnabled (at_least_one);
   _act_duplicate_even->setEnabled (at_least_one);
   _act_duplicate_odd->setEnabled (at_least_one);
   _act_duplicate_jpeg->setEnabled (at_least_one);
   _act_unfold_booklet->setEnabled (at_least_one);
   _act_email->setEnabled (at_least_one);
   _act_email_max->setEnabled (at_least_one);
   _act_email_pdf->setEnabled (at_least_one);
   _act_copy->setEnabled (at_least_one);

}

void Desktopwidget::slotPopupMenu (QModelIndex &index)
   {
   _view->setContextIndex (index);
//    _contents->slotNewContextEvent (index);
   QMenu *context_menu = new QMenu (this);
/*   QLabel *caption = new QLabel( "<font color=darkblue><u><b>"
       "Stack</b></u></font>", context_menu);
   caption->setAlignment( Qt::AlignCenter );*/
//s   contextMenu->insertItem( caption );

   // get ready to call isSelection()
   _view->getSelectionSummary ();

   context_menu->addAction (_act_locate);
   context_menu->addAction (_act_stack);
   context_menu->addAction (_act_unstack_page);
   context_menu->addAction (_act_unstack_all);
   context_menu->addAction (_act_duplicate);

   context_menu->addAction (_act_move);
   context_menu->addAction (_act_delete);
   context_menu->addAction (_act_rename_stack);
   context_menu->addAction (_act_rename_page);

   /* the things which work on what is in a stack, rather than on where
      it is or what it is called, have a menu of their own, to keep this
      one short. Those which the assistant does are there when it is on */
   context_menu->addSeparator ();

   QMenu *submenu = context_menu->addMenu (tr ("Pr&ocess..."));
   submenu->setObjectName ("processMenu");
   submenu->addAction (_act_read_text);
   submenu->addAction (_act_suggest_name);
   submenu->addAction (_act_suggest_split);
   submenu->addAction (_act_suggest_folder);
   submenu->addAction (_act_reverse);
   submenu->addAction (_act_remove_odd);
   submenu->addAction (_act_remove_even);

   submenu = context_menu->addMenu (tr ("&Duplicate..."));
   submenu->addAction (_act_duplicate_page);
   submenu->addAction (_act_duplicate_max);
   submenu->addAction (_act_duplicate_pdf);
   submenu->addAction (_act_duplicate_even);
   submenu->addAction (_act_duplicate_odd);
   submenu->addAction (_act_duplicate_jpeg);
   submenu->addSeparator ();
   submenu->addAction (_act_unfold_booklet);

//  submenu->insertItem( "as &Tiff", this, SLOT(duplicateTiff()), Qt::CTRL+Qt::Key_T );
   
   submenu = context_menu->addMenu (tr ("&Email..."));
   submenu->addAction (_act_email);
   submenu->addAction (_act_email_max);
   submenu->addAction (_act_email_pdf);
   submenu->addSeparator ();
   submenu->addAction (_act_copy);
/* to be implemented
   submenu = context_menu->addMenu (tr ("&Send..."));
   submenu->addAction (_act_send);
   _act_send->setEnabled (at_least_one);

   submenu->addAction (_act_deliver_out);
   _act_deliver_out->setEnabled (true);
*/
   updateActions();
   context_menu->exec (QCursor::pos());
   delete context_menu;
   _view->setContextIndex (QModelIndex ());
   }


void Desktopwidget::pageLeft (const QModelIndex &index)
   {
   QAbstractItemModel *model = (QAbstractItemModel *)index.model ();
   int pagenum = model->data (index, Desktopmodel::Role_pagenum).toInt ();
   QVariant v = pagenum - 1;

   model->setData (index, v, Desktopmodel::Role_pagenum);
   }


void Desktopwidget::pageRight (const QModelIndex &index)
   {
   QAbstractItemModel *model = (QAbstractItemModel *)index.model ();
   int pagenum = model->data (index, Desktopmodel::Role_pagenum).toInt ();
   QVariant v = pagenum + 1;

   model->setData (index, v, Desktopmodel::Role_pagenum);
   }


void Desktopwidget::slotItemClicked (const QModelIndex &index, int which)
   {
   QAbstractItemModel *model = (QAbstractItemModel *)index.model ();
   bool changed = false;

   if (index != QModelIndex ())
      {
      switch (which)
         {
         case Desktopdelegate::Point_left : // left
            pageLeft (index);
            changed = true;
            break;

         case Desktopdelegate::Point_right : // right
            pageRight (index);
            changed = true;
            break;

         case Desktopdelegate::Point_page : // page button
            {
            int pagenum = model->data (index, Desktopmodel::Role_pagenum).toInt ();
            int pagecount = model->data (index, Desktopmodel::Role_pagecount).toInt ();
            int num;
            bool ok;

            num = QInputDialog::getInt (this, "Select page number", "Page",
                       pagenum + 1, 1, pagecount, 1, &ok);
            if (ok)
               {
               QVariant v = num - 1;

               model->setData (index, v, Desktopmodel::Role_pagenum);
               changed = true;
               }
            break;
            }

         default :
            break;
         }

      if (changed)
         {
         QString str = index.model ()->data (index, Desktopmodel::Role_message).toString ();
         emit newContents (str);
         }
      }
   }


void Desktopwidget::slotItemPreview (const QModelIndex &index, int, bool now)
   {
   if (index != QModelIndex ())
      {
      // preview now if requested
      if (now)
         _page->showPages (index.model (), index, 0, -1, -1);
//          _page->showPage (index.model (), index, false);
      else

      // otherwise give the user time to click again
         {
         _update_index = index;
         _timer->start (300);
         }
      }
   }


/************************** action slots *****************************/

void Desktopwidget::complete (QModelIndex parent, err_info *err)
   {
   // need to work out first item added and number added
   int start, count;

   // select the newly created items
   if (_contents->itemsAdded (parent, start, count))
      _view->setSelectionRange (start, count);
   _main->complain(err);
   }


void Desktopwidget::duplicate (void)
   {
   QModelIndex parent = _view->rootIndexSource ();
   QModelIndexList slist = _view->getSelectedListSource ();

   complete (parent, _contents->duplicate (slist, parent));
   }


void Desktopwidget::duplicateMax (void)
   {
   QModelIndex parent = _view->rootIndexSource ();
   QModelIndexList slist = _view->getSelectedListSource ();

   _contents->duplicateMax (slist, parent);
   complete (parent, NULL);
   }


void Desktopwidget::duplicatePdf (void)
   {
   QModelIndex parent = _view->rootIndexSource ();
   QModelIndexList slist = _view->getSelectedListSource ();

   _contents->duplicatePdf (slist, parent);
   complete (parent, NULL);
   }


void Desktopwidget::removeOddPages (void)
   {
   QModelIndex parent = _view->rootIndexSource ();
   QModelIndexList slist = _view->getSelectedListSource ();

   _contents->deleteAlternatePages (slist, parent, false);
   }


void Desktopwidget::removeEvenPages (void)
   {
   QModelIndex parent = _view->rootIndexSource ();
   QModelIndexList slist = _view->getSelectedListSource ();

   _contents->deleteAlternatePages (slist, parent, true);
   }


void Desktopwidget::reversePages (void)
   {
   QModelIndex parent = _view->rootIndexSource ();
   QModelIndexList slist = _view->getSelectedListSource ();

   if (!_contents->reversePages (slist, parent))
      emit newContents (tr ("The pages of these stacks cannot be put in a "
                            "new order"));
   }


void Desktopwidget::duplicateJpeg (void)
   {
   QModelIndex parent = _view->rootIndexSource ();
   QModelIndexList slist = _view->getSelectedListSource ();

   _contents->duplicateJpeg (slist, parent);
   complete (parent, NULL);
   }


void Desktopwidget::duplicateEven (void)
   {
   QModelIndex parent = _view->rootIndexSource ();
   QModelIndexList slist = _view->getSelectedListSource ();

   _contents->duplicateMax (slist, parent, 2);
   complete (parent, NULL);
   }


void Desktopwidget::duplicateOdd (void)
   {
   QModelIndex parent = _view->rootIndexSource ();
   QModelIndexList slist = _view->getSelectedListSource ();

   _contents->duplicateMax (slist, parent, 1);
   complete (parent, NULL);
   }


void Desktopwidget::unfoldBooklet (void)
   {
   QModelIndex parent = _view->rootIndexSource ();
   QModelIndexList slist = _view->getSelectedListSource ();

   _contents->unfoldBooklet (slist, parent);
   complete (parent, NULL);
   }

   
void Desktopwidget::send (void)
{
   QModelIndex parent = _view->rootIndexSource ();
   QModelIndexList slist = _view->getSelectedListSource ();

   // bring up a dialogue allowing user to enter information
   Senddialog send (this);

   if (!_main->complain(send.setup(_contents, parent, slist))) {
      if (send.exec () == QDialog::Accepted) {
         // send it
         _main->complain(send.doSend());
      }
   }
}


void Desktopwidget::deliverOut (void)
   {
   qDebug () << "deliverOut";
   }


void Desktopwidget::email (void)
{
   QModelIndexList slist = _view->getSelectedListSource ();
   
   // a stack on a server is fetched first, without waiting
   _contents->sendFilesLater(slist, File::Type_other, false, [this](err_info *err) {
      _main->complain(err);
   });
}


void Desktopwidget::emailMax (void)
{
   QModelIndexList slist = _view->getSelectedListSource ();
   
   // a stack on a server is fetched first, without waiting
   _contents->sendFilesLater(slist, File::Type_max, false, [this](err_info *err) {
      _main->complain(err);
   });
}

void Desktopwidget::moveToFolder(void)
{
   Move diag;

   diag.setupUi(&diag);
   _folders = new Folderlist(diag.folderName, &diag);
   _folders->setMainwidget(_main);
   diag._folders = _folders;

   // a folder made on a server, once it is there, is where the stacks go
   connect(_folders, &Folderlist::folderMade, &diag,
           [&diag](const QString &path) {
      diag._path = path;
      diag.done(QDialog::Accepted);
   });
   QModelIndexList to_move = _view->getSelectedListSource();
   diag.itemCount->setText(QString("%1").arg(to_move.size()));

   // the stacks are moved unless the user asks for copies
   connect(diag.copy, &QCheckBox::toggled, &diag, [&diag](bool copy) {
      diag.setWindowTitle(copy ? tr("Copy stacks") : tr("Move stacks"));
      diag.label->setText(copy ? tr("Copy to folder:") : tr("Move to folder:"));
   });
   diag.show();

   // Wait for Move::accept() to be happy before continuing
   if (diag.exec()) {
      QStringList sl;

      _contents->moveToDir(to_move, _view->rootIndexSource(), diag._path, sl,
                           diag.copy->isChecked());
   }

   delete _folders;
}

void Desktopwidget::goToFolder(void)
{
   Gotofolder diag(this);

   diag._folders = new Folderlist(diag.folderName, &diag);
   diag._folders->setMainwidget(_main);

   // a folder made on a server, once it is there, is where to go
   connect(diag._folders, &Folderlist::folderMade, &diag,
           [&diag](const QString &path) {
      diag._path = path;
      diag.done(QDialog::Accepted);
   });
   if (!diag.exec())
      return;

   // a folder on a server need not be in the tree yet
   QString path = diag._path;

   dirIndexLater(path, this, [this, path](const QModelIndex &ind) {
      if (ind.isValid())
         selectDir(ind);
      else
         QMessageBox::warning(this, "Paperman",
                              tr("Cannot find the folder %1").arg(path));
   });
}


Gotofolder::Gotofolder(QWidget *parent)
   : QDialog(parent), _folders(nullptr)
{
   setObjectName("Gotofolder");
   setWindowTitle(tr("Go to folder"));

   auto *layout = new QVBoxLayout(this);
   auto *row = new QHBoxLayout;

   folderName = new Foldersel(this);
   folderName->setObjectName("folderName");
   row->addWidget(new QLabel(tr("Folder:"), this));
   row->addWidget(folderName);
   layout->addLayout(row);

   // room below the name for the folders which match it
   layout->addStretch();

   auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok
                                        | QDialogButtonBox::Cancel, this);

   connect(buttons, &QDialogButtonBox::accepted, this, &Gotofolder::accept);
   connect(buttons, &QDialogButtonBox::rejected, this, &Gotofolder::reject);
   layout->addWidget(buttons);
   resize(400, 250);
   Desktopwidget::focusWhenShown(folderName);
}


void Gotofolder::accept()
{
   // a folder on a server need not be in the tree yet, so go by its path
   if (_folders && _folders->getSelectedPath(_path) && !_path.isEmpty())
      QDialog::accept();
}


void Move::accept()
{
   // a folder on a server need not be in the tree yet, so go by its path
   if (_folders->getSelectedPath(_path) && !_path.isEmpty())
      QDialog::accept();
}

void Desktopwidget::emailPdf (void)
{
   QModelIndexList slist = _view->getSelectedListSource ();

   // a stack on a server is fetched first, without waiting
   _contents->sendFilesLater(slist, File::Type_pdf, false, [this](err_info *err) {
      _main->complain(err);
   });
}


void Desktopwidget::copy (void)
{
   QModelIndexList slist = _view->getSelectedListSource ();

   if (slist.isEmpty ())
      return;

   // tell the user what landed on the clipboard and how to use it
   int count = slist.size ();

   _contents->sendFilesLater (slist, File::Type_pdf, true,
                              [this, count] (err_info *err) {
      if (_main->complain (err))
         return;

      QString msg = count == 1
         ? tr ("Copied as a PDF document - press Ctrl+V to paste it into "
               "an email, a file manager or another app")
         : tr ("Copied %1 documents as a zip - press Ctrl+V to paste it "
               "into an email, a file manager or another app")
                  .arg (count);
      emit newContents (msg);
   });
}


void Desktopwidget::locateFolder ()
   {
   QModelIndex ind = _view->getSelectedItem ();
   QString filename, pathname;

   if (ind.isValid ())
      {
      filename = ind.model ()->data (ind, Desktopmodel::Role_filename).toString ();
      pathname = ind.model ()->data (ind, Desktopmodel::Role_pathname).toString ();
      QString dir = pathname;
      dir.truncate (dir.length () - filename.length ());

      // once the folder has finished refreshing, we want to ensure that this item is visible
      _scroll_to = filename;

      QModelIndex src_ind = _model->index (dir);
      QModelIndex ind = _dir_proxy->mapFromSource(src_ind);

      normalView();

      selectDir(ind, true);
      }
   }

bool Desktopwidget::showStack (const QString &pathname, int page)
   {
   /* a stack on a server is named by the server's address and is no
      file here, so its path is taken apart as text and it is trusted to
      be there: its folder says if it is not, once listed */
   bool remote = Dirmodel::isServerPath (pathname);
   QFileInfo fi (pathname);
   int slash = pathname.lastIndexOf ('/');
   QString dir = remote ? pathname.left (slash + 1)
                        : fi.absolutePath () + "/";
   QString name = remote ? pathname.mid (slash + 1) : fi.fileName ();
   QModelIndex src_ind = _model->index (dir);

   if ((!remote && !fi.isFile ()) || name.isEmpty () || !src_ind.isValid ())
      return false;

   // out of the results of a search, which are not a folder
   bool results = _toolbar->searchEnabled ();

   normalView ();
   _scroll_to = name;
   _scroll_page = page;

   // a folder which is shown already need not be read again
   QString shown = _contents->getDirPath ();

   if (remote && !shown.endsWith ('/'))
      shown += '/';

   bool same = remote ? shown == dir : QDir (shown) == QDir (dir);

   if (!results && same)
      scrollToChosen (_view->rootIndexSource ());
   else
      selectDir (_dir_proxy->mapFromSource (src_ind), true);
   return true;
   }


void Desktopwidget::showStackLater (const QString &pathname, int page,
                                    std::function<void (bool ok)> done)
   {
   if (!Dirmodel::isServerPath (pathname))
      {
      done (showStack (pathname, page));
      return;
      }

   // the folder may not be in the tree yet, if it is on a server
   dirIndexLater (pathname.left (pathname.lastIndexOf ('/')), this,
                  [this, pathname, page, done] (const QModelIndex &ind) {
      done (ind.isValid () && showStack (pathname, page));
   });
   }


/** tidy a path to compare it with others. That of a stack on a server is
    not one to clean, as this would lose a slash from its address */
static QString tidyPath (const QString &path)
   {
   return Dirmodel::isServerPath (path) ? path : QDir::cleanPath (path);
   }


AskPane *Desktopwidget::askPane (QString &why)
   {
   // the folder shown says which repository, not one pointed at in the tree
   QModelIndex root_ind = _model->findRoot (_model->index (_path));
   QString root = _model->data (root_ind, Dirmodel::FilePathRole).toString ();
   auto server = [this, root] () {
      return dynamic_cast<RemoteBackend *> (_model->backendForRoot (root));
   };
   const bool remote = Dirmodel::isServerPath (root);

   why.clear ();
   if (!Assistant::enabled ())
      why = tr ("Asking about your papers uses an AI model, which is off");
   else if (!root_ind.isValid ())
      why = tr ("There is no folder to ask about");
   else if (remote && (!server () || !server ()->hasAsk ()))
      why = tr ("Asking about the papers on this server needs a later version "
                "of paperman-server on it");
   if (!why.isEmpty ())
      return nullptr;
   if (_asks.value (root))
      return _asks.value (root);

   QPersistentModelIndex persist (root_ind);
   auto maker = [this, persist, root, remote, server] () {
      auto backend = std::make_unique<ClaudeCommandBackend> (
            Assistant::command (), Assistant::model ());

      if (remote)
         return new Asker (std::move (backend),
                           std::make_unique<RemoteAskSource> (server,
                                 QFileInfo (root).fileName ()));

      auto files = [this, persist, root] () {
         Operation op (tr ("Looking for files"), 0, this);

         return persist.isValid ()
            ? _model->findFiles (QString (), root, persist, &op)
            : QStringList ();
      };
      auto source = std::make_unique<LocalAskSource> (root, files,
            LocalAskSource::indexPathFor (root));

      /* only one File may write to a stack, which is the model's if it has
         one. The reader of text may have its own, so leave alone a stack
         which it is still to finish */
      source->setKeeper ([this] (const QString &path, const Docfacts &facts,
                                 bool &kept, QString &error) {
         return _contents->keepFacts (path, facts, kept, error)
            || Mainwidget::singleton ()->ocrReader ()->pending ()
                  .contains (path);
      });
      source->setOnKept ([this, root] (const QString &stack,
                                       const Docfacts &facts) {
         Activity act;

         act.action = Activity::A_facts;
         act.who = Activity::W_assistant;
         act.path = stack;
         act.more ["now"] = facts.toJson ();
         _contents->recordActivity (root, act);
      });
      return new Asker (std::move (backend), std::move (source));
   };
   AskPane *pane = new AskPane (maker, QFileInfo (root).fileName ());

   // the settings and the view may have changed since the last question
   pane->setPrepare ([this, root, remote] (Asker *asker) {
      asker->setBackend (std::make_unique<ClaudeCommandBackend> (
            Assistant::command (), Assistant::model ()));
      asker->setExcluded (Asker::excludedSetting ());
      asker->setKeepFacts (!remote && Asker::keepFactsSetting ());
      asker->setView (lookingAt (root));
   });
   connect (pane, &AskPane::openPage, this,
            [this, root] (const QString &stack, int page) {
      showStackLater (root + "/" + stack, page, [this, stack] (bool ok) {
         if (!ok)
            emit newContents (tr ("%1 is not there any more").arg (stack));
      });
   });
   connect (pane, &AskPane::showStacks, this,
            [this, root, pane] (const QStringList &stacks,
                                const QString &question, bool asked) {
      // a link in the pane brings them, if now is not the time
      if (!asked && (!pane->isVisible () || _main->isScanning ()))
         return;
      if (_main->isScanning ())
         emit newContents (tr ("The stacks found can be shown once the scan "
                               "is over"));
      else if (!showStacks (root, stacks, question.size () > 60
                            ? question.left (57) + "..." : question))
         emit newContents (tr ("The stacks found are not there any more"));
   });
   pane->setChanger ([this, root, remote] (
                        const QList<Asker::Change> &changes,
                        AskPane::Changed changed) {
      if (remote)
         {
         makeServerChanges (root, changes, changed);
         return;
         }

      QList<Asker::Change> done = changes;
      const QString error = makeChanges (root, done);

      changed (done, error);
   });

   // whatever moves a stack, the pane can still lead to it
   connect (_contents, &Desktopmodel::stackMoved, pane,
            [pane, root] (const QString &from, const QString &to) {
      const QString top = root + "/";
      const QString was = tidyPath (from), now = tidyPath (to);

      if (was.startsWith (top) && now.startsWith (top))
         pane->stackMoved (was.mid (top.size ()), now.mid (top.size ()));
   });
   connect (_contents, &Desktopmodel::stackChanged, pane,
            [pane, root] (const QString &path) {
      if (path.startsWith (root + "/"))
         pane->stackChanged (path.mid (root.size () + 1));
   });
   connect (pane, &AskPane::left, this, &Desktopwidget::focusStacks);
   _asks [root] = pane;
   return pane;
   }


QString Desktopwidget::makeChanges (const QString &root,
                                    QList<Asker::Change> &changes)
   {
   const QString top = root + "/";
   QList<Asker::Change> todo, done;
   QString error;
   bool only_moves = true;

   // keep the first thing which goes wrong
   auto note = [&error] (const QString &why) {
      if (error.isEmpty ())
         error = why;
   };

   changes.swap (todo);
   if (_main->isScanning ())
      return tr ("This has to wait until the scan is over");

   // what is not there any more is no reason for a step to undo
   for (int i = todo.size () - 1; i >= 0; i--)
      {
      if (todo [i].kind == Asker::C_folder)
         {
         only_moves = false;
         continue;
         }
      only_moves &= todo [i].kind == Asker::C_move;
      if (!QFileInfo (top + todo [i].stack).isFile ())
         {
         note (tr ("There is no stack at %1 any more").arg (todo [i].stack));
         todo.removeAt (i);
         }
      }
   if (todo.isEmpty ())
      return error;

   // the assistant suggested these, and the user agreed to them
   Desktopundostack *undo = _contents->getUndoStack ();
   ActivityBy by (undo, Activity::W_assistant);

   if (!only_moves)
      undo->beginMacro (tr ("Arrange stacks"));

   QStringList folders;

   for (const Asker::Change &change : todo)
      if (change.kind == Asker::C_folder)
         folders << top + change.to;
   if (!folders.isEmpty ())
      {
      QString why;

      _contents->makeFolders (folders, &why);
      note (why);
      }

   /* put stacks together and split them where they are, then give everything
      its name and folder. What cannot be done is left out of 'done' */
   QList<StackMove> moves, trash;

   for (Asker::Change &change : todo)
      {
      const QString stack = top + change.stack;
      QString why;

      if (change.kind == Asker::C_folder)
         {
         if (QFileInfo (top + change.to).isDir ())
            done << change;
         continue;
         }
      if (change.kind == Asker::C_trash)
         {
         trash << StackMove {stack, QString ()};
         continue;
         }
      if (change.kind == Asker::C_join)
         {
         QStringList paths (stack);

         for (const QString &other : change.others)
            paths << top + other;
         why = _contents->joinFiles (paths);
         }
      else if (change.kind == Asker::C_split)
         {
         QList<int> firsts;
         QStringList names, made;

         for (const Asker::Part &part : change.parts)
            {
            firsts << part.page;
            names << QFileInfo (part.to).completeBaseName ();
            }
         why = _contents->splitFile (stack, firsts, names, made);
         for (int i = 0; why.isEmpty () && i < made.size (); i++)
            {
            Asker::Part &part = change.parts [i];

            moves << StackMove {made [i], top + part.to};
            part.to = made [i].mid (top.size ());
            }
         }
      note (why);
      if (!why.isEmpty ())
         continue;
      moves << StackMove {stack, top + change.to};
      change.to = change.stack;
      done << change;
      }

   QString why;

   _contents->fileStacks (moves, &why);
   note (why);
   if (!trash.isEmpty ())
      {
      _contents->trashFiles (trash, &why);
      note (why);
      }
   if (!only_moves)
      undo->endMacro ();

   // say where each now is
   QHash<QString, QString> now;

   for (const StackMove &move : moves)
      now [move.from.mid (top.size ())] = move.to.mid (top.size ());
   for (const Asker::Change &change : done)
      {
      Asker::Change made = change;

      if (change.kind != Asker::C_folder)
         made.to = now.value (change.to, change.to);
      for (Asker::Part &part : made.parts)
         part.to = now.value (part.to, part.to);
      if (change.kind != Asker::C_move || made.to != made.stack)
         changes << made;
      }
   for (const StackMove &move : trash)
      {
      Asker::Change made;

      made.kind = Asker::C_trash;
      made.stack = move.from.mid (top.size ());
      made.to = move.to.mid (top.size ());
      changes << made;
      }
   return error;
   }


void Desktopwidget::makeServerChanges (const QString &root,
                                       const QList<Asker::Change> &changes,
                                       AskPane::Changed changed)
   {
   if (_main->isScanning ())
      {
      changed ({}, tr ("This has to wait until the scan is over"));
      return;
      }

   Desktopundostack *undo = _contents->getUndoStack ();
   auto cmd = std::make_shared<QUndoCommand *> (nullptr);

   *cmd = new UCServerChanges (_contents, root,
                               serverchanges::stepsFor (changes),
                               [undo, cmd, changes, changed] (
                                  const serverchanges::Report &report) {
      /* if it all failed there is nothing to undo, so take it off again,
         unless something has been done since */
      if (report.done.isEmpty () && undo->index ()
          && undo->command (undo->index () - 1) == *cmd)
         {
         (*cmd)->setObsolete (true);
         undo->undo ();
         }
      changed (serverchanges::resultOf (changes, report.done), report.error);
   });
   undo->push (*cmd);
   }


void Desktopwidget::serverStepsDone (const QString &root,
                                     const QList<serverchanges::Step> &steps)
   {
   // the tree does not hear of a folder which is made on a server
   for (const serverchanges::Step &step : steps)
      if (step.kind == serverchanges::Step::S_folder)
         _model->folderMade (root + "/" + step.path);

   if (!_toolbar->searchEnabled ())
      return;

   /* the results of a search are a list of its own, which is not listed
      again as a folder is, so show the same stacks where they are now */
   const QModelIndex parent = _view->rootIndexSource ();
   const QString top = root + "/";
   QStringList stacks;
   bool moved = false;

   for (int row = 0; row < _contents->rowCount (parent); row++)
      {
      const QString path = _contents->fullPath (_contents->index (row, 0,
                                                                  parent));

      if (!path.startsWith (top))
         return;      // these are from elsewhere

      const QString was = path.mid (top.size ());
      const QString now = serverchanges::whereNow (was, steps);

      moved |= now != was;
      if (!now.isEmpty ())
         stacks << now;
      }
   if (moved)
      showFound (root, stacks);
   }


void Desktopwidget::showFound (const QString &root, const QStringList &stacks)
   {
   QModelIndex ind = _contents->finishFileSearch (root, root, stacks,
                                                  _view->getMeasure ());

   _modelconv->indexToProxy (ind.model (), ind);
   _view->setRootIndex (ind);
   _view->scrollToTop ();
   }


int Desktopwidget::showStacks (const QString &root, const QStringList &stacks,
                               const QString &question)
   {
   QStringList there;

   // one on a server is taken to be there, as it was when it was found
   for (const QString &stack : stacks)
      if (Dirmodel::isServerPath (root)
          || QFileInfo (root + "/" + stack).isFile ())
         there << stack;
   if (there.isEmpty ())
      return 0;

   _main->showDesktop ();
   _toolbar->match->clear ();
   showFound (root, there);
   specialView (there.size () == 1
                ? tr ("Showing 1 stack found for '%1'").arg (question)
                : tr ("Showing %1 stacks found for '%2'")
                     .arg (QString::number (there.size ()), question));
   return there.size ();
   }


Asker::View Desktopwidget::lookingAt (const QString &root)
   {
   Asker::View view;
   const QString top = root + "/";
   auto below = [&top] (const QString &path) {
      return tidyPath (path).mid (top.size ());
   };

   view.results = _toolbar->searchEnabled ();
   if (_path == root || _path.startsWith (top))
      view.folder = below (_path).isNull () ? QString ("") : below (_path);

   const QModelIndexList chosen = _view->getSelectedListSource ();

   for (const QModelIndex &ind : chosen)
      {
      const QString path = _contents->fullPath (ind);

      if (path.startsWith (top))
         view.selected << below (path);
      }
   if (chosen.size () == 1)
      view.page = chosen.first ().data (Desktopmodel::Role_pagenum).toInt ();
   return view;
   }


void Desktopwidget::focusStacks (void)
   {
   _views->currentWidget ()->setFocus ();
   }


void Desktopwidget::keepStackWidth (const QList<int> &before)
   {
   QList<int> now = sizes ();

   if (before.size () != 3 || now.size () != 3)
      return;

   int total = now [0] + now [1] + now [2];
   int page = total - before [0] - before [1];

   // a page pane which is hidden stays so; else leave it room for its tools
   if (!before [2])
      page = 0;
   else
      page = qMax (page, _page->minimumSizeHint ().width ());

   int stacks = total - before [0] - page;

   if (stacks > 0)
      setSizes ({before [0], stacks, page});
   }


QString Desktopwidget::putBack (const QList<PutBack> &moves)
   {
   QString error;
   QString last;

   _contents->getUndoStack ()->beginMacro (tr ("Put back"));
   for (const auto &move : moves)
      {
      QFileInfo now (move.now), was (move.was);
      QString name = Activity::displayName (move.was);

      if (was.exists ())
         error = tr ("There is already a stack called '%1' in %2")
                    .arg (was.fileName (), was.absolutePath ());
      else if (!was.dir ().exists ())
         error = tr ("The folder %1 is no longer there")
                    .arg (was.absolutePath ());
      if (!error.isEmpty ())
         break;

      /* a deleted stack comes back from the trash, to the folder it was
         in, which has to be the one shown */
      if (move.deleted)
         {
         QModelIndex dir = _model->index (was.absolutePath () + "/");

         if (!now.isFile () || !dir.isValid ())
            {
            error = tr ("'%1' is no longer in the trash").arg (name);
            break;
            }
         normalView ();
         if (QDir (_contents->getDirPath ()) != was.dir ())
            selectDir (_dir_proxy->mapFromSource (dir), true);

         QString got = _contents->restoreStack (_view->rootIndexSource (),
               now.fileName (), was.fileName (), move.deleted);

         if (got.isEmpty ())
            {
            error = tr ("'%1' could not be put back").arg (name);
            break;
            }
         last = was.absolutePath () + "/" + got;
         continue;
         }

      // the stack's folder has to be shown for the stack to be worked on
      name = Activity::displayName (move.now);
      if (!showStack (move.now))
         {
         error = tr ("'%1' cannot be found").arg (name);
         break;
         }

      QModelIndex parent = _view->rootIndexSource ();
      QModelIndex ind = _contents->index (now.fileName (), parent);

      if (!ind.isValid ())
         {
         error = tr ("'%1' cannot be found").arg (name);
         break;
         }

      // the name it had, and then the folder it was in
      if (was.fileName () != now.fileName ())
         {
         _contents->renameStack (ind, was.completeBaseName ());
         ind = _contents->index (was.fileName (), parent);
         if (!ind.isValid ())
            {
            error = tr ("'%1' could not be given its name back").arg (name);
            break;
            }
         }
      if (QDir (was.absolutePath ()) != QDir (now.absolutePath ()))
         {
         QModelIndexList list;
         QString dir = was.absolutePath () + "/";
         QStringList made;

         list << ind;
         _contents->moveToDir (list, parent, dir, made);
         }
      if (!was.exists ())
         {
         error = tr ("'%1' could not be put back").arg (name);
         break;
         }
      last = move.was;
      }
   _contents->getUndoStack ()->endMacro ();

   // leave the last one put back showing, where it now is
   if (!last.isEmpty ())
      showStack (last);
   return error;
   }


void Desktopwidget::doDeleteStacks(bool confirm)
{
   QModelIndexList list = _view->getSelectedListSource ();
   bool ok = true;

   if (!list.size())
        return;
   if (confirm) {
      ok = QMessageBox::question(
               this,
               tr("Confirmation -- Paperman"),
               tr("Do you want to delete %n stack(s)?", "", list.size ()),
               QMessageBox::Ok, QMessageBox::Cancel) == QMessageBox::Ok;
   }
   if (ok)
      _contents->trashStacks(list, _view->rootIndexSource());
}

void Desktopwidget::readText (void)
   {
   OcrReader *reader = Mainwidget::singleton ()->ocrReader ();
   int count = 0;

   // a server which cannot read pages says so once, not for every stack
   auto told = std::make_shared<bool> (false);

   for (const QModelIndex &ind : _view->getSelectedListSource ())
      {
      File *f = _contents->getFile (ind);

      if (_contents->keepsOcr (f))
         {
         reader->addFile (f);
         count++;
         }

      // a remote stack is read by its server, which is asked to do it next
      else if (f && f->desk () && f->desk ()->isRemote ())
         {
         _contents->askServerToReadLater (ind, [this, told] (err_info *e) {
            if (e && !*told)
               {
               *told = true;
               _main->complain (e);
               }
         });
         count++;
         }
      }
   if (!count)
      QMessageBox::information (this, tr ("Read text -- Paperman"),
         tr ("Only Paperman's own (.max) stacks can keep the text read "
             "from their pages"));
   }


void Desktopwidget::deleteStacks (void)
{
   doDeleteStacks(true);
}

void Desktopwidget::doUnstackStacks(bool confirm)
   {
   QModelIndex parent = _view->rootIndexSource ();
   QModelIndexList list = _view->getSelectedListSource ();
   int ok = QMessageBox::Ok;
   int start, count;
   err_info *err;

   if (list.size () > 1 && confirm)
      ok = QMessageBox::question(
            this,
            tr("Confirmation -- Paperman"),
            tr("Do you want to unstack %n stack(s)?", "", list.size ()),
            QMessageBox::Ok, QMessageBox::Cancel);
   if (ok == QMessageBox::Ok)
      {
      err = _contents->unstackStacks (list, parent);

      // select the newly created items
      if (_contents->itemsAdded (parent, start, count))
         _view->setSelectionRange (start, count);
      _main->complain(err);
      }
   }

void Desktopwidget::unstackStacks(void)
{
   doUnstackStacks(true);
}

void Desktopwidget::unstackPage (void)
   {
   QModelIndex parent = _view->rootIndexSource ();
   QModelIndex index = _view->getSelectedItem (true);
   int start, count;

   Q_ASSERT (parent == index.parent ());
   _contents->unstackPage (index, -1, true);
   if (_contents->itemsAdded (parent, start, count))
      _view->setSelectionRange (start, count);
   }


void Desktopwidget::duplicatePage (void)
   {
   QModelIndex index = _view->getSelectedItem (true);

   _contents->unstackPage (index, -1, false);
   }


void Desktopwidget::stackPages (void)
   {
   QModelIndexList list = _view->getSelectedListSource ();
   QModelIndex dest;

   // pick the first item as the destination
   if (list.size () >= 2)
      {
      dest = list [0];
      list.removeAt (0);
      _main->complain(_contents->stackItems(dest, list, 0));
      }
   }


void Desktopwidget::renameStack (void)
   {
   QModelIndex index = _view->getSelectedItem ();

   _view->setCurrentIndex (index);
   if (showingDetails ())
      _details->renameStack (index);
   else
      _view->renameStack (index);
   }


bool Desktopwidget::showingDetails (void) const
   {
   return _views->currentWidget () == _details;
   }


void Desktopwidget::showDetails (bool details)
   {
   bool focused = _views->currentWidget ()->hasFocus ();

   _views->setCurrentWidget (details ? static_cast<QWidget *> (_details)
                                     : _view);
   QSettings ().setValue ("desktop/details", details);
   if (focused)
      _views->currentWidget ()->setFocus ();
   }


QString Desktopwidget::pageText (File *f, int page)
   {
   return f->textOfPage (page);
   }


QStringList Desktopwidget::nameExamples (File *f, const QSet<File *> &skip)
   {
   QStringList examples;

   if (f->desk ())
      for (File *other : f->desk ()->files ())
         if (other != f && !skip.contains (other)
             && examples.size () < Assistant::name_examples)
            examples << other->stackLeaf ();
   return examples;
   }


//! the asking for names for one stack or several
struct Desktopwidget::NamesJob
   {
   QList<QPersistentModelIndex> stacks;
   QStringList current;    //!< the name each has
   QStringList names;      //!< the name suggested for each, if any
   QList<Docfacts> facts;  //!< the facts which the text gives about each
   QStringList notes;      //!< why a stack has no name suggested
   QSet<File *> files;     //!< the stacks, whose names are no example
   int next = 0;           //!< the next stack to ask about
   int running = 0;        //!< how many are being asked about
   int finished = 0;       //!< how many have an answer, of either kind
   bool over = false;      //!< the names have been shown, or given up
   Assistant *assistant = nullptr;
   bool mine = false;      //!< the assistant is ours to delete
   QPointer<Backgroundjob> work;   //!< the asking, as the user sees it
   };


void Desktopwidget::suggestName (void)
   {
   if (!Assistant::enabled ())
      return;

   /* one lot of names at a time: a second would bring a second window to
      check, perhaps with some of the same stacks in it */
   std::shared_ptr<NamesJob> running = _naming.lock ();

   if (running && !running->over)
      {
      emit newContents (tr ("Names are still being asked for"));
      return;
      }

   /* one stack or several, the names are asked for in the same way; how
      they are offered depends on how many there are */
   QModelIndexList list = _view->getSelectedListSource ();

   if (list.isEmpty ())
      {
      QModelIndex sind = _view->getSelectedItem (true);

      if (sind.isValid ())
         list << sind;
      }
   if (!list.isEmpty ())
      suggestNames (list);
   }


void Desktopwidget::suggestNames (const QModelIndexList &list)
   {
   auto job = std::make_shared<NamesJob> ();

   for (const QModelIndex &ind : list)
      {
      File *f = _contents->getFile (ind);

      if (!f)
         continue;
      job->stacks << QPersistentModelIndex (ind);
      job->current << f->stackLeaf ();
      job->names << QString ();
      job->facts << Docfacts ();
      job->notes << QString ();
      job->files << f;
      }
   if (job->stacks.isEmpty ())
      return;
   job->assistant = _assistant ? _assistant : new Assistant (nullptr, this);
   job->mine = !_assistant;
   _naming = job;

   /* asking takes a few seconds for each stack, so it is listed with the
      work going on, where it can be given up */
   job->work = new Backgroundjob (tr ("Suggesting names"), this);
   job->work->setStoppable (true);
   job->work->setProgress (0, job->stacks.size ());
   connect (job->work.data (), &Backgroundjob::stopAsked, this,
            [this, job] () {
      if (job->over)
         return;
      job->over = true;
      job->work->deleteLater ();
      if (job->mine)
         job->assistant->deleteLater ();
      emit newContents (tr ("Stopped"));
   });
   emit newContents (job->stacks.size () == 1
      ? tr ("Asking the assistant for a name...")
      : tr ("Asking the assistant for %1 names...").arg (job->stacks.size ()));

   // any on a server are brought here first, without waiting
   QPointer<Desktopwidget> self (this);

   _contents->fetchStacksLater (list, [self, job] (err_info *err) {
      if (!self || job->over)
         return;
      if (self->_main->complain (err))
         {
         job->over = true;
         if (job->work)
            job->work->deleteLater ();
         if (job->mine)
            job->assistant->deleteLater ();
         return;
         }
      self->nameNext (job);
   });
   }


void Desktopwidget::nameNext (std::shared_ptr<NamesJob> job)
   {
   QPointer<Desktopwidget> self (this);

   /* An answer can come at once, and bring us back here before this
      returns, so everything is kept in the job and looked at afresh */
   while (!job->over && job->running < Assistant::name_parallel
          && job->next < job->stacks.size ())
      {
      int row = job->next++;

      /* called with the stack's answer: its name, or why it has none */
      auto answered = [self, job, row] (const QString &name,
                                        const Docfacts &facts,
                                        const QString &note) {
         if (!self || job->over)
            return;
         job->names [row] = name;
         job->facts [row] = facts;
         job->notes [row] = name.isEmpty () ? note : QString ();
         job->running--;
         job->finished++;
         if (job->work)
            job->work->setProgress (job->finished, job->stacks.size ());
         if (job->stacks.size () > 1)
            emit self->newContents (tr ("Asking the assistant for names: %1 "
               "of %2").arg (job->finished).arg (job->stacks.size ()));
         self->nameNext (job);
      };

      job->running++;
      if (!job->stacks [row].isValid ())
         {
         answered (QString (), Docfacts (), tr ("gone"));
         continue;
         }
      gatherNamePages (job->stacks [row],
                       [self, job, row, answered] (const QStringList &pages) {
         QModelIndex sind = job->stacks [row];
         File *f = self && sind.isValid () ? self->_contents->getFile (sind)
                                           : nullptr;
         QString text = Assistant::nameText (pages);

         if (!self || job->over)
            return;
         if (!f)
            answered (QString (), Docfacts (), tr ("gone"));
         else if (text.isEmpty ())
            answered (QString (), Docfacts (), tr ("no text"));
         else
            job->assistant->suggestName (text, nameExamples (f, job->files),
                                         self, answered);
      });
      }
   if (!job->over && job->finished == job->stacks.size ())
      showNames (job);
   }


//! the asking for folders for several stacks, kept while it goes on
struct Desktopwidget::FoldersJob
   {
   QList<QPersistentModelIndex> stacks;
   QStringList names;      //!< the name each has
   QStringList folders;    //!< the folder suggested for each, if any
   QStringList notes;      //!< why a stack has no folder suggested
   QStringList offered;    //!< the folders there are to choose from
   QString root;           //!< the top of the repository, with no slash
   QString current;        //!< the folder the stacks are in, below the top
   int next = 0;           //!< the next stack to ask about
   int running = 0;        //!< how many are being asked about
   int finished = 0;       //!< how many have an answer, of either kind
   bool over = false;      //!< the folders have been shown, or given up
   Assistant *assistant = nullptr;
   bool mine = false;      //!< the assistant is ours to delete
   QPointer<Backgroundjob> work;   //!< the asking, as the user sees it
   };


void Desktopwidget::suggestFolder (void)
   {
   if (!Assistant::enabled ())
      return;

   // one lot at a time, as for names
   std::shared_ptr<FoldersJob> running = _filing.lock ();

   if (running && !running->over)
      {
      emit newContents (tr ("Folders are still being asked for"));
      return;
      }

   QModelIndexList list = _view->getSelectedListSource ();

   if (list.isEmpty ())
      {
      QModelIndex sind = _view->getSelectedItem (true);

      if (sind.isValid ())
         list << sind;
      }
   if (list.isEmpty ())
      return;

   /* the folders to choose from are those offered when scanning: every
      folder, leaving out the ones named for another year or month */
   auto job = std::make_shared<FoldersJob> ();
   QStringList missing;
   QString root;

   job->offered = findFolders (QString (), root, missing);
   while (root.endsWith ('/'))
      root.chop (1);
   job->root = root;
   if (job->offered.isEmpty ())
      {
      emit newContents (tr ("There are no folders here to file stacks in"));
      return;
      }
   if (job->offered.size () > Assistant::folder_max)
      {
      emit newContents (tr ("There are too many folders for the assistant "
         "to choose between (%1; the most is %2)").arg (job->offered.size ())
         .arg (int (Assistant::folder_max)));
      return;
      }

   QString dir = QDir::cleanPath (_contents->getDirPath ());

   job->current = dir.startsWith (root + "/") ? dir.mid (root.size () + 1)
                                              : QString ();
   for (const QModelIndex &ind : list)
      {
      File *f = _contents->getFile (ind);

      if (!f)
         continue;
      job->stacks << QPersistentModelIndex (ind);
      job->names << f->stackLeaf ();
      job->folders << QString ();
      job->notes << QString ();
      }
   if (job->stacks.isEmpty ())
      return;
   job->assistant = _assistant ? _assistant : new Assistant (nullptr, this);
   job->mine = !_assistant;
   _filing = job;

   job->work = new Backgroundjob (tr ("Suggesting folders"), this);
   job->work->setStoppable (true);
   job->work->setProgress (0, job->stacks.size ());
   connect (job->work.data (), &Backgroundjob::stopAsked, this,
            [this, job] () {
      if (job->over)
         return;
      job->over = true;
      job->work->deleteLater ();
      if (job->mine)
         job->assistant->deleteLater ();
      emit newContents (tr ("Stopped"));
   });
   emit newContents (job->stacks.size () == 1
      ? tr ("Asking the assistant for a folder...")
      : tr ("Asking the assistant for %1 folders...")
           .arg (job->stacks.size ()));

   // any on a server are brought here first, without waiting
   QPointer<Desktopwidget> self (this);

   _contents->fetchStacksLater (list, [self, job] (err_info *err) {
      if (!self || job->over)
         return;
      if (self->_main->complain (err))
         {
         job->over = true;
         if (job->work)
            job->work->deleteLater ();
         if (job->mine)
            job->assistant->deleteLater ();
         return;
         }
      self->folderNext (job);
   });
   }


void Desktopwidget::folderNext (std::shared_ptr<FoldersJob> job)
   {
   QPointer<Desktopwidget> self (this);
   QString today = QDate::currentDate ().toString (Qt::ISODate);

   // as nameNext(): an answer can come at once and bring us back here
   while (!job->over && job->running < Assistant::name_parallel
          && job->next < job->stacks.size ())
      {
      int row = job->next++;
      auto answered = [self, job, row] (const QString &folder,
                                        const QString &note) {
         if (!self || job->over)
            return;
         job->folders [row] = folder;
         job->notes [row] = !folder.isEmpty () ? QString ()
            : note.isEmpty () ? tr ("none fits") : note;
         job->running--;
         job->finished++;
         if (job->work)
            job->work->setProgress (job->finished, job->stacks.size ());
         if (job->stacks.size () > 1)
            emit self->newContents (tr ("Asking the assistant for folders: "
               "%1 of %2").arg (job->finished).arg (job->stacks.size ()));
         self->folderNext (job);
      };

      job->running++;
      if (!job->stacks [row].isValid ())
         {
         answered (QString (), tr ("gone"));
         continue;
         }

      // the same text as a name is asked for from
      gatherNamePages (job->stacks [row],
                       [self, job, row, answered, today] (
                          const QStringList &pages) {
         QString text = Assistant::nameText (pages);

         if (!self || job->over)
            return;
         if (!job->stacks [row].isValid ())
            answered (QString (), tr ("gone"));
         else if (text.isEmpty ())
            answered (QString (), tr ("no text"));
         else
            job->assistant->suggestFolder (text, job->names [row],
                                           job->offered, today, self,
                                           answered);
      });
      }
   if (!job->over && job->finished == job->stacks.size ())
      showFolders (job);
   }


void Desktopwidget::showFolders (std::shared_ptr<FoldersJob> job)
   {
   if (job->over)
      return;
   job->over = true;
   if (job->work)
      job->work->deleteLater ();
   if (job->mine)
      job->assistant->deleteLater ();

   // with nothing suggested there is nothing to check: say why
   bool any = false;

   for (const QString &folder : job->folders)
      any |= !folder.isEmpty ();
   if (!any)
      {
      QStringList why = job->notes;

      why.removeDuplicates ();
      why.removeAll (QString ());
      emit newContents (tr ("No folder was suggested: %1")
                           .arg (why.join ("; ")));
      return;
      }

   /* the window does not stop anything else being done: it is there to
      be checked when the user is ready */
   Foldersdialog *dialog = new Foldersdialog (this);

   dialog->setAttribute (Qt::WA_DeleteOnClose);
   dialog->setFolders (job->offered, job->current);
   dialog->setStacks (job->names, job->folders, job->notes);
   emit newContents (tr ("The assistant suggests folders for %n stack(s)",
                         "", job->folders.size () - job->folders.count (
                                                        QString ())));
   connect (dialog, &QDialog::accepted, this, [this, dialog, job] () {
      fileStacks (job, dialog->folders ());
   });
   dialog->show ();
   }


void Desktopwidget::fileStacks (std::shared_ptr<FoldersJob> job,
                                const QStringList &folders)
   {
   /* the stacks for each folder go together. They are found again by
      where they now are, as the first lot to go changes where the rest
      are in the list */
   QMap<QString, QList<QPersistentModelIndex>> lots;
   int count = 0;

   for (int row = 0; row < job->stacks.size (); row++)
      if (!folders.value (row).isEmpty () && job->stacks [row].isValid ())
         lots [folders [row]] << job->stacks [row];
   if (lots.isEmpty ())
      return;

   ActivityBy by (_contents->getUndoStack (), Activity::W_assistant);
   int total = 0;

   for (const auto &lot : lots)
      total += lot.size ();
   _contents->getUndoStack ()->beginMacro (
      total == 1 ? tr ("File stack") : tr ("File stacks (%1)").arg (total));
   for (auto it = lots.constBegin (); it != lots.constEnd (); ++it)
      {
      QModelIndexList list;
      QString dir = job->root + "/" + it.key () + "/";
      QStringList made;

      for (const QPersistentModelIndex &stack : it.value ())
         if (stack.isValid ())
            list << QModelIndex (stack);
      if (list.isEmpty ())
         continue;
      _contents->moveToDir (list, list [0].parent (), dir, made);
      count += list.size ();
      }
   _contents->getUndoStack ()->endMacro ();
   emit newContents (count == 1 ? tr ("Filed 1 stack")
                                : tr ("Filed %1 stacks").arg (count));
   }


void Desktopwidget::showNames (std::shared_ptr<NamesJob> job)
   {
   if (job->over)
      return;
   job->over = true;
   if (job->work)
      job->work->deleteLater ();
   if (job->mine)
      job->assistant->deleteLater ();

   // with nothing suggested there is nothing to check: say why
   bool any = false;

   for (const QString &name : job->names)
      any |= !name.isEmpty ();
   if (!any)
      {
      QStringList why = job->notes;

      why.removeDuplicates ();
      why.removeAll (QString ());

      // one stack says what went wrong in full, as there is room to
      if (job->stacks.size () > 1)
         emit newContents (tr ("No names were suggested: %1")
                              .arg (why.join ("; ")));
      else if (why.value (0) == tr ("no text"))
         emit newContents (tr ("This stack's first pages have no text to "
                               "name it from"));
      else
         emit newContents (why.value (0));
      return;
      }

   /* The name for one stack is offered in the box where names are typed,
      to be accepted with Enter, so long as nothing has moved on while it
      was asked for: the stack is still the one selected, in the folder
      shown, and no other name is being typed. Otherwise that would take
      the user away from what they have gone on to */
   if (job->stacks.size () == 1)
      {
      QModelIndex sind = job->stacks [0];
      QModelIndex ind = sind;

      if (ind.isValid ())
         _modelconv->indexToProxy (ind.model (), ind);
      if (ind.isValid () && ind.parent () == _view->rootIndex ()
          && !_view->editing ()
          && _view->getSelectedListSource () == QModelIndexList ({sind}))
         {
         emit newContents (tr ("Suggested name: press Enter to accept it, "
                               "or Esc to keep the old one"));

         /* the facts go with the name: they are kept if the name is
            accepted, whatever it is changed to, and dropped if it is not */
         _contents->offerFacts (sind, job->facts [0]);
         _view->renameStack (ind, job->names [0]);
         return;
         }
      }

   /* Otherwise the names are shown in a window, which does not get in
      the way: whatever is being done can be finished first */
   Namesdialog *dialog = new Namesdialog (this);

   dialog->setAttribute (Qt::WA_DeleteOnClose);
   dialog->setNames (job->current, job->names, job->notes);
   dialog->setFacts (job->facts);
   connect (dialog, &QDialog::accepted, this, [this, job, dialog] () {
      const QStringList names = dialog->names ();
      const QList<Docfacts> facts = dialog->facts ();
      QModelIndexList list;
      QStringList wanted;
      QList<Docfacts> keep;

      // a stack which is ticked gets its facts, new name or not
      for (int i = 0; i < names.size () && i < job->stacks.size (); i++)
         if (job->stacks [i].isValid ()
             && (!names [i].isEmpty () || !facts.value (i).isEmpty ()))
            {
            list << QModelIndex (job->stacks [i]);
            wanted << names [i];
            keep << facts.value (i);
            }

      // what is accepted here is the assistant's doing
      ActivityBy by (_contents->getUndoStack (), Activity::W_assistant);
      int count = _contents->renameStacks (list, wanted, keep);

      emit newContents (count == 1 ? tr ("Named 1 stack")
                                   : tr ("Named %1 stacks").arg (count));
   });
   emit newContents (job->stacks.size () == 1
                        ? tr ("Check the name suggested")
                        : tr ("Check the names suggested"));
   dialog->show ();
   dialog->raise ();
   }


void Desktopwidget::nameBoxClosed ()
   {
   _contents->offerFacts (QModelIndex (), Docfacts ());
   }


void Desktopwidget::gatherNamePages (const QModelIndex &sind,
      std::function<void (const QStringList &pages)> done)
   {
   File *f = _contents->getFile (sind);

   if (!f)
      {
      done (QStringList ());
      return;
      }

   // what the first pages say, and which of them say nothing
   QStringList pages;
   QList<int> silent;
   int count;

   f->load ();
   count = qMin (f->pagecount (), int (Assistant::name_look_pages));
   for (int i = 0; i < count; i++)
      {
      pages << pageText (f, i);
      if (pages.last ().isEmpty ())
         silent << i;
      }

   /* With enough to go on, ask. Otherwise read the pages which say
      nothing: they may not have been read yet, and the title of a book is
      often on the third page or so, in type which can be read, when the
      cover's cannot */
   std::function<QString (QImage &, OcrPage &)> engine = _name_engine;

   if (count - silent.size () >= Assistant::name_pages)
      silent.clear ();
   if (!silent.isEmpty () && !engine)
      {
      err_info *err;

      /* tesseract is run afresh for each page, so one of our own can read
         several at once; any other engine is busy with other things */
      if (dynamic_cast<Ocrtess *> (Ocr::getOcr (err)))
         {
         auto tess = std::make_shared<Ocrtess> ();

         engine = [tess] (QImage &image, OcrPage &page)
            {
            err_info *err = tess->imageToPage (image, page);

            return err ? QString (err->errstr) : QString ();
            };
         }
      }
   if (silent.isEmpty () || !engine)
      {
      done (pages);
      return;
      }

   /* what is read is used for the name and not kept: reading the stack
      in the background, which keeps it, is under way or can be asked for */
   struct Reading
      {
      QPersistentModelIndex stack;
      QStringList pages;
      int left = 0;
      };
   auto reading = std::make_shared<Reading> ();

   reading->stack = sind;
   reading->pages = pages;
   for (int pagenum : silent)
      {
      QImage image;
      QSize size, true_size;
      int bpp;

      if (f->getImage (pagenum, false, image, size, true_size, bpp, false)
          || image.isNull ())
         continue;

      auto *watcher = new QFutureWatcher<QString> (this);

      reading->left++;
      connect (watcher, &QFutureWatcher<QString>::finished, this,
               [watcher, reading, pagenum, done] () {
         reading->pages [pagenum] = watcher->result ();
         watcher->deleteLater ();
         if (!--reading->left)
            done (reading->pages);
      });
      watcher->setFuture (QtConcurrent::run ([engine, image] () mutable {
         OcrPage page;

         return engine (image, page).isEmpty () ? page.text ().trimmed ()
                                                : QString ();
      }));
      }
   if (reading->left)
      emit newContents (tr ("Reading the stack's first pages..."));
   else
      done (pages);
   }


void Desktopwidget::suggestSplit (void)
   {
   QModelIndex sind = _view->getSelectedItem (true);
   File *f = _contents->getFile (sind);

   if (!f || !Assistant::enabled ())
      return;

   /* a stack on a server may not all be here, so bring it here first,
      without waiting; a local one is asked about at once */
   QPersistentModelIndex stack (sind);
   QPointer<Desktopwidget> self (this);

   _contents->fetchStacksLater (QModelIndexList () << sind,
                                [self, stack] (err_info *err) {
      if (!self || self->_main->complain (err) || !stack.isValid ())
         return;
      self->askSplit (stack);
   });
   }


void Desktopwidget::askSplit (const QModelIndex &sind)
   {
   File *f = _contents->getFile (sind);

   if (!f)
      return;

   // what each page says: a page with nothing goes with the one before
   QStringList pages;
   bool any = false;

   f->load ();
   for (int i = 0; i < f->pagecount (); i++)
      {
      pages << pageText (f, i);
      any |= !pages.last ().isEmpty ();
      }
   if (pages.size () < 2)
      return;
   if (!any)
      {
      emit newContents (tr ("This stack has no text to divide it by: use "
                            "Read text (OCR) first"));
      return;
      }

   Assistant *assistant = _assistant ? _assistant
                                     : new Assistant (nullptr, this);
   bool mine = !_assistant;
   QPersistentModelIndex stack (sind);
   int pagecount = pages.size ();

   emit newContents (tr ("Asking the assistant how to divide the stack..."));
   assistant->suggestSplit (pages, nameExamples (f), this,
                            [this, stack, assistant, mine, pagecount] (
                               const QList<Assistant::Doc> &docs,
                               const QString &error) {
      if (mine)
         assistant->deleteLater ();
      if (!error.isEmpty ())
         {
         emit newContents (error);
         return;
         }

      // the stack may have gone, or changed, meanwhile
      File *f = stack.isValid () ? _contents->getFile (stack) : nullptr;

      if (!f || f->pagecount () != pagecount)
         return;
      if (docs.size () < 2)
         {
         emit newContents (tr ("The assistant found only one document in "
                               "this stack"));
         return;
         }

      // show what it suggests, with the first page of each document
      Splitdialog *dialog = new Splitdialog (this);

      dialog->setAttribute (Qt::WA_DeleteOnClose);
      dialog->setDocs (docs, pagecount);
      for (const Assistant::Doc &doc : docs)
         {
         QPixmap pixmap;

         if (!f->getPreviewPixmap (doc.first, pixmap, false)
             && !pixmap.isNull ())
            dialog->setThumbnail (doc.first, pixmap);
         }
      emit newContents (tr ("The assistant suggests %n document(s)", "",
                            docs.size ()));
      connect (dialog, &QDialog::accepted, this, [this, dialog, stack] () {
         QList<Assistant::Doc> docs = dialog->docs ();
         QModelIndex ind = stack;
         QList<int> firsts;
         QStringList names;
         QList<Docfacts> facts;

         if (!ind.isValid () || docs.size () < 2)
            return;
         facts << docs [0].facts;
         for (const Assistant::Doc &doc : docs.mid (1))
            {
            firsts << doc.first;
            names << doc.name;
            facts << doc.facts;
            }
         ActivityBy by (_contents->getUndoStack (), Activity::W_assistant);

         if (!_contents->splitStack (ind, firsts, names, docs [0].name,
                                     facts))
            emit newContents (tr ("The stack has changed, so cannot be "
                                  "divided this way"));
      });
      dialog->open ();
   });
   }


void Desktopwidget::renamePage (void)
   {
   QModelIndex index = _view->getSelectedItem ();

   _view->setCurrentIndex (index);
   _view->renamePage (index);
   }


void Desktopwidget::stackLeft (void)
   {
   QModelIndex ind = _view->getSelectedItem ();

   if (!ind.isValid ())
      return;

   QModelIndex parent = ind.parent ();
   int count = ind.model ()->rowCount (parent);
   int row = ind.row ();

   if (row > 0)
      row--;
   else if (count)
      row = count - 1;
   if (count)
      {
      _view->setSelectionRange (row, 1);
      _view->scrollTo (ind.model ()->index (row, 0, parent));
      }
   }


void Desktopwidget::stackRight (void)
   {
   QModelIndex ind = _view->getSelectedItem ();

   if (!ind.isValid ())
      return;

   QModelIndex parent = ind.parent ();
   int count = ind.model ()->rowCount (parent);
   int row = ind.row ();

   if (row < count - 1)
      row++;
   else if (count)
      row = 0;
   if (count)
      {
      _view->setSelectionRange (row, 1);
      _view->scrollTo (ind.model ()->index (row, 0, parent));
      }
   }


void Desktopwidget::pageLeft (void)
   {
   QModelIndex ind = _view->getSelectedItem ();

   if (ind.isValid ())
      {
      pageLeft (ind);
      _view->scrollTo (ind);
      }
   }


void Desktopwidget::pageRight (void)
   {
   QModelIndex ind = _view->getSelectedItem ();

   if (ind.isValid ())
      {
      pageRight (ind);
      _view->scrollTo (ind);
      }
   }

void Desktopwidget::activateSearch()
{
   if (!_toolbar->searchEnabled())
      searchInFolders();
}

#if 0
bool Desktopwidget::eventFilter (QObject *watched_object, QEvent *e)
   {
   bool filtered = false;

   if (e->type () == QEvent::KeyPress)
      {
      QKeyEvent* k = (QKeyEvent*) e;

      if (k->key () == Qt::Key_Escape)
         {
         qDebug() << "here";
         filtered = true; //eat event
         }
      }
  return filtered;
  }
#endif

void Desktopwidget::showImports(const QString& path)
{
   qDebug() << "import" << path;
   Measure *meas = _view->getMeasure();

   QModelIndex sind = _contents->showFilesIn(path, getRootDirectory(), meas);

   QModelIndex ind = sind;
   _modelconv->indexToProxy(ind.model (), ind);
   _view->setRootIndex(ind);

   specialView(QString("Showing the contents of %1").arg(path));

   // Set the focus so that Escape works
   _views->currentWidget ()->setFocus ();

   _view->scrollToTop();
   _showing_imports = true;
}

void Desktopwidget::addPapers(const QStringList &paths,
                              const QStringList &from, const QString &folder,
                              QObject *context,
                              std::function<void(int, const QString &)> done)
{
   QPointer<QObject> there(context);
   auto fail = [there, done](const QString &error) {
      if (there)
         done(0, error);
   };
   QModelIndex root = _model->findRoot(_model->index(_path));

   if (!root.isValid()) {
      fail(tr("there is no folder open to add them to"));
      return;
   }

   auto open = [this, there, paths, from, done,
                fail](const QModelIndex &ind) {
      if (!there)
         return;
      openFolder(ind);
      whenListed([this, there, paths, from, done,
                  fail](const QModelIndex &desk) {
         if (!there)
            return;
         if (!desk.isValid()) {
            fail(tr("the folder was closed before they were added"));
            return;
         }
         _contents->addFilesFrom(paths, from, desk,
                                 [there, done](const QStringList &names,
                                               const QString &error) {
            if (there)
               done(names.size(), error);
         });
      });
   };

   if (folder.isEmpty()) {
      open(getDirIndex(_path));
      return;
   }

   QString top = _model->data(root, Dirmodel::FilePathRole).toString();
   QString path = top + "/" + folder;
   QModelIndex ind = getDirIndex(path);

   if (ind.isValid()) {
      open(ind);
      return;
   }
   if (!Dirmodel::isServerPath(top)) {
      // this says what is wrong, if anything is
      if (newDir(path, ind))
         open(ind);
      else
         fail(tr("the folder '%1' cannot be made").arg(folder));
      return;
   }

   /* the folder may be there, but not in the tree yet, in which case it
      cannot be made; so see whether it turns up */
   makeFolderLater(path, this, [this, path, folder, open,
                                fail](const QString &error) {
      dirIndexLater(path, this, [folder, open, fail,
                                 error](const QModelIndex &found) {
         if (found.isValid())
            open(found);
         else
            fail(tr("the folder '%1' cannot be opened: %2").arg(folder,
                 error.isEmpty() ? tr("the server does not list it")
                                 : error));
      });
   });
}

void Desktopwidget::openFolder(const QModelIndex &ind)
{
   QString path = _model->data(_dir_proxy->mapToSource(ind),
                               Dirmodel::FilePathRole).toString();

   // the results of a search, or files to import, are not a folder
   if (_path != path || _toolbar->searchEnabled()) {
      normalView();
      selectDir(ind, true);
   }
}

void Desktopwidget::whenListed(
      std::function<void(const QModelIndex &desk)> done)
{
   QPersistentModelIndex desk(_view->rootIndexSource());

   if (!_contents->isListing(desk)) {
      done(desk);
      return;
   }

   auto called = std::make_shared<bool>(false);
   auto listed = std::make_shared<QMetaObject::Connection>();
   auto once = [called, listed, done](const QModelIndex &ind) {
      if (*called)
         return;
      *called = true;
      QObject::disconnect(*listed);
      done(ind);
   };

   *listed = connect(_contents, &Desktopmodel::deskListed, this,
                     [this, desk, once](const QModelIndex &) {
      if (!desk.isValid() || !_contents->isListing(desk))
         once(desk);
   });

   // it may never come
   QTimer::singleShot(kFindDirMs, this, [once]() { once(QModelIndex()); });
}

const QString Desktopwidget::getRootDirectory()
{
   // Get the top-level dirname of the the root
   QModelIndex root = getRootIndex();
   if (root == QModelIndex())
      return "";
   QString root_path = _model->data(root, Dirmodel::FilePathRole).toString();

   return root_path;
}

const QModelIndex Desktopwidget::getRootIndex()
{
   // Find out which directory is currently selected
   QModelIndex ind = _dir->menuGetModelIndex();

   if (ind == QModelIndex())
      return QModelIndex();

   QModelIndex src_ind = _dir_proxy->mapToSource(ind);

   // Get the top-level dirname of that
   QModelIndex root = _model->findRoot(src_ind);

   return root;
}

TreeItem *Desktopwidget::ensureCache()
{
   // Find out which directory is currently selected
   QModelIndex ind = _dir->menuGetModelIndex();

   if (ind == QModelIndex())
      return nullptr;

   QModelIndex src_ind = _dir_proxy->mapToSource(ind);

   // Get the top-level dirname of that
   QModelIndex root = _model->findRoot(src_ind);

   Operation op("Scanning folders", 0, this);
   return _model->ensureCache(root, &op);
}

QModelIndex Desktopwidget::getDirIndex(const QString dirname)
{
   QModelIndex src_ind = _model->index(dirname);
   QModelIndex ind = _dir_proxy->mapFromSource(src_ind);

   return ind;
}

void Desktopwidget::dirIndexLater(const QString &path, QObject *context,
                                  std::function<void(const QModelIndex &)> done)
{
   QModelIndex ind = getDirIndex(path);

   if (ind.isValid()) {
      done(ind);
      return;
   }

   /* each try asks for the next folder on the way to be listed, if it is
      on a server, so try again until all of them have come, for a while */
   QPointer<Desktopwidget> self(this);
   QTimer *timer = new QTimer(context);
   auto since = std::make_shared<QElapsedTimer>();

   since->start();
   connect(timer, &QTimer::timeout, context,
           [self, timer, since, path, done]() {
      if (!self) {
         timer->deleteLater();
         return;
      }

      QModelIndex found = self->getDirIndex(path);

      if (!found.isValid() && since->elapsed() < kFindDirMs)
         return;
      timer->stop();
      timer->deleteLater();
      done(found);
   });
   timer->start(100);
}

void Desktopwidget::setDirFilter(bool active)
{
   _dir_proxy->setActive(active);
}

Toolbar::Toolbar(QWidget* parent, Qt::WindowFlags fl)
   : QFrame(parent, fl)
{
   setupUi(this);
   utilSetIcons(this);

   // When ESC is pressed, clear the field
   QStateMachine *machine = new QStateMachine(this);
   QState *s1 = new QState(machine);

   // We seem to get the key release for Esc but never the key press. This may
   // be due to a dialog consuming it
   pressed_esc = new QKeyEventTransition(match, QEvent::KeyRelease,
                                         Qt::Key_Escape);
   s1->addTransition(pressed_esc);
   machine->setInitialState(s1);
   machine->start();

   searching->hide();

   // this is pale blue whatever the colours in use, so its text is dark
   QPalette pal = searchLabel->palette();

   pal.setColor(QPalette::WindowText, Qt::black);
   searchLabel->setPalette(pal);
}

Toolbar::~Toolbar()
{
}

void Toolbar::setSearchEnabled(bool enable)
{
   searching->setVisible(enable);
}

bool Toolbar::searchEnabled()
{
   return searching->isVisible();
}

void Toolbar::setFilterEnabled(bool enable)
{
   cancelFilter->setEnabled(enable);
   match->setEnabled(enable);
}
