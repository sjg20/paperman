/* Implementation of a list of folders */

#include <QApplication>
#include <QHeaderView>
#include <QKeyEvent>
#include <QMessageBox>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QTimer>
#include <QPointer>

#include "folderlist.h"
#include "foldersel.h"
#include "mainwidget.h"

Folderlist::Folderlist(Foldersel *foldersel, QWidget *parent)
    : QTableView(parent), _foldersel(foldersel),
    _parent(parent)
{
   _parent = parent;
   _main = nullptr;   // not known yet
   _model = new QStandardItemModel(1, 1, parent);
   setModel(_model);
   _valid = false;
   _awaiting_user = false;
   _searching = false;

   horizontalHeader()->hide();
   verticalHeader()->hide();

   // Set the default row height to 0 so that it will be as small as possible
   // while still making the text visible
   verticalHeader()->setDefaultSectionSize(0);
   setShowGrid(false);

   setSelectionBehavior(QTableView::SelectRows);
   setSelectionMode(QTableView::SingleSelection);
   setEditTriggers(QTableView::NoEditTriggers);

   hide();

   connect(this, SIGNAL(keypressReceived(QKeyEvent *)),
           this, SLOT(keypressFromFolderList(QKeyEvent *)));
   connect(this, SIGNAL(selectItem(const QModelIndex&)),
           this, SLOT(selectDir(const QModelIndex&)));
   connect(_foldersel, SIGNAL(textChanged(const QString&)),
           this, SLOT(foldersel_textChanged(const QString&)));

   _timer = new QTimer (this);
   connect (_timer, SIGNAL(timeout()), this, SLOT(checkFolders()));
   _timer->start(200); // check 5 times a second
}

Folderlist::~Folderlist()
{
}

void Folderlist::setMainwidget(Mainwidget *main)
{
   _main = main;
}

void Folderlist::keypressFromFolderList(QKeyEvent *evt)
{
   QApplication::postEvent(_foldersel, evt);
}

void Folderlist::keyPressEvent(QKeyEvent *old)
{
   bool send = true;     // send to folderName field
   bool pass_on = old->key() != Qt::Key_Tab;  // pass on to QTableView

   if (send) {
      QKeyEvent *evt = new QKeyEvent(old->type(), old->key(), old->modifiers(),
                                     old->text(), old->isAutoRepeat(),
                                     old->count());

      // Send the keypress to the folderName field
      emit keypressReceived(evt);
   }

   if (pass_on)
      QTableView::keyPressEvent(old);
}

void Folderlist::mousePressEvent(QMouseEvent *evt)
{
   QTableView::mousePressEvent(evt);

   // show the folder
   QPoint point = evt->pos() + QPoint(horizontalScrollBar()->value(),
                                      verticalScrollBar()->value());
   QModelIndex ind = indexAt(point);
   if (ind != QModelIndex())
      emit selectItem(ind);
}

QModelIndex Folderlist::selected()
{
   QModelIndexList sel = selectedIndexes();

   if (sel.size())
      return sel[0];

   return QModelIndex();
}

void Folderlist::showFolders()
{
   // Get a rectangle the same size as folderName but starting below it
   QRect rect = _foldersel->geometry();
   rect.translate(QPoint(0, rect.height()));

   // extend it to the bottom of the dialog
   rect.setBottom(_parent->geometry().bottom());

   // place the folders list in the right place
   move(rect.topLeft());
   resize(rect.size());
   horizontalHeader()->resizeSection(0, rect.width());
   show();
}

void Folderlist::showNote(const QString& text)
{
   _model->removeRows(0, _model->rowCount(QModelIndex()), QModelIndex());
   _model->insertRows(0, 1, QModelIndex());
   _model->setData(_model->index(0, 0, QModelIndex()), text);
   resizeColumnToContents(0);
   showFolders();
   _valid = false;
}

void Folderlist::searchForFolders(const QString& match)
{
   QStringList folders;
   bool valid = false;
   int row;

   /* the folders of a repository on a server come from the server, so ask
      for them once, the first time the list is wanted; the search is done
      again once they come */
   if (!_fetched && _main) {
      QPointer<Folderlist> self(this);

      _fetched = true;
      _fetching = _main->fetchFolders(this, [self](const QString &error) {
         if (!self)
            return;
         self->_fetching = false;
         self->_fetchError = error;
         self->foldersel_textChanged(self->_foldersel->text());
      });
   }
   if (_fetching) {
      showNote(tr("<finding folders...>"));
      return;
   }
   if (!_fetchError.isEmpty()) {
      showNote(tr("<cannot list the folders: %1>").arg(_fetchError));
      return;
   }

   // We want at least three characters for a match
   if (match.length() >= 3) {
      folders = _main->findFolders(match, _path, _missing);
      if (_path.isEmpty())
         return;
      valid = true;
   }

   // put the folder list into the model
   _model->removeRows(0, _model->rowCount(QModelIndex()), QModelIndex());

   for (row = 0; row < _missing.size(); row++) {
      _model->insertRows(row, 1, QModelIndex());
      _model->setData(_model->index(row, 0, QModelIndex()),
                      QString("<Add: %1>").arg(_missing[row]));
   }
   for (int i = 0; i < folders.size(); i++) {
      _model->insertRows(row + i, 1, QModelIndex());
      _model->setData(_model->index(row + i, 0, QModelIndex()),
                      folders[i]);
   }

   if (folders.size()) {
      /* a folder is suggested to go with one which matches, such as this
         year's to go with last year's, so it may not match itself. What
         was typed is then the name of one which is there */
      int first = 0;

      while (first < _missing.size()
             && !_missing[first].contains(match, Qt::CaseInsensitive))
         first++;
      selectRow(first);
   } else {
      _model->insertRows(0, 1, QModelIndex());
      _model->setData(_model->index(0, 0, QModelIndex()),
                      valid ? "<no match>" : "<too short>");
   }

   // make sure the column is wide enough
   resizeColumnToContents(0);

   showFolders();

   if (folders.size())
      setFocus();

   _valid = folders.size() > 0;
}

void Folderlist::checkFolders()
{
   // close the folder list if the focus is in anything other than the two
   // fields dealing with the list of folders
   if (!_awaiting_user && QApplication::focusWidget() != _foldersel &&
       QApplication::focusWidget() != this && isVisible()) {
      hide();
      if (_parent->focusWidget() == this)
         _foldersel->setFocus(Qt::OtherFocusReason);
   }

   // show the folder list if focus is in folderName
   if (_valid && QApplication::focusWidget() == _foldersel &&
       !_main->isScanning()) {
      showFolders();
      setFocus(Qt::OtherFocusReason);
   }
}

bool Folderlist::createMissingDir(int item, QModelIndex& ind)
{
   const QString& fname = _missing[item];
   bool ok;

   // Adding a directory
   _awaiting_user = true;
   ok = QMessageBox::question(
            0,
            tr("Confirmation -- Paperman"),
            tr("Do you want to add directory %1").arg(fname),
            QMessageBox::Ok, QMessageBox::Cancel) == QMessageBox::Ok;
   _awaiting_user = false;
   if (!ok)
      return false;

   /* on a server, the folder is made without waiting: say so meanwhile,
      then list the folders again and say that it is there */
   QString path = _path + "/" + fname;
   QPointer<Folderlist> self(this);

   if (_main->makeFolderLater(path, this, [self, path](const QString &err) {
         if (!self)
            return;
         if (!err.isEmpty()) {
            QMessageBox::warning(nullptr, tr("Paperman"),
               tr("Could not make directory %1: %2").arg(path, err));
            self->foldersel_textChanged(self->_foldersel->text());
            return;
         }
         self->_fetched = false;
         self->foldersel_textChanged(self->_foldersel->text());
         emit self->folderMade(path);
      })) {
      showNote(tr("<making %1...>").arg(fname));
      return false;
   }

   _main->newDir(path, ind);

   // regenerate the folder list
   _searching = true;
   searchForFolders(_foldersel->text());
   _searching = false;

   return true;
}

void Folderlist::selectDir(const QModelIndex& target)
{
   if (target.row() < _missing.size()) {
      QModelIndex ind;
      QString fname;

      createMissingDir(target.row(), ind);
   } else {
      QString dir_path = _path + "/" + _model->data(target).toString();

      _main->selectDir(dir_path);
   }
}

bool Folderlist::getSelected(QModelIndex& ind, bool hiddenOk, QString *path)
{
   if (_awaiting_user)
      return false;

   bool ok = true;
   ind = QModelIndex();
   if (path)
      path->clear();
   if (_valid && (hiddenOk || isVisible())) {
      QModelIndex sel_ind = selected();

      if (sel_ind != QModelIndex()) {
         if (sel_ind.row() < _missing.size()) {
            QString fname = _missing[sel_ind.row()];

            ok = createMissingDir(sel_ind.row(), ind);
            if (ok && path)
               *path = _path + "/" + fname;
         } else {
            QString dir_path;

            dir_path = _path + "/" + _model->data(sel_ind).toString();
            ind = _main->getDirIndex(dir_path);
            if (path)
               *path = dir_path;
         }
      }
   }

   return ok;
}

bool Folderlist::getSelectedPath(QString& path)
{
   path.clear();
   if (_awaiting_user || !_valid)
      return false;

   QModelIndex sel_ind = selected();

   if (!sel_ind.isValid())
      return false;
   if (sel_ind.row() < _missing.size()) {
      QString fname = _missing[sel_ind.row()];
      QModelIndex ind;

      if (!createMissingDir(sel_ind.row(), ind))
         return false;
      path = _path + "/" + fname;
   } else {
      path = _path + "/" + _model->data(sel_ind).toString();
   }
   return true;
}

void Folderlist::foldersel_textChanged(const QString &text)
{
   if (_searching) {
      _next_search = text;
      return;
   }

   QString match = text;
   do {
      _searching = true;
      searchForFolders(match);
      _searching = false;

      match = _next_search;
      _next_search = QString();
   } while (match.size());
}

void Folderlist::scanStarting()
{
   // close the folders list
   if (!_awaiting_user)
      hide();
}

Foldersel::Foldersel(QWidget* parent)
    : QLineEdit(QString(), parent)
{
}

Foldersel::~Foldersel()
{
}

void Foldersel::focusOutEvent(QFocusEvent *)
{
   // Do nothing here, so that any selected text remains selected
}
