#include <QTreeWidget>
#include <QApplication>
#include <QDialog>
#include <QDockWidget>
#include <functional>
#include <QAbstractButton>
#include <QAction>
#include <QContextMenuEvent>
#include <QDir>
#include <QMenu>
#include <QPushButton>
#include <QPrinter>
#include <QRegularExpression>
#include <QToolButton>
#include <QFile>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFrame>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenuBar>
#include <QNetworkAccessManager>
#include <QTableWidget>
#include <QStatusBar>
#include <QBuffer>
#include <QPainter>
#include <QTextEdit>
#include <QToolBar>
#include <QLineEdit>
#include <QRadioButton>
#include <QTimer>
#include <QScopeGuard>
#include <QtTest/QtTest>

#include "activitylog.h"
#include "askpane.h"
#include "assistant.h"
#include "activitydialog.h"
#include "appearance.h"
#include "camera.h"
#include "camerapanel.h"
#include "desktopmodel.h"
#include "desktopview.h"
#include "desktopwidget.h"
#include "dirmodel.h"
#include "dirview.h"
#include "maildialog.h"
#include "mailrecord.h"
#include "mainwidget.h"
#include "mainwindow.h"
#include "pagedelegate.h"
#include "pageview.h"
#include "pagetools.h"
#include "printopt.h"
#include "pagewidget.h"
#include "pscan.h"
#include "xmlconfig.h"
#include "fakescan/fakescan.h"
#include "test_fakescan.h"
#include "backendstats.h"
#include "fakeclaude.h"
#include "fakegoogle.h"
#include "remoteharness.h"
#include "test_screenshots.h"
#include "scanformat.h"

/* the size of the pictures: big enough to show a folder's stacks beside
   a page, small enough to read on a web page without scaling down */
static const QSize kWindowSize (1440, 900);

/* call \p func with the dialog once it is up, looking every so often,
   since a dialog waits in its own loop for an answer and the test only
   gets in through a timer */
static void whenDialog (QObject *context, std::function<void (QDialog *)> func,
                        int tries = 100)
   {
   QTimer::singleShot (100, context, [context, func, tries] ()
      {
      for (QWidget *widget : QApplication::topLevelWidgets ())
         {
         QDialog *diag = qobject_cast<QDialog *> (widget);

         if (diag && diag->isVisible ())
            {
            func (diag);
            return;
            }
         }
      if (tries > 1)
         whenDialog (context, func, tries - 1);
      });
   }

void TestScreenshots::init ()
   {
   _repo = qEnvironmentVariable ("PAPERMAN_SHOTS_REPO");
   _out = qEnvironmentVariable ("PAPERMAN_SHOTS_DIR");
   if (_repo.isEmpty () || _out.isEmpty ())
      QSKIP ("set PAPERMAN_SHOTS_REPO and PAPERMAN_SHOTS_DIR to take the "
             "screenshots");
   QVERIFY (QDir ().mkpath (_out));
   Appearance::setMode (Appearance::Mode_light);

   /* a text box's cursor is drawn or not as it blinks, so keep it on,
      or the pictures differ from one run to the next */
   QApplication::setCursorFlashTime (0);

   /* a camera, so that the toolbar's camera button is drawn as it is
      when there is one */
   FakeCamera::Spec spec;

   spec.id = "fake";
   spec.name = "Document camera";
   spec.sizes = {QSize (4608, 3456), QSize (3264, 2448),
                 QSize (1600, 1200), QSize (800, 600)};
   FakeCamera::use ({spec});
   }

void TestScreenshots::cleanup ()
   {
   Appearance::setMode (Appearance::Mode_system);
   FakeCamera::use ({});
   }

void TestScreenshots::open (Mainwindow *me, const QString &folder,
                            const QString &stack)
   {
   Desktopwidget *desktop = me->getDesktop ();
   err_info *err = desktop->addDir (_repo);

   QVERIFY2 (!err, err ? err->errstr : "");
   me->resize (kWindowSize);
   me->show ();
   QVERIFY (QTest::qWaitForWindowExposed (me));

   QString path = _repo + "/";

   if (!folder.isEmpty ())
      path += folder + "/";
   QModelIndex dir = desktop->getDirIndex (path);
   QVERIFY2 (dir.isValid (), qPrintable (folder));
   desktop->selectDir (dir);
   settle ();
   if (stack.isEmpty ())
      return;

   Desktopmodel *model = desktop->getModel ();
   Desktopview *view = desktop->getView ();
   QModelIndex parent = view->rootIndex ();

   desktop->getModelconv ()->indexToSource (view->model (), parent);
   QModelIndex ind = model->index (stack, parent);
   QVERIFY2 (ind.isValid (), qPrintable (stack));
   desktop->getModelconv ()->indexToProxy (model, ind);

   /* click it, as a person would, so that the page and its text are
      shown beside the stacks */
   QTest::mouseClick (view->viewport (), Qt::LeftButton, Qt::NoModifier,
                      view->visualRect (ind).center ());
   QCOMPARE (view->currentIndex (), ind);
   settle ();

   // show the whole page beside the stacks
   desktop->_page->slotZoomFit ();
   settle ();
   }

void TestScreenshots::settle ()
   {
   /* the stacks' images and the page are drawn in the background; there
      is nothing to wait on for all of them, so give them time */
   for (int i = 0; i < 20; i++)
      {
      QTest::qWait (100);
      QCoreApplication::processEvents ();
      }
   }

void TestScreenshots::save (QWidget *widget, const QString &name)
   {
   QString path = _out + "/" + name + ".png";

   QVERIFY2 (widget->grab ().save (path), qPrintable (path));
   qInfo () << "saved" << path;
   }

QRect TestScreenshots::within (QWidget *window, QWidget *widget)
   {
   return QRect (widget->mapTo (window, QPoint (0, 0)), widget->size ());
   }

void TestScreenshots::saveParts (QWidget *window, const QString &name,
                                 const QMap<QString, QRect> &parts)
   {
   QJsonObject obj;

   for (auto it = parts.begin (); it != parts.end (); ++it)
      {
      const QRect &rect = it.value ();

      obj [it.key ()] = QJsonArray ({rect.x (), rect.y (), rect.width (),
                                     rect.height ()});
      }
   obj ["window"] = QJsonArray ({0, 0, window->width (), window->height ()});

   QString path = _out + "/" + name + ".json";
   QFile file (path);

   QVERIFY2 (file.open (QIODevice::WriteOnly), qPrintable (path));
   file.write (QJsonDocument (obj).toJson ());
   }

QMap<QString, QRect> TestScreenshots::desktopParts (Mainwindow *me)
   {
   Desktopwidget *desktop = me->getDesktop ();
   Desktopview *view = desktop->getView ();
   Pagewidget *page = desktop->_page;
   QMap<QString, QRect> parts;

   /* the menus and the main toolbar span the window, so point at the
      menus' titles and the toolbar's buttons */
   QMenuBar *menus = me->menuBar ();
   QRect titles;

   for (QAction *action : menus->actions ())
      titles |= menus->actionGeometry (action);
   parts ["menu"] = titles.translated (menus->mapTo (me, QPoint (0, 0)));
   QList<QToolBar *> bars = me->findChildren<QToolBar *> ();
   if (!bars.isEmpty ())
      {
      QRect buttons;

      for (QAction *action : bars.first ()->actions ())
         {
         QWidget *button = bars.first ()->widgetForAction (action);

         if (button && !action->isSeparator ())
            buttons |= within (me, button);
         }
      parts ["toolbar"] = buttons;
      }
   parts ["folders"] = within (me, desktop->_dir);
   parts ["stack-tools"] = within (me, desktop->_toolbar);
   QLineEdit *filter = desktop->_toolbar->findChild<QLineEdit *> ();
   if (filter)
      parts ["filter"] = within (me, filter);
   parts ["stacks"] = within (me, view);

   // the stack selected, as the view draws it
   QRect stack = view->visualRect (view->currentIndex ());
   stack.translate (view->viewport ()->mapTo (me, QPoint (0, 0)));
   parts ["stack"] = stack;

   parts ["page-tools"] = within (me, page->_tools);
   parts ["thumbnails"] = within (me, page->_pageview);
   parts ["page"] = within (me, page->_area);
   parts ["text"] = within (me, page->_ocr_edit);
   parts ["status"] = within (me, me->statusBar ());
   return parts;
   }

void TestScreenshots::testDesktop ()
   {
   Mainwindow me;

   open (&me, "bills/2026/03mar", "power bill.max");
   if (QTest::currentTestFailed ())
      return;
   save (&me, "desktop");
   saveParts (&me, "desktop", desktopParts (&me));
   }

void TestScreenshots::saveIcons (const QString &group,
                                 const QList<QAbstractButton *> &buttons)
   {
   QVERIFY (QDir ().mkpath (_out + "/icons"));
   for (QAbstractButton *button : buttons)
      {
      if (button->icon ().isNull () || !button->isVisible ())
         continue;
      QString name = button->objectName ();

      // a toolbar's buttons are named for their actions
      if (QToolButton *tool = qobject_cast<QToolButton *> (button))
         if (tool->defaultAction ())
            name = tool->defaultAction ()->objectName ();
      name.remove (QRegularExpression ("^action"));
      QString path = QString ("%1/icons/%2-%3.png").arg (_out, group,
                                                         name.toLower ());

      QVERIFY2 (button->icon ().pixmap (QSize (32, 32)).save (path),
                qPrintable (path));
      }
   }

void TestScreenshots::testToolbarIcons ()
   {
   Mainwindow me;

   open (&me, "bills/2026/03mar", "power bill.max");
   if (QTest::currentTestFailed ())
      return;

   /* each toolbar's icons, for the tables of what they do; they are
      picked up by name in doc/desktop.rst */
   Desktopwidget *desktop = me.getDesktop ();
   QList<QToolBar *> bars = me.findChildren<QToolBar *> ();

   QVERIFY (!bars.isEmpty ());
   saveIcons ("main", bars.first ()->findChildren<QAbstractButton *> ());
   saveIcons ("stack",
              desktop->_toolbar->findChildren<QAbstractButton *> ());
   saveIcons ("page",
              desktop->_page->_tools->findChildren<QAbstractButton *> ());
   }

void TestScreenshots::testDesktopDark ()
   {
   Appearance::setMode (Appearance::Mode_dark);

   Mainwindow me;

   open (&me, "bills/2026/03mar", "power bill.max");
   if (!QTest::currentTestFailed ())
      save (&me, "desktop-dark");
   }

void TestScreenshots::testPageView ()
   {
   Mainwindow me;

   open (&me, "house", "tenancy agreement 2020.max");
   if (QTest::currentTestFailed ())
      return;

   Desktopwidget *desktop = me.getDesktop ();
   Desktopview *view = desktop->getView ();
   QModelIndex ind = view->currentIndex ();
   QPoint centre = view->visualRect (ind).center ();

   QTest::mouseDClick (view->viewport (), Qt::LeftButton, Qt::NoModifier,
                       centre);
   Mainwidget *main = Mainwidget::singleton ();
   QTRY_COMPARE (main->currentWidget (), (QWidget *)main->getPage ());
   settle ();

   // turn to the page where it is signed, by clicking its thumbnail
   Pageview *pages = main->getPage ()->_pageview;
   QModelIndex signing = pages->model ()->index (52, 0);

   QVERIFY (signing.isValid ());
   pages->scrollTo (signing);
   QTest::mouseClick (pages->viewport (), Qt::LeftButton, Qt::NoModifier,
                      pages->visualRect (signing).center ());
   settle ();
   main->getPage ()->slotZoomFit ();
   settle ();
   save (&me, "page-view");
   }

void TestScreenshots::testSearch ()
   {
   Mainwindow me;

   open (&me, QString ());
   if (QTest::currentTestFailed ())
      return;

   // fill in the dialog, take its picture and press OK
   bool seen = false;

   whenDialog (this, [this, &seen] (QDialog *diag)
      {
      seen = true;
      diag->findChild<QRadioButton *> ("byText")->setChecked (true);
      diag->findChild<QLineEdit *> ("stackName")->setText ("warranty");
      save (diag, "search-dialog");
      diag->accept ();
      });
   Desktopwidget *desktop = me.getDesktop ();

   desktop->activateSearch ();
   QVERIFY (seen);
   settle ();

   // pick the manual, to show the page it was found on
   Desktopview *view = desktop->getView ();
   QModelIndex found;

   for (int row = 0; row < view->model ()->rowCount (view->rootIndex ());
        row++)
      {
      QModelIndex ind = view->model ()->index (row, 0, view->rootIndex ());

      if (ind.data ().toString ().startsWith ("dishwasher"))
         found = ind;
      }
   QVERIFY (found.isValid ());
   QTest::mouseClick (view->viewport (), Qt::LeftButton, Qt::NoModifier,
                      view->visualRect (found).center ());
   settle ();
   desktop->_page->slotZoomFit ();
   settle ();
   save (&me, "search-results");
   }

void TestScreenshots::testGoToFolder ()
   {
   Mainwindow me;

   open (&me, "bills/2026/10oct");
   if (QTest::currentTestFailed ())
      return;

   bool seen = false;

   whenDialog (this, [this, &seen] (QDialog *diag)
      {
      seen = true;
      QTest::keyClicks (diag->findChild<QLineEdit *> ("folderName"), "jun");
      QTest::qWait (300);
      save (diag, "go-to-folder");
      diag->reject ();
      });
   me.getDesktop ()->goToFolder ();
   QVERIFY (seen);
   }

/** make a command which answers as the assistant's does, and always says the
    same, so that the picture is the same and no model is asked

   \param dir     where to put it
   \param answer  what it says
   \returns the command, or empty if it cannot be made */
static QString answerWith (const QTemporaryDir &dir, const QJsonObject &answer)
   {
   QFile file (dir.path () + "/answer");
   QJsonObject reply {{"structured_output", answer}};

   if (!file.open (QIODevice::WriteOnly))
      return QString ();
   file.write ("#!/bin/sh\ncat >/dev/null\ncat <<'EOF'\n"
               + QJsonDocument (reply).toJson () + "\nEOF\n");
   file.close ();
   return file.setPermissions (QFile::ReadOwner | QFile::ExeOwner)
      ? file.fileName () : QString ();
   }


void TestScreenshots::testAskPane ()
   {
#ifdef Q_OS_WIN
   QSKIP ("the scripted answer needs a shell");
#endif
   Mainwindow me;

   open (&me, "bills/2026/03mar", "power bill.max");
   if (QTest::currentTestFailed ())
      return;
   me.resize (1700, 900);
   settle ();

   QTemporaryDir tmp;
   QJsonArray bills;

   for (const char *month : {"10oct", "09sep", "08aug", "07jul", "06jun",
                             "05may", "04apr", "03mar", "02feb", "01jan"})
      bills << QString ("bills/2026/%1/power bill.max").arg (month);

   QString command = answerWith (tmp, {
      {"answer", "These are your 10 power bills from Juniper Valley "
                 "Electric for 2026, the latest first."},
      {"show", bills}});

   QVERIFY (!command.isEmpty ());

   auto restore = qScopeGuard ([] { QSettings ().remove ("assistant"); });

   Assistant::setEnabled (true);
   Assistant::setCommand (command);

   AskPane *pane = me.showAsk ();

   QVERIFY (pane);
   QTRY_VERIFY_WITH_TIMEOUT (pane->asker ()->source ()->warning ().isEmpty (),
                             60000);
   pane->ask ("Show me the power bills for 2026");
   QTRY_VERIFY_WITH_TIMEOUT (!pane->asker ()->busy (), 30000);
   QVERIFY2 (pane->transcript ().contains ("Show the 10 stacks found"),
             qPrintable (pane->transcript ()));

   // the first of them, with its page beside it
   Desktopview *view = me.getDesktop ()->getView ();

   view->setCurrentIndex (view->model ()->index (0, 0, view->rootIndex ()));
   settle ();
   save (&me, "ask-pane");
   me.findChild<QDockWidget *> ("askDock")->close ();
   }

void TestScreenshots::testAskChanges ()
   {
#ifdef Q_OS_WIN
   QSKIP ("the scripted answer needs a shell");
#endif
   Mainwindow me;

   // three scans which have just their dates for names, all selected
   open (&me, "inbox", QString ());
   if (QTest::currentTestFailed ())
      return;
   me.resize (1700, 560);
   settle ();

   Desktopview *view = me.getDesktop ()->getView ();
   QStringList names;

   for (int i = 0; i < view->model ()->rowCount (view->rootIndex ()); i++)
      names << view->model ()->index (i, 0, view->rootIndex ())
                  .data (Desktopmodel::Role_filename).toString ();
   names.sort ();
   QCOMPARE (names.size (), 3);

   auto change = [&] (int num, const char *name, const char *folder) {
      return QJsonObject {{"stack", "inbox/" + names [num]}, {"name", name},
                          {"folder", folder}};
   };
   QTemporaryDir tmp;
   QString command = answerWith (tmp, {
      {"answer", "These go by what each one says and how the papers in each "
                 "folder are named."},
      {"changes", QJsonArray {
         change (0, "dental check-up oct26", "medical"),
         change (1, "library overdue notice oct26", "letters"),
         change (2, "recycling rules", "house")}}});

   QVERIFY (!command.isEmpty ());

   auto restore = qScopeGuard ([] { QSettings ().remove ("assistant"); });

   Assistant::setEnabled (true);
   Assistant::setCommand (command);

   AskPane *pane = me.showAsk ();

   QVERIFY (pane);
   QTRY_VERIFY_WITH_TIMEOUT (pane->asker ()->source ()->warning ().isEmpty (),
                             60000);
   view->selectAll ();
   settle ();
   pane->ask ("Name these and file them where they belong");
   QTRY_VERIFY_WITH_TIMEOUT (!pane->asker ()->busy (), 30000);

   auto *offer = pane->findChild<QFrame *> ("askChanges");

   QVERIFY (offer && !offer->isHidden ());
   settle ();
   save (me.findChild<QDockWidget *> ("askDock"), "ask-changes");
   pane->findChild<QPushButton *> ("askCancel")->click ();
   me.findChild<QDockWidget *> ("askDock")->close ();
   }

void TestScreenshots::testCameraPanel ()
   {
   Mainwindow me;

   open (&me, "bills/2026/03mar", "power bill.max");
   if (QTest::currentTestFailed ())
      return;

   // what the camera sees: a page of the stack shown, lying on a desk
   Desktopwidget *desktop = me.getDesktop ();
   Desktopmodel *model = desktop->getModel ();
   QModelIndex parent = desktop->getView ()->rootIndexSource ();
   QModelIndex ind = model->index ("power bill.max", parent);

   QVERIFY (ind.isValid ());

   File *file = model->getFile (ind);
   QImage page;
   QSize size, true_size;
   int bpp;

   QVERIFY (file);
   QVERIFY (!file->getImage (0, false, page, size, true_size, bpp, false));

   QImage seen (1600, 1200, QImage::Format_RGB888);
   QByteArray jpeg;
   QBuffer buf (&jpeg);

   seen.fill (QColor (52, 48, 46));
   page = page.convertToFormat (QImage::Format_RGB888)
         .scaledToHeight (1080, Qt::SmoothTransformation);
   {
   QPainter p (&seen);

   p.drawImage ((seen.width () - page.width ()) / 2, 60, page);
   }
   QVERIFY (buf.open (QIODevice::WriteOnly));
   QVERIFY (seen.save (&buf, "JPG", 90));

   FakeCamera::Spec spec;

   spec.id = "fake";
   spec.name = "Document camera";
   spec.sizes = {QSize (4608, 3456), QSize (3264, 2448),
                 QSize (1600, 1200), QSize (800, 600)};
   spec.stills = {jpeg};
   FakeCamera::use ({spec});

   Mainwidget *main = Mainwidget::singleton ();

   main->camera ();

   Camerapanel *panel = main->findChild<Camerapanel *> ();

   QVERIFY (panel);
   QTRY_VERIFY (panel->isVisible ());

   // a couple of pages in, so that the count shows
   for (int i = 0; i < 2; i++)
      {
      QTest::keyClick (panel, Qt::Key_Space);
      QTRY_COMPARE (main->cameraPages (), i + 1);
      }
   settle ();
   save (panel, "camera-panel");

   // leave the folder as it was
   panel->cancel ();
   QCOMPARE (main->cameraPages (), 0);
   }

void TestScreenshots::testScanPanel ()
   {
   if (!Fakescan::available ())
      QSKIP ("the fake scanner is only built on Linux");

   // scans are kept as PDFs unless the user says, though not in the tests
   bool was = ScanFormat::pdf ();
   auto restore = qScopeGuard ([was] { ScanFormat::setPdf (was); });

   ScanFormat::setPdf (true);

   Mainwindow me;

   open (&me, "bills/2026/10oct");
   if (QTest::currentTestFailed ())
      return;

   // scan with the fake scanner, as if it were the one last used
   if (!xmlConfig)
      new XmlConfig ();
   xmlConfig->setStringValue ("LAST_DEVICE", FAKESCAN_DEVICE);
   Mainwidget::singleton ()->pscan ();

   Pscan *pscan = nullptr;

   for (QWidget *widget : QApplication::topLevelWidgets ())
      if (qobject_cast<Pscan *> (widget))
         pscan = qobject_cast<Pscan *> (widget);
   QVERIFY (pscan);
   QTRY_VERIFY (pscan->isVisible ());
   settle ();

   /* choose the usual preset, so the panel does not show <custom>, and
      an exposure in the middle of its range */
   int item = pscan->preset->findText ("Monochrome 300dpi duplex");

   QVERIFY (item >= 0);
   pscan->preset->setCurrentIndex (item);
   pscan->on_preset_activated (item);
   pscan->bright->setValue (128);
   pscan->brightChanged (128);
   settle ();
   QCOMPARE (pscan->preset->currentText (),
             QString ("Monochrome 300dpi duplex"));
   save (pscan, "scan-panel");

   /* the groups of settings, to be labelled, each starting a little to
      the left so that its outline is clear of the words */
   auto around = [pscan] (const QList<QWidget *> &widgets)
      {
      QRect all;

      for (QWidget *widget : widgets)
         all |= within (pscan, widget);
      return all.adjusted (-4, 0, -2, 0);
      };
   QMap<QString, QRect> parts;

   parts ["names"] = around ({pscan->textLabel1, pscan->stackName,
                              pscan->folderName});
   parts ["file-type"] = around ({pscan->fileTypeLabel, pscan->fileType});
   parts ["buttons"] = around ({pscan->options, pscan->reset, pscan->config,
                                pscan->source, pscan->settings});
   parts ["progress"] = around ({pscan->infoStr, pscan->progressStr,
                                 pscan->rateStr, pscan->sizeStr,
                                 pscan->progressBar});
   parts ["scan"] = around ({pscan->cancel, pscan->stop, pscan->scan});
   parts ["preset"] = around ({pscan->preset});
   parts ["kind"] = around ({pscan->mono, pscan->dither, pscan->grey,
                             pscan->colour, pscan->autoMode});
   parts ["sheets"] = around ({pscan->adf, pscan->duplex, pscan->autosize,
                               pscan->deskew});
   parts ["paper"] = around ({pscan->textLabel3, pscan->res,
                              pscan->pageSize, pscan->textLabel3_3,
                              pscan->sideways});
   parts ["exposure"] = around ({pscan->bright, pscan->contrast});
   saveParts (pscan, "scan-panel", parts);

   /* typing in the folder shows the folders to scan into, this month's
      first */
   pscan->folderName->setFocus ();
   QTest::keyClicks (pscan->folderName, "bills");
   settle ();
   save (pscan, "scan-folders");
   pscan->close ();
   }

void TestScreenshots::saveMenu (QWidget *widget, QPoint pos,
                                const QString &name, const QString &sub)
   {
   /* the menu waits for a choice in a loop of its own, like a dialog,
      so take its picture and close it from a timer */
   bool seen = false;

   std::function<void (int)> look = [&] (int tries)
      {
      for (QWidget *top : QApplication::topLevelWidgets ())
         {
         QMenu *menu = qobject_cast<QMenu *> (top);

         if (menu && menu->isVisible () && !sub.isEmpty ())
            {
            // open the submenu beside its item, as hovering on it does
            for (QAction *action : menu->actions ())
               if (action->menu ()
                   && action->text ().remove ('&') == sub)
                  {
                  QRect item = menu->actionGeometry (action);

                  menu->setActiveAction (action);
                  action->menu ()->popup (
                     menu->mapToGlobal (item.topRight ()));
                  QTest::qWait (300);
                  seen = true;
                  save (action->menu (), name);
                  action->menu ()->close ();
                  }
            menu->close ();
            return;
            }
         if (menu && menu->isVisible ())
            {
            seen = true;
            save (menu, name);
            menu->close ();
            return;
            }
         }
      if (tries > 1)
         QTimer::singleShot (100, this, [&look, tries] { look (tries - 1); });
      };
   QTimer::singleShot (100, this, [&look] { look (100); });

   QContextMenuEvent event (QContextMenuEvent::Mouse, pos,
                            widget->mapToGlobal (pos));

   QApplication::sendEvent (widget, &event);
   QVERIFY (seen);
   }

void TestScreenshots::testStackMenu ()
   {
   Mainwindow me;

   open (&me, "bills/2026/03mar", "power bill.max");
   if (QTest::currentTestFailed ())
      return;

   Desktopview *view = me.getDesktop ()->getView ();

   saveMenu (view->viewport (),
             view->visualRect (view->currentIndex ()).center (),
             "stack-menu");
   }

void TestScreenshots::testDuplicateMenu ()
   {
   Mainwindow me;

   open (&me, "bills/2026/03mar", "power bill.max");
   if (QTest::currentTestFailed ())
      return;

   Desktopview *view = me.getDesktop ()->getView ();

   saveMenu (view->viewport (),
             view->visualRect (view->currentIndex ()).center (),
             "duplicate-menu", "Duplicate...");
   }

void TestScreenshots::testProcessMenu ()
   {
   Mainwindow me;

   open (&me, "bills/2026/03mar", "power bill.max");
   if (QTest::currentTestFailed ())
      return;

   Desktopview *view = me.getDesktop ()->getView ();

   saveMenu (view->viewport (),
             view->visualRect (view->currentIndex ()).center (),
             "process-menu", "Process...");
   }

void TestScreenshots::testFolderMenu ()
   {
   Mainwindow me;

   open (&me, "bills/2026/03mar");
   if (QTest::currentTestFailed ())
      return;

   Dirview *folders = me.getDesktop ()->_dir;

   saveMenu (folders->viewport (),
             folders->visualRect (folders->currentIndex ()).center (),
             "folder-menu");
   }

void TestScreenshots::testMoveToFolder ()
   {
   Mainwindow me;

   open (&me, "bills/2026/10oct", "power bill.max");
   if (QTest::currentTestFailed ())
      return;

   bool seen = false;

   whenDialog (this, [this, &seen] (QDialog *diag)
      {
      seen = true;
      QTest::keyClicks (diag->findChild<QLineEdit *> ("folderName"), "tax");
      QTest::qWait (300);
      save (diag, "move-to-folder");
      diag->reject ();
      });
   me.getDesktop ()->moveToFolder ();
   QVERIFY (seen);
   }

void TestScreenshots::testFind ()
   {
   Mainwindow me;

   open (&me, "bills/2026/01jan");
   if (QTest::currentTestFailed ())
      return;

   QLineEdit *find =
      me.getDesktop ()->_toolbar->findChild<QLineEdit *> ();

   // the second of the stacks found, to show that the count follows
   QVERIFY (find);
   QTest::keyClicks (find, "bill");
   QTest::keyClick (find, Qt::Key_Return);
   settle ();
   save (&me, "find");
   }

void TestScreenshots::testActivity ()
   {
   /* a record made up for the picture, so that it is the same whenever it
      is taken: a morning's post scanned, named by the assistant and filed */
   QTemporaryDir repo;

   QVERIFY (repo.isValid ());

   ActivityLog log (repo.path ());
   QDateTime when (QDate (2026, 10, 20), QTime (9, 12, 0));
   auto add = [&] (Activity::e_action action, const QString &path,
                   const QString &from = QString (), qint64 group = 0,
                   Activity::e_who who = Activity::W_user, int count = 0,
                   int page = -1, const QString &note = QString ()) {
      Activity act;

      act.action = action;
      act.path = path;
      act.from = from;
      act.group = group;
      act.who = who;
      act.count = count;
      act.page = page;
      act.note = note;
      act.when = when;
      when = when.addSecs (47);
      log.add (act);
      return act.id;
   };

   qint64 scan = add (Activity::A_scan, "inbox/20_October_2026.max",
                      QString (), 0, Activity::W_user, 5);
   for (int i = 0; i < 5; i++)
      add (Activity::A_scan_page, "inbox/20_October_2026.max", QString (),
           scan, Activity::W_user, 0, i, QString ("20_October_2026_%1")
           .arg (i + 1));
   add (Activity::A_read, "inbox/20_October_2026.max", QString (), 0,
        Activity::W_reader, 5);

   qint64 split = add (Activity::A_group, "inbox", QString (), 0,
                       Activity::W_assistant, 0, -1, "Split stack");
   add (Activity::A_split, "inbox/20_October_2026.max", QString (), split,
        Activity::W_assistant, 3);
   add (Activity::A_unstack, "inbox/gas bill.max",
        "inbox/20_October_2026.max", split, Activity::W_assistant);
   add (Activity::A_unstack, "inbox/dentist reminder.max",
        "inbox/20_October_2026.max", split, Activity::W_assistant);
   add (Activity::A_rename, "inbox/power bill.max",
        "inbox/20_October_2026.max", split, Activity::W_assistant);
   add (Activity::A_turn, "inbox/gas bill.max", QString (), 0,
        Activity::W_user, 0, 0);
   add (Activity::A_move, "bills/2026/10oct/power bill.max",
        "inbox/power bill.max");
   add (Activity::A_move, "bills/2026/10oct/gas bill.max",
        "inbox/gas bill.max");

   qint64 moved = add (Activity::A_move, "bills/2026/10oct/dentist "
                       "reminder.max", "inbox/dentist reminder.max");
   add (Activity::A_undo, QString (), QString (), 0, Activity::W_user, 0, -1,
        "Moved 'dentist reminder' from inbox to bills/2026/10oct");

   // the undo names the move, as the undo stack has it
   QList<Activity> acts;
   QVERIFY (!log.read (acts));
   QFile file (log.pathname ());
   QVERIFY (file.open (QIODevice::WriteOnly));
   acts.last ().ref = moved;
   for (const Activity &act : acts)
      file.write (QJsonDocument (act.toJson ()).toJson (
                     QJsonDocument::Compact) + "\n");
   file.close ();
   add (Activity::A_move, "medical/dentist reminder.max",
        "inbox/dentist reminder.max");

   // the stack chosen for the picture is there, for the window to find
   QVERIFY (QDir (repo.path ()).mkpath ("bills/2026/10oct"));
   QVERIFY (QDir (repo.path ()).mkpath ("inbox"));
   QFile stack (repo.path () + "/bills/2026/10oct/gas bill.max");
   QVERIFY (stack.open (QIODevice::WriteOnly));
   stack.close ();

   Activitydialog dialog;

   dialog.setRoot (repo.path ());
   dialog.resize (760, 430);
   dialog.show ();
   QVERIFY (QTest::qWaitForWindowExposed (&dialog));

   // open the pile's dividing, to show what is under a line, and choose
   // a line whose stack can be put back
   QTreeWidget *tree = dialog.findChild<QTreeWidget *> ();

   QVERIFY (tree);
   QCOMPARE (tree->topLevelItem (6)->text (0), QString ("Split stack"));
   tree->topLevelItem (6)->setExpanded (true);
   dialog.choose (3);
   QCOMPARE (int (dialog.putBackMoves ().size ()), 1);
   settle ();
   save (&dialog, "activity");
   }

void TestScreenshots::testMail ()
   {
   // some mail made up for the picture
   FakeGoogle google;
   auto add = [&google] (const QString &from, const QString &subject,
                         const QString &name, int kbytes, const QDate &date) {
      google.addMessage (subject, name, "%PDF-1.4", kbytes * 1000, from,
                         QDateTime (date, QTime (9, 30)));
   };

   google.account = "danielreyes.paperman@gmail.com";
   add ("Cascade Mutual <service@example.com>", "Your policy renewal",
        "renewal 2026.pdf", 412, QDate (2026, 8, 14));
   add ("Riverbend Power <billing@example.com>",
        "Your September bill is ready", "statement_0926.pdf", 96,
        QDate (2026, 9, 21));
   add ("Cedar Ridge Dental <office@example.com>",
        "Receipt for your visit", "receipt.pdf", 58, QDate (2026, 10, 6));
   add ("Ridgeline Fuel <accounts@example.com>", "Invoice 20418",
        "INV-20418.pdf", 74, QDate (2026, 10, 12));
   add ("Cedar Ridge Water <noreply@example.com>",
        "Your water bill", "bill.pdf", 133, QDate (2026, 10, 19));

   QTemporaryDir dir;
   QString client = dir.filePath ("client.json");
   QFile file (client);

   QVERIFY (file.open (QIODevice::WriteOnly));
   file.write ("{\"installed\": {\"client_id\": \"client\"}}");
   file.close ();

   auto forget = qScopeGuard ([] () {
      QFile::remove (GoogleAuth::defaultPath ());
      QFile::remove (Mailrecord::defaultPath ());
   });
   Maildialog dialog (nullptr);
   QNetworkAccessManager net;

   // the user signs in
   dialog.auth ()->setOpener ([&net] (const QUrl &url) {
      QUrlQuery page (url);

      net.get (QNetworkRequest (QUrl (
            page.queryItemValue ("redirect_uri", QUrl::FullyDecoded)
            + "/?code=abc&state=" + page.queryItemValue ("state"))));
      return true;
   });
   dialog.useClientFile (client);
   dialog.signIn ();
   dialog.resize (820, 380);
   dialog.show ();
   QVERIFY (QTest::qWaitForWindowExposed (&dialog));

   QTableWidget *table = dialog.findChild<QTableWidget *> ("papers");

   QTRY_COMPARE (table->rowCount (), 5);
   for (int row : {0, 1, 3})
      table->item (row, Maildialog::col_paper)->setCheckState (Qt::Checked);
   settle ();
   save (&dialog, "mail");
   }

void TestScreenshots::testRemovePage ()
   {
   Mainwindow me;

   open (&me, "bills/2026/03mar", "power bill.max");
   if (QTest::currentTestFailed ())
      return;

   /* mark the second page to be removed, as a click on its tick does,
      and show the first */
   Pagewidget *page = me.getDesktop ()->_page;
   Pageview *pages = page->_pageview;
   QModelIndex kept = pages->model ()->index (0, 0);
   QModelIndex removed = pages->model ()->index (1, 0);

   QVERIFY (removed.isValid ());
   page->slotItemClicked (removed, Pagedelegate::Point_remove);
   settle ();

   // only the preview pane, where this happens
   save (page, "page-remove");

   /* point at each page as a whole: an arrow to its tick would run
      across its name */
   QMap<QString, QRect> parts;
   QPoint origin = pages->viewport ()->mapTo (page, QPoint ());

   parts ["kept"] = pages->visualRect (kept).translated (origin);
   parts ["removed"] = pages->visualRect (removed).translated (origin);
   for (const char *name : {"save", "revert"})
      {
      QWidget *button = page->_tools->findChild<QWidget *> (name);

      QVERIFY2 (button, name);
      parts [name] = within (page, button);
      }
   saveParts (page, "page-remove", parts);
   }

void TestScreenshots::testDragToFolder ()
   {
   Mainwindow me;

   open (&me, "bills/2026/06jun", "pine and nail.max");
   if (QTest::currentTestFailed ())
      return;

   /* the picture is of the window as the drag starts; the annotation
      draws where the stack goes, from the parts saved here: a receipt
      from the hardware shop, which belongs with the house */
   Desktopwidget *desktop = me.getDesktop ();
   Desktopview *view = desktop->getView ();
   Dirview *folders = desktop->_dir;
   QAbstractItemModel *model = folders->model ();
   QModelIndexList found = model->match (model->index (0, 0),
                                         Qt::DisplayRole, "house", 1,
                                         Qt::MatchExactly
                                         | Qt::MatchRecursive);

   QVERIFY (!found.isEmpty ());
   save (&me, "drag-to-folder");

   QMap<QString, QRect> parts;

   parts ["stack"] = view->visualRect (view->currentIndex ())
                        .translated (view->viewport ()->mapTo (&me,
                                                               QPoint ()));
   parts ["folder"] = folders->visualRect (found.first ())
                         .translated (folders->viewport ()->mapTo (
                                         &me, QPoint ()));
   saveParts (&me, "drag-to-folder", parts);
   }

void TestScreenshots::testEmailMenu ()
   {
   Mainwindow me;

   open (&me, "bills/2026/03mar", "power bill.max");
   if (QTest::currentTestFailed ())
      return;

   Desktopview *view = me.getDesktop ()->getView ();

   saveMenu (view->viewport (),
             view->visualRect (view->currentIndex ()).center (),
             "email-menu", "Email...");
   }

void TestScreenshots::testAssistantOptions ()
   {
   if (!xmlConfig)
      new XmlConfig ();

   auto restore = qScopeGuard ([] { QSettings ().remove ("assistant"); });
   FakeClaude claude;
   Options opt (nullptr, nullptr);

   claude.says = "{\"ready\": true}";
   opt.assistantEnable->setChecked (true);
   opt.assistantByKey->setChecked (true);
   opt.assistantKey->setText (claude.key);
   opt.showAssistant ();
   opt.resize (opt.sizeHint ());
   opt.show ();
   QVERIFY (QTest::qWaitForWindowExposed (&opt));
   opt.assistantCheck->click ();
   QTRY_VERIFY (opt.assistantCheck->isEnabled ());
   settle ();
   save (&opt, "options-assistant");
   }

void TestScreenshots::testPrintOptions ()
   {
   Mainwindow me;

   open (&me, "bills/2026/03mar", "power bill.max");
   if (QTest::currentTestFailed ())
      return;

   /* the options are a tab of the print dialog, which is the
      platform's own, so show them on their own, as Paperman builds them
      for printing the stack selected */
   Desktopview *view = me.getDesktop ()->getView ();
   QModelIndexList list = view->getSelectedList (true, true);
   QPrinter printer;
   Printopt opt (&printer, list);

   opt.resize (opt.sizeHint ());
   opt.show ();
   QVERIFY (QTest::qWaitForWindowExposed (&opt));

   // the layout leaves room at the foot, which is no use in a picture
   opt.resize (opt.width (), opt.childrenRect ().bottom () + 12);
   settle ();
   save (&opt, "print-options");
   }

void TestScreenshots::testServer ()
   {
   /* serve the corpus from a server in this process, on the port a
      server usually has, and show the desktop attached to it, as on
      another computer. It is reached straight, not through the test
      proxy, so that the folder pane shows a usual address */
   ServerThread server (_repo, 8080);

   if (!server.begin ())
      QSKIP ("cannot serve on port 8080, which something else has");
   QUrl url ("http://localhost:8080");

   Mainwindow me;
   Desktopwidget *desktop = me.getDesktop ();

   me.resize (kWindowSize);
   me.show ();
   QVERIFY (QTest::qWaitForWindowExposed (&me));

   bool attached = false;
   QString err;

   desktop->addRemoteServer (url, [&] (const QString &error)
      {
      err = error;
      attached = true;
      });
   QTRY_VERIFY_WITH_TIMEOUT (attached, 20000);
   QCOMPARE (err, QString ());

   QString path = url.toString () + "/" + QFileInfo (_repo).fileName ()
                  + "/bills/2026/03mar";

   QTRY_VERIFY_WITH_TIMEOUT (desktop->getDirIndex (path).isValid (), 20000);
   desktop->selectDir (desktop->getDirIndex (path));

   // give the folder pane room for the server's address
   QList<int> sizes = desktop->sizes ();

   sizes [2] -= 90;
   sizes [0] += 90;
   desktop->setSizes (sizes);

   /* the stacks' page counts and pictures come from the server a few at
      a time, and the stack pane grows as they arrive, so wait until it
      has answered everything for a second */
   BackendStats *stats = desktop->_model->stats ();
   QElapsedTimer timer;

   timer.start ();
   for (int quiet = 0; quiet < 5 && timer.elapsed () < 30000; )
      {
      QTest::qWait (200);
      quiet = stats->activeRequests () ? 0 : quiet + 1;
      }
   QCOMPARE (stats->activeRequests (), 0);
   desktop->getView ()->doItemsLayout ();
   settle ();
   save (&me, "server");

   // the server's repository, and the connection to it
   Dirview *folders = desktop->_dir;
   QAbstractItemModel *model = folders->model ();
   QModelIndex top = model->index (0, 0);
   QMap<QString, QRect> parts;

   parts ["repository"] = folders->visualRect (top).translated (
      folders->viewport ()->mapTo (&me, QPoint ()));
   parts ["connection"] = within (&me, desktop->netStatus ());
   saveParts (&me, "server", parts);
   }
