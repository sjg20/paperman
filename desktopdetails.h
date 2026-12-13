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

#pragma once

#include <QAbstractProxyModel>
#include <QDateTime>
#include <QHash>
#include <QPersistentModelIndex>
#include <QTreeView>

class QSortFilterProxyModel;
class Desktopview;

/** The stacks in one folder of the desktop, as a table with a column for
   each detail: name, pages, size and when last changed.

   It sits over the model the desktop's view shows, taking the stacks
   under one folder (the root) as its rows. A stack's size and time come
   from its file, so are fetched only for the rows which are asked about,
   and kept until the stack changes */
class Desktopcolumns : public QAbstractProxyModel
   {
   Q_OBJECT
public:
   enum e_column
      {
      Col_name,
      Col_pages,
      Col_size,
      Col_modified,

      Col_count
      };

   enum
      {
      //! the value to sort a column by: a number or time, not the text
      Role_sort = Qt::UserRole + 1000
      };

   Desktopcolumns (QObject *parent = nullptr);

   void setSourceModel (QAbstractItemModel *model) override;

   /** shows the stacks under @p root, an index in the source model */
   void setRoot (const QModelIndex &root);

   QModelIndex root () const { return _root; }

   QModelIndex index (int row, int column,
                      const QModelIndex &parent = QModelIndex ()) const override;
   QModelIndex parent (const QModelIndex &child) const override;
   int rowCount (const QModelIndex &parent = QModelIndex ()) const override;
   int columnCount (const QModelIndex &parent = QModelIndex ()) const override;
   bool hasChildren (const QModelIndex &parent = QModelIndex ()) const override;
   QModelIndex mapToSource (const QModelIndex &proxy) const override;
   QModelIndex mapFromSource (const QModelIndex &source) const override;
   QVariant data (const QModelIndex &index,
                  int role = Qt::DisplayRole) const override;
   bool setData (const QModelIndex &index, const QVariant &value,
                 int role = Qt::EditRole) override;
   QVariant headerData (int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;
   Qt::ItemFlags flags (const QModelIndex &index) const override;

private slots:
   void sourceDataChanged (const QModelIndex &top_left,
                           const QModelIndex &bottom_right);
   void sourceRowsAboutToBeInserted (const QModelIndex &parent, int first,
                                     int last);
   void sourceRowsInserted (const QModelIndex &parent);
   void sourceRowsAboutToBeRemoved (const QModelIndex &parent, int first,
                                    int last);
   void sourceRowsRemoved (const QModelIndex &parent);
   void sourceAboutToChange ();
   void sourceChanged ();

private:
   //! what is known of a stack's file
   struct Facts
      {
      qint64 size = 0;
      QDateTime modified;
      };

   //! returns the facts of the stack at @p source, fetching them if needed
   const Facts &facts (const QModelIndex &source) const;

   QPersistentModelIndex _root;
   mutable QHash<QString, Facts> _facts;  //!< by file name
   bool _inserting = false;
   bool _removing = false;
   bool _resetting = false;
   };


/** A list of the stacks in the folder shown, a row each, with their
   details in columns which can be sorted.

   It is another way of showing what the desktop's view shows, so it
   follows that view: the same folder, and the same stacks selected, in
   whichever of the two the user picks them. Whatever acts on the
   stacks selected in the view therefore acts on those picked here */
class Desktopdetails : public QTreeView
   {
   Q_OBJECT
public:
   Desktopdetails (QWidget *parent = nullptr);

   /** follows @p view: shows the folder it shows, and keeps the same
      stacks selected as it does */
   void follow (Desktopview *view);

   //! returns the index in the view's model of @p index, one of ours
   QModelIndex toView (const QModelIndex &index) const;

   //! returns our index for @p index, in the view's model, in column @p col
   QModelIndex fromView (const QModelIndex &index,
                         int col = Desktopcolumns::Col_name) const;

   //! starts editing the name of the stack at @p index, in the view's model
   void renameStack (const QModelIndex &index);

   Desktopcolumns *columns () const { return _columns; }

signals:
   //! the menu for the stack at @p index, in the view's model, is wanted
   void popupMenu (QModelIndex &index);

   //! the stack at @p index, in the view's model, is to be opened
   void stackOpened (const QModelIndex &index);

   void escapePressed ();

protected:
   void contextMenuEvent (QContextMenuEvent *event) override;
   void keyReleaseEvent (QKeyEvent *event) override;
   void startDrag (Qt::DropActions supported) override;
   void showEvent (QShowEvent *event) override;
   void hideEvent (QHideEvent *event) override;

private slots:
   //! the view shows another folder
   void followRoot ();

   //! the view's selection or current stack has changed
   void fromViewSelection ();

   //! ours has changed
   void toViewSelection ();

   void saveHeader ();

private:
   Desktopview *_view = nullptr;
   Desktopcolumns *_columns;
   QSortFilterProxyModel *_sorted;
   bool _syncing = false;  //!< true while copying one selection to the other
   };
