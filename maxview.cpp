/*

Paper filing system GUI based on scanner

Used and tested a lot with the Fujitsu backend


SANE_DEBUG_FUJITSU=30


Fujitsu buttons

function    meaning     action
1           scan        perform a scan into current directory
2           sendto      perform a scan into user's sendto directory
3
4
5
6
7
8
9
C           copy        scan and print to default printer, save to 'photocopy' folder

*/


#include <unistd.h>
#include <getopt.h>
#ifndef _WIN32
#include <sys/resource.h>
#endif

#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QDateTime>
#include <QFileInfo>
#include <QStandardPaths>
#include <QImage>
#include "wasm/noprocess.h"
#include <QTemporaryDir>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>
#include <QTranslator>

#include "qapplication.h"
#include "qmessagebox.h"
#include "qsettings.h"

#include "clientconf.h"
#include "config.h"
#include "crashreport.h"

#include "desktopmodel.h"
#include "imageadjust.h"
#include "desktopwidget.h"
#include "dirmodel.h"
#include "mainwidget.h"
#include "mainwindow.h"
#include "md5.h"
#include "desk.h"
#include "filemax.h"
#include "maxview.h"
#include "mcpserver.h"
#include "ocr.h"
#include "ocrpage.h"
#include "paperstack.h"
#include "op.h"
#include "utils.h"
#include "fakescanner.h"
#include "qscanner.h"
#include "appearance.h"
#include "searchindex.h"
#include "test/test.h"

/*
extern "C" void rle_test (void);
extern "C" void decpp_set_debug (int d);
extern "C" void decpp_set_hack (int d);
extern "C" int test_main (void);
*/
#include "err.h"

static err_info *batch_ocr_directory(const QString &dirPath)
   {
   printf("Scanning directory: %s\n", qPrintable(dirPath));

   // Initialize search index
   SearchIndex searchIndex;
   err_info *err = searchIndex.init(dirPath);
   if (err)
      {
      fprintf(stderr, "Warning: Could not initialize search index: %s\n",
              err->errstr);
      fprintf(stderr, "Continuing without indexing...\n");
      }

   // Get OCR engine
   Ocr *ocr = Ocr::getOcr(err);
   if (err || !ocr)
      {
      fprintf(stderr, "Failed to initialize OCR engine: %s\n",
              err ? err->errstr : "unknown error");
      return err;
      }

   int total_files = 0;
   int processed = 0;
   int skipped = 0;
   int errors = 0;

   // Recursively find all .max files
   QDirIterator it(dirPath, QStringList() << "*.max", QDir::Files,
                   QDirIterator::Subdirectories);

   while (it.hasNext())
      {
      QString filePath = it.next();
      total_files++;
      }

   printf("Found %d .max files to process\n\n", total_files);

   // Process each file
   QDirIterator it2(dirPath, QStringList() << "*.max", QDir::Files,
                    QDirIterator::Subdirectories);

   while (it2.hasNext())
      {
      QString filePath = it2.next();
      QFileInfo fileInfo(filePath);
      QString fileDir = fileInfo.absolutePath();
      if (!fileDir.endsWith('/'))
         fileDir += '/';
      QString fileName = fileInfo.fileName();

      printf("[%d/%d] Processing: %s\n", processed + 1, total_files,
             qPrintable(fileName));

      // Open the .max file
      Filemax *file = new Filemax(fileDir, fileName, nullptr);
      err = file->load();

      if (err)
         {
         fprintf(stderr, "  ERROR: Failed to load file: %s\n", err->errstr);
         errors++;
         delete file;
         continue;
         }

      // read each page not yet read, keeping its words with it
      int page_count = file->pagecount();
      int pages_read = 0, pages_with_text = 0;

      for (int page = 0; page < page_count; page++)
         {
         OcrPage words;

         err = file->getPageOcr(page, words);
         if (!err && words.isEmpty())
            {
            QImage qimage;
            QSize size, trueSize;
            int bpp;

            err = file->getImage(page, false, qimage, size, trueSize, bpp,
                                 false);
            if (!err && !qimage.isNull())
               err = ocr->imageToPage(qimage, words);
            if (!err)
               err = file->putPageOcr(page, words);
            if (!err)
               pages_read++;
            }
         if (err)
            {
            fprintf(stderr, "  WARNING: Failed to read page %d: %s\n",
                    page + 1, err->errstr);
            continue;
            }

         if (!words.isEmpty())
            pages_with_text++;
         }

      if (pages_with_text)
         {
         printf("  SUCCESS: Read %d of %d pages, %d with text\n", pages_read,
                page_count, pages_with_text);
         processed++;
         }
      else
         {
         printf("  Skipped: No text extracted\n");
         skipped++;
         }

      delete file;
      }

   printf("\n=== OCR Batch Processing Complete ===\n");
   printf("Total files:     %d\n", total_files);
   printf("Processed:       %d\n", processed);
   printf("Skipped:         %d\n", skipped);
   printf("Errors:          %d\n", errors);

   // index what was read, along with anything else not yet indexed
   if (searchIndex.isOpen())
      {
      err = searchIndex.sync(dirPath);
      if (err)
         fprintf(stderr, "Warning: Could not index the text: %s\n",
                 err->errstr);
      printf("\nSearch index created: %s\n", qPrintable(searchIndex.indexPath()));
      printf("Use --search <query> to search the indexed text\n");
      }

   return nullptr;
   }

static err_info *search_ocr_index(const QString &dirPath, const QString &query)
   {
   printf("Searching for: %s\n", qPrintable(query));

   // Determine directory to search in
   QString searchDir = dirPath;
   if (searchDir.isEmpty())
      {
      // If no directory specified, use current directory
      searchDir = QDir::currentPath();
      }

   // Ensure directory path ends with /
   if (!searchDir.endsWith('/'))
      searchDir += '/';

   QString indexPath = searchDir + ".paperindex";

   // Check if index exists
   if (!QFile::exists(indexPath))
      {
      fprintf(stderr, "Error: No search index found at %s\n", qPrintable(indexPath));
      fprintf(stderr, "Run --ocr on the directory first to create an index.\n");
      return err_make(ERRFN, ERR_cannot_open_file1, qPrintable(indexPath));
      }

   // Open search index
   SearchIndex searchIndex;
   err_info *err = searchIndex.init(searchDir);
   if (err)
      {
      fprintf(stderr, "Failed to open search index: %s\n", err->errstr);
      return err;
      }

   // Perform search
   QList<SearchResult> results;
   err = searchIndex.search(query, results, 100);
   if (err)
      {
      fprintf(stderr, "Search failed: %s\n", err->errstr);
      return err;
      }

   // Display results
   printf("\nFound %d results:\n\n", (int)results.size());

   for (int i = 0; i < results.size(); i++)
      {
      const SearchResult &result = results[i];
      printf("[%d] %s (page %d)\n", i + 1, qPrintable(result.filename),
             result.pagenum + 1);
      printf("    Path: %s\n", qPrintable(result.filepath));
      printf("    %s\n\n", qPrintable(result.snippet));
      }

   if (results.isEmpty())
      {
      printf("No results found for '%s'\n", qPrintable(query));
      }

   return nullptr;
   }

/**
 * Convert a PDF to .max using parallel child processes
 *
 * Each child converts a range of pages to a temporary .max file, then all
 * parts are merged via stackStack() which copies compressed chunks directly
 * with no decompression.
 *
 * @param file     Source PDF file (already loaded)
 * @param fname    Path to the PDF file
 * @param leaf     Leaf name for the output file
 * @param desk     Desk to create the output file in
 * @param jobs     Number of workers (0 = auto)
 * @return error, or NULL if ok
 */
static err_info *parallel_convert_to_max(File *file, const QString &fname,
                                         const QString &leaf, Desk *desk,
                                         int jobs)
   {
   int pc = file->pagecount();

   // Determine worker count: use CPU count but ensure each worker
   // has at least MIN_PAGES_PER_WORKER pages, to avoid process-spawn
   // overhead dominating on high-core machines
   const int MIN_PAGES_PER_WORKER = 10;
   int workers = QThread::idealThreadCount();
   if (workers < 1)
      workers = 2;
   if (jobs > 0)
      workers = jobs;
   if (workers > pc / MIN_PAGES_PER_WORKER)
      workers = pc / MIN_PAGES_PER_WORKER;
   if (workers < 1)
      workers = 1;

   // Find the paperman binary (argv[0] resolved through /proc/self/exe)
   QString self = QCoreApplication::applicationFilePath();

   QTemporaryDir tmpdir;
   if (!tmpdir.isValid())
      return err_make(ERRFN, ERR_cannot_open_file1, "temporary directory");

   // Split pages into N roughly-equal ranges (1-based for CLI)
   QVector<QPair<int, int>> ranges;
   int pages_per = pc / workers;
   int extra = pc % workers;
   int start = 1;

   for (int i = 0; i < workers; i++) {
      int count = pages_per + (i < extra ? 1 : 0);
      int end = start + count - 1;
      ranges.append(qMakePair(start, end));
      start = end + 1;
   }

   // Spawn child processes
   QVector<QProcess *> children;
   QStringList partPaths;

   for (int i = 0; i < workers; i++) {
      QString partPath = tmpdir.path() + QString("/part%1.max").arg(i);
      partPaths.append(partPath);

      QProcess *child = new QProcess();
      QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
      env.insert("QT_QPA_PLATFORM", "offscreen");
      child->setProcessEnvironment(env);

      QStringList args;
      args << "-m" << fname
           << "--page-range"
           << QString("%1:%2").arg(ranges[i].first).arg(ranges[i].second)
           << "--output" << partPath;
      child->start(self, args);
      children.append(child);
   }

   // Wait for all children
   bool all_ok = true;

   for (int i = 0; i < children.size(); i++) {
      children[i]->waitForFinished(-1);
      if (children[i]->exitCode() != 0 ||
          children[i]->exitStatus() != QProcess::NormalExit) {
         fprintf(stderr, "child %d failed (exit code %d)\n",
                 i, children[i]->exitCode());
         QByteArray err_out = children[i]->readAllStandardError();
         if (!err_out.isEmpty())
            fprintf(stderr, "  stderr: %s\n", err_out.constData());
         all_ok = false;
      }
   }

   // Clean up child processes
   qDeleteAll(children);

   if (!all_ok)
      return err_make(ERRFN, ERR_could_not_execute1, "parallel conversion");

   // Copy first part to final destination as the base
   QString ext = File::typeExt(File::Type_max);
   QString destDir = desk->dir();
   QString destName = leaf + ext;
   QString destPath = destDir + destName;
   if (!QFile::copy(partPaths[0], destPath))
      return err_make(ERRFN, ERR_cannot_open_file1,
                      qPrintable(destPath));

   // Open the destination and stack remaining parts onto it
   Filemax *dest = new Filemax(destDir, destName, desk);
   err_info *err = dest->load();
   if (err) {
      delete dest;
      return err;
   }

   for (int i = 1; i < partPaths.size(); i++) {
      QFileInfo fi(partPaths[i]);
      Filemax *part = new Filemax(fi.absolutePath() + '/', fi.fileName(),
                                  nullptr);
      err = part->load();
      if (err) {
         delete part;
         delete dest;
         return err;
      }

      dest->setPagenum(dest->pagecount());
      err = dest->stackItem(part);
      delete part;
      if (err) {
         delete dest;
         return err;
      }
   }

   desk->newFile(dest, nullptr, 1);
   return NULL;
   }


/** Copy the historical maxview settings file to its new paperman
 *  location on first run, so existing users don't lose their settings
 *  when the QSettings org/app name changes.
 */
static void migrateSettings (void)
{
   QString config_dir = QStandardPaths::writableLocation (
         QStandardPaths::GenericConfigLocation);
   QString old_file = config_dir + "/maxview/maxview.conf";
   QString new_dir = config_dir + "/paperman";
   QString new_file = new_dir + "/paperman.conf";

   if (!QFile::exists (old_file) || QFile::exists (new_file))
      return;

   QDir ().mkpath (new_dir);
   if (QFile::copy (old_file, new_file))
      qInfo () << "Migrated settings from" << old_file
               << "to" << new_file;
   else
      qWarning () << "Failed to migrate settings from" << old_file
                  << "to" << new_file;
}


static void usage (void)
   {
   printf ("paperman - An electronic filing cabinet: scan, print, stack, arrange\n\n");
   printf ("Copyright (C) 2005-2026 Simon Glass, v%s\n\n",
           CONFIG_version_str);
   printf ("Usage:  paperman <opts>  <dir/file>\n\n");
   printf ("   -p|--pdf        convert given file to .pdf\n");
   printf ("   -m|--max        convert given file to .max\n");
   printf ("   -j|--jpeg       convert given file to .jpg\n");
   printf ("   -l|--list       list the pages in a stack with their size,\n");
   printf ("                   depth and compressed size\n");
/*
   printf ("   -v|--verbose    be verbose\n");
*/
   printf ("   -h|--help       display this usage information\n");
   printf ("   -s|--sum        do an md5 checksum on a directory\n");
   printf ("   -o|--ocr        run OCR on all .max files in directory (recursive)\n");
   printf ("   -q|--search     search indexed OCR text for a query\n");
/*
   printf ("   -d|--debug <n>  set debug level (0-3)\n");
   printf ("   -f|--force      force overwriting of existing file\n");
   printf ("   -r|--relocate   move a processed file into a 'xxx.old' subdirectory\n");
   printf ("   -i|--info       display full info about a file\n");
   printf ("      --index <f>  build/update an index file f for the given directory\n");
*/
   printf ("   -t|--test [class]  run unit tests (or a single suite; 'list' to list)\n");
   printf ("   --page-range S:E  convert only pages S to E (1-based)\n");
   printf ("   --output FILE   write output to FILE (used with --page-range)\n");
   printf ("   --jobs N        use N parallel workers (0 = auto)\n");
   printf ("   --rebuild-previews FILE|DIR  regenerate missing greyscale\n"
           "                       previews and coarse monochrome ones\n");
   printf ("   --adjust TYPE FILE  apply image adjustment (e.g. whiten) to a stack\n");
   printf ("   --quality N         JPEG quality 1-100 for PDF output (default 75)\n");
   printf ("   --scan              scan into a repository without the GUI, with:\n");
   printf ("     --repo DIR          repository (default: the first configured)\n");
   printf ("     --dir SUBDIR        directory within the repository (default: top)\n");
   printf ("     --device NAME       scanner (default: the last one used)\n");
   printf ("     --pages N           stop after N sides (default: until empty)\n");
   printf ("     --set NAME=VALUE    set a scanner option, e.g. mode=Color\n");
   printf ("     --auto-colour       store pages without colour as grey or mono\n");
   printf ("     --sideways SIDE     sheets are fed sideways with the top of the\n");
   printf ("                         page at the left or right: turn them upright\n");
   printf ("     --blank WHICH       which blank pages to leave out: none, backs\n");
   printf ("                         or all (default: as set in the window)\n");
   printf ("   --mcp [DIR]         let an AI app search and read the papers in a\n");
   printf ("                       repository (default: the first configured),\n");
   printf ("                       with the Model Context Protocol on stdin and\n");
   printf ("                       stdout; the app is what runs this\n");
   printf ("   --snap DIR          save a snapshot of the window every second\n");
   printf ("                       (or every PAPERMAN_SNAP_MS milliseconds)\n");
   printf ("                       into DIR (the same as PAPERMAN_SNAP=DIR)\n");
   printf ("   --clean-snaps       first remove the snapshots already in DIR\n");
   printf ("   --kind FILE         show what the auto-colour test makes of\n");
   printf ("                       each page: the counts behind its choice\n");
   printf ("                       of colour, grey or mono\n");
   printf ("   --log FILE          append everything normally written to\n");
   printf ("                       stderr to FILE: Qt's messages, the\n");
   printf ("                       scanner back end's debugging and the\n");
   printf ("                       dialogs the user is shown; this also\n");
   printf ("                       turns on the diagnostics which a normal\n");
   printf ("                       run keeps quiet\n");
   printf ("   --sane-debug LEVEL  how much the scanner back ends say,\n");
   printf ("                       1 to 35; 15 shows every command and\n");
   printf ("                       what the scanner answered\n");
#ifdef Q_OS_LINUX   // the fake scanner is a SANE back end
   printf ("   --fake-scanner DIR  offer a fake Fujitsu scanner beside the real\n");
   printf ("                       ones, fed from pictures put in DIR/hopper:\n");
   printf ("                       page.png is the front of a sheet and\n");
   printf ("                       page.back.png its back, and touching\n");
   printf ("                       DIR/press-scan presses its Scan button\n");
   printf ("                       (the same as PAPERMAN_FAKE_SCANNER=DIR)\n");
#endif
   printf ("   --server URL|NAME   attach a paperman-server, by URL or by the\n");
   printf ("                       name of one listed in client.conf, whose\n");
   printf ("                       servers are all attached at startup:\n");
   printf ("                       %s\n", qPrintable (ClientConfig::configPath ()));
/*
   printf ("\n");
   printf ("If none of -p, -m, -j are specified, maxview opens in desktop "
          "mode, displaying\nthumbails of the given directory\n");
*/
   }

/** List the pages of a stack, one per line, with the totals at the end

   \param fname   the stack to list
   \returns exit code: 0 on success */
/* Report what the auto-colour test makes of each page of a file: the
   counts behind its choice of colour, grey or mono, which is what the
   thresholds in paperstack.cpp are tuned against. The page goes
   through the same code a scan does, so a page already stored as grey
   or mono reports on what is left of it rather than on what the
   scanner sent */
static int kindPages (const QString &fname)
   {
   QFileInfo fi (fname);

   if (!fi.exists ())
      {
      fprintf (stderr, "File not found: %s\n", qPrintable (fname));
      return 1;
      }

   QString dir = fi.absolutePath () + '/';
   File::e_type type = File::typeFromName (fi.fileName ());
   File *file = File::createFile (dir, fi.fileName (), nullptr, type);

   if (!file)
      {
      fprintf (stderr, "Unsupported file type: %s\n", qPrintable (fname));
      return 1;
      }

   err_info *err = file->load ();

   if (err)
      {
      fprintf (stderr, "Error loading %s: %s\n", qPrintable (fname),
               err->errstr);
      delete file;
      return 1;
      }

   for (int i = 0; i < file->pagecount (); i++)
      {
      QImage image;
      QSize size, true_size;
      int bpp;

      err = file->getImage (i, false, image, size, true_size, bpp, false);
      if (err)
         {
         fprintf (stderr, "page %d: %s\n", i + 1, err->errstr);
         continue;
         }

      /* the test works on colour pixels, so hand it the page as
         colour whatever it is stored as */
      image = image.convertToFormat (QImage::Format_RGB888);

      Paperstack stack ("stack", "page", false);
      QByteArray rgb;

      for (int y = 0; y < image.height (); y++)
         rgb.append ((const char *)image.constScanLine (y),
                     image.width () * 3);
      stack.setAutoColour (true);
      stack.addImage (image.width (), image.height (), 24,
                      image.width () * 3, true, false);
      stack.addImageBytes ((unsigned char *)rgb.data (), rgb.size ());
      printf ("page %d: %s (the file holds it as %s)\n", i + 1,
              qPrintable (stack.kindStr ()),
              bpp == 1 ? "mono" : bpp == 8 ? "grey" : "colour");
      }
   delete file;
   return 0;
   }


static int listPages (const QString &fname)
   {
   QFileInfo fi (fname);

   if (!fi.exists ())
      {
      fprintf (stderr, "File not found: %s\n", qPrintable (fname));
      return 1;
      }

   QString dir = fi.absolutePath () + '/';
   File::e_type type = File::typeFromName (fi.fileName ());
   File *file = File::createFile (dir, fi.fileName (), nullptr, type);

   if (!file)
      {
      fprintf (stderr, "Unsupported file type: %s\n", qPrintable (fname));
      return 1;
      }

   err_info *err = file->load ();

   if (err)
      {
      fprintf (stderr, "Error loading %s: %s\n", qPrintable (fname),
               err->errstr);
      delete file;
      return 1;
      }

   int count = file->pagecount ();
   int depths [3] = {0, 0, 0};   // mono, grey, colour
   qint64 total = 0;

   printf ("%4s  %-24s %5s x %-5s  %-6s %9s  %s\n", "page", "name", "width",
           "height", "depth", "bytes", "time");
   for (int i = 0; i < count; i++)
      {
      QSize size, true_size;
      int bpp, image_size, compressed;
      QDateTime dt;
      QString title;

      err = file->getImageInfo (i, size, true_size, bpp, image_size,
                                compressed, dt);
      if (err)
         {
         printf ("%4d  error: %s\n", i + 1, err->errstr);
         continue;
         }
      if (file->getPageTitle (i, title))
         title = "?";
      depths [bpp == 1 ? 0 : bpp == 8 ? 1 : 2]++;
      total += compressed;
      printf ("%4d  %-24s %5d x %-5d  %-6s %9d  %s\n", i + 1,
              qPrintable (title), size.width (), size.height (),
              bpp == 1 ? "mono" : bpp == 8 ? "grey" : "colour", compressed,
              qPrintable (dt.toString ("yyyy-MM-dd hh:mm:ss")));
      }
   printf ("%d pages: %d mono, %d grey, %d colour, %lld bytes\n", count,
           depths [0], depths [1], depths [2], (long long)total);
   delete file;
   return 0;
   }


int main (int argc, char *argv[])
   {
   /* When running tests, point the settings at a scratch directory so
      that they cannot read or modify the user's real configuration.
      This covers both QSettings (via XDG_CONFIG_HOME, or on macOS
      CFFIXED_USER_HOME) and the xml config in ~/.maxview (via HOME). The QTemporaryDir is static so
      the directory is removed when the process exits.

      Also point SANE at the scratch directory: with no dll.conf there,
      no backends are loaded, so device enumeration returns at once
      instead of probing the host's scanners (which takes many seconds
      per sane_init). The tests use the fake scanner in
      test/fakescan, which Fakescan::setup() gives a configuration of
      its own */
   for (int i = 1; i < argc; i++)
      if (!strcmp (argv [i], "-t"))
         {
         static QTemporaryDir test_home;
         qputenv ("HOME", test_home.path ().toLocal8Bit ());
         qputenv ("XDG_CONFIG_HOME",
                  (test_home.path () + "/.config").toLocal8Bit ());
         qputenv ("SANE_CONFIG_DIR", test_home.path ().toLocal8Bit ());
         /* macOS takes no notice of either: its preferences, which
            QSettings uses, and the directories QStandardPaths gives,
            come from the home directory Apple's libraries see, which
            this moves */
         qputenv ("CFFIXED_USER_HOME", test_home.path ().toLocal8Bit ());
         break;
         }

   //bool verbose = false, force = false, reloc = false, hack = false;
   //int debug = 0;
   char *dir = 0;
   bool need_gui = false;
//    err_info *e;
   static struct option long_options[] = {
//     {"index", 0, 0, '1'},
     {"help", 0, 0, 'h'},
     {"jpg", 1, 0, 'j'},
     /*
     {"debug", 1, 0, 'd'},
     {"force", 0, 0, 'f'},
     {"info", 0, 0, 'i'},
*/
     {"max", 1, 0, 'm'},
     {"ocr", 1, 0, 'o'},
     {"pdf", 1, 0, 'p'},
     {"search", 1, 0, 'q'},
/*
     {"relocate", 0, 0, 'r'},
*/
     {"sum", 1, 0, 's'},
     {"list", 1, 0, 'l'},
     {"test", 0, 0, 't'},
     /*
     {"verbose", 0, 0, 'v'},
*/
     {"page-range", 1, 0, 256},
     {"output", 1, 0, 257},
     {"jobs", 1, 0, 258},
     {"rebuild-previews", 1, 0, 259},
     {"adjust", 1, 0, 260},
     {"quality", 1, 0, 261},
     {"server", 1, 0, 262},
     {"scan", 0, 0, 263},
     {"repo", 1, 0, 264},
     {"dir", 1, 0, 265},
     {"device", 1, 0, 266},
     {"pages", 1, 0, 267},
     {"set", 1, 0, 268},
     {"auto-colour", 0, 0, 271},
     {"sideways", 1, 0, 272},
     {"snap", 1, 0, 269},
     {"clean-snaps", 0, 0, 270},
     {"log", 1, 0, 273},
     {"sane-debug", 1, 0, 274},
     {"kind", 1, 0, 275},
     {"fake-scanner", 1, 0, 276},
     {"blank", 1, 0, 277},
     {"mcp", 0, 0, 278},
     {0, 0, 0, 0}
   };
   int op_type = -1, c;
   int mcpOut = -1;                       // --mcp: where to answer the app
   QString index;
   QString fname;
   QString searchQuery;
   int page_start = -1, page_end = -1;   // 1-based, -1 = all
   QString output_path;
   int jobs = 0;                          // 0 = auto
   int quality = 75;                      // JPEG quality (1-100)
   QString adjust_name;
   QString serverUrl;                     // --server URL
   QString scanRepo, scanDir, scanDevice; // --scan options
   QStringList scanSettings;
   int scanPages = 0;
   bool scanAutoColour = false;           // --auto-colour
   int scanSideways = 0;                  // --sideways, Paperstack::t_sideways
   int scanBlank = -1;                    // --blank, Paperstack::t_blankPolicy
   QString fakeScanner = QString::fromLocal8Bit (qgetenv ("PAPERMAN_FAKE_SCANNER"));

#ifndef Q_OS_WIN
   struct rlimit limit;

   if (!getrlimit(RLIMIT_NOFILE, &limit) && limit.rlim_cur < 20000) {
      limit.rlim_cur = 20000;

      if (setrlimit(RLIMIT_NOFILE, &limit))
         qDebug() << "Setting nofile limit failed";
   }
#endif

   while (c = getopt_long (argc, argv, "hj:l:m:o:p:q:s:t",
                           long_options, NULL), c != -1)
      switch (c)
         {
         case 'o' :
         case 's' :
            dir = optarg;
            op_type = c;
            break;
         case 'j' :
         case 'l' :
         case 'm' :
         case 'p' :
            fname = optarg;
            op_type = c;
            break;

         case 'q' :
            searchQuery = QString(optarg);
            op_type = c;
            break;

         case 't' :
         case 'i' :
            op_type = c;
            break;

         case '1' :
            op_type = c;
            index = QString (optarg);
            break;

         case 256 :    // --page-range S:E
            {
            QString range = QString(optarg);
            QStringList parts = range.split(':');
            if (parts.size() == 2) {
               page_start = parts[0].toInt();
               page_end = parts[1].toInt();
            }
            break;
            }

         case 257 :    // --output
            output_path = QString(optarg);
            break;

         case 258 :    // --jobs
            jobs = atoi(optarg);
            break;

         case 259 :    // --rebuild-previews
            fname = optarg;
            op_type = c;
            break;

         case 260 :    // --adjust
            adjust_name = QString(optarg);
            op_type = c;
            break;

         case 261 :    // --quality
            quality = atoi(optarg);
            if (quality < 1 || quality > 100)
               {
               fprintf (stderr, "--quality must be 1-100\n");
               return 1;
               }
            break;

         case 263 :    // --scan
            op_type = 263;
            break;

         case 275 :    // --kind FILE
            fname = optarg;
            op_type = c;
            break;

         case 278 :    // --mcp
            // before anything has the chance to print where it answers
            if (mcpOut < 0)
               mcpOut = McpServer::takeStdout ();
            op_type = c;
            break;

         case 276 :    // --fake-scanner DIR
            fakeScanner = optarg;
            break;

         case 269 :    // --snap DIR: the same as PAPERMAN_SNAP=DIR
            qputenv ("PAPERMAN_SNAP", optarg);
            break;

         case 270 :    // --clean-snaps: remove old snapshots first
            qputenv ("PAPERMAN_SNAP_CLEAN", "1");
            break;

         case 273 :    // --log FILE
            /* send everything written to stderr to the file instead:
               Qt's own messages, the scanner back end's debugging and
               anything paperman prints. Appending keeps the run before
               this one, which is what is wanted when something happens
               every few scans */
            if (!freopen (optarg, "a", stderr))
               {
               fprintf (stdout, "cannot write log '%s'\n", optarg);
               return 1;
               }
            setvbuf (stderr, NULL, _IOLBF, 0);

            /* a Qt built to log to the systemd journal, as KDE's is,
               sends its messages there rather than to a file */
            qputenv ("QT_FORCE_STDERR_LOGGING", "1");
            fprintf (stderr, "\n=== paperman %s ===\n",
                     qPrintable (QDateTime::currentDateTime ()
                                 .toString ("yyyy-MM-dd hh:mm:ss")));
            utilLogEnable ();
            utilLogBuild ("startup:");
            break;

         case 274 :    // --sane-debug LEVEL
            {
            /* the back ends take their level from the environment, and
               which one is in use is not known until the device is
               opened, so tell them all */
            static const char *const backend [] =
               { "FUJITSU", "FINET", "RICOH", "RICOH2", "DLL" };

            for (unsigned i = 0; i < sizeof (backend) / sizeof (backend [0]);
                 i++)
               qputenv (QString ("SANE_DEBUG_%1").arg (backend [i])
                        .toLatin1 (), optarg);
            }
            break;

         case 264 :    // --repo
            scanRepo = optarg;
            break;

         case 265 :    // --dir
            scanDir = optarg;
            break;

         case 266 :    // --device
            scanDevice = optarg;
            break;

         case 267 :    // --pages
            scanPages = atoi (optarg);
            break;

         case 268 :    // --set NAME=VALUE
            scanSettings << optarg;
            break;

         case 271 :    // --auto-colour
            scanAutoColour = true;
            break;

         case 272 :    // --sideways left|right
            if (!strcmp (optarg, "left"))
               scanSideways = 1;
            else if (!strcmp (optarg, "right"))
               scanSideways = 2;
            else
               {
               fprintf (stderr, "--sideways needs left or right\n");
               return 1;
               }
            break;

         case 277 :    // --blank none|backs|all
            if (!strcmp (optarg, "none"))
               scanBlank = 0;
            else if (!strcmp (optarg, "backs"))
               scanBlank = 1;
            else if (!strcmp (optarg, "all"))
               scanBlank = 2;
            else
               {
               fprintf (stderr, "--blank needs none, backs or all\n");
               return 1;
               }
            break;

         case 262 :    // --server URL
            serverUrl = QString(optarg);
            break;

         case 'h' :
         case '?' :
            usage ();
            return 1;

/*
         case 'd' : debug = atoi (optarg); break;
         case 'v' : verbose = true; break;
         case 'f' : force = true; break;
         case 'r' : reloc = true; break;
         case 'z' : hack = true; break;
*/
         }

   /* libsane is told about the fake scanner through its configuration,
      which it reads when it starts, so this must come before anything
      asks it for a scanner. The tests offer it for themselves */
   if (!fakeScanner.isEmpty () && op_type != 't')
      {
      QString err = fakescanOffer (fakescanLibDir (), fakeScanner,
                                   fakescanSaneConfigDir ());

      if (!err.isEmpty ())
         {
         fprintf (stderr, "cannot offer the fake scanner: %s\n",
                  qPrintable (err));
         return 1;
         }
      }

   if (!dir && op_type != 't' && op_type != 'p' && op_type != 'm' &&
       op_type != 'j' && op_type != 'l' && op_type != 'o' && op_type != 'q' &&
       op_type != 259 && op_type != 260 && op_type != 263 && op_type != 275 &&
       op_type != 278)
      need_gui = true;

#ifdef Q_WS_X11
    bool useGUI = getenv( "DISPLAY" ) != 0 && op_type == -1;
#else
    bool useGUI = op_type == -1;
#endif
   if (op_type == 't')
      useGUI = true;

   // the command-line scan uses the desktop machinery without a display
   if (op_type == 263)
      {
      useGUI = true;
      qputenv("QT_QPA_PLATFORM", "offscreen");
      }

   /* OCR batch mode, search, listing, rebuild-previews and an AI app's
      requests don't need GUI */
   if (op_type == 'o' || op_type == 'q' || op_type == 'l' ||
       op_type == 259 || op_type == 260 || op_type == 275 || op_type == 278)
      {
      useGUI = false;
      // Force offscreen platform for console mode
      qputenv("QT_QPA_PLATFORM", "offscreen");
      }

   if (!need_gui && op_type == -1 && !useGUI)
      {
      printf ("** Warning: no display available for interactive mode\n");
      printf ("Please either run in Gnome/KDE/X or set the DISPLAY variable\n\n");
      usage ();
      return 1;
      }
   if (need_gui && !useGUI)
      {
      usage ();
      return 1;
      }
   QApplication app (argc, argv, useGUI);

   /* write a report if the desktop crashes, which is offered to the user
      the next time it starts; this is done first so that a crash while
      starting is caught too */
   if (op_type == -1)
      CrashReport::install ("paperman");

#ifdef Q_OS_MACOS
   // a Mac package carries its own SANE
   if (op_type != 't')
      QScanner::useBundledSane (QCoreApplication::applicationDirPath ());
#elif defined(Q_OS_LINUX)
   /* so does a snap, which cannot reach the machine's. Its configuration
      cannot be changed, so the user may put their own, such as the
      address of a network scanner, in the snap's directory for them */
   QString snap = qEnvironmentVariable ("SNAP");

   if (op_type != 't' && !snap.isEmpty ())
      QScanner::useSaneIn (snap + "/usr/lib/sane", snap + "/etc/sane.d",
                           qEnvironmentVariable ("SNAP_USER_COMMON")
                              + "/sane.d");
#endif

   /* keep a note in the log of anything the user is told in a dialog */
   utilLogDialogs (&app);

   // light or dark, as the desktop asks or as the user chose
   Appearance::apply ();
   utilLogLook ();

   QTranslator translator;
   (void)translator.load("maxview_en");
   app.installTranslator(&translator);

   migrateSettings ();
   QCoreApplication::setOrganizationName("paperman");
   //QCoreApplication::setOrganizationDomain("bluewatersys.com");
   QCoreApplication::setApplicationName("paperman");

   switch (op_type)
      {
      case 'o' :
         {
         QString mydir = QString (dir);
         err_info *err;

         // Run OCR on all .max files in the directory
         err = batch_ocr_directory(mydir);
         if (err)
            fprintf(stderr, "OCR batch error: %s\n", err->errstr);
         break;
         }

      case 'q' :
         {
         // Get directory from remaining arguments if provided
         QString searchDir;
         if (optind < argc)
            searchDir = QString(argv[optind]);

         err_info *err;

         // Search the OCR index
         err = search_ocr_index(searchDir, searchQuery);
         if (err)
            fprintf(stderr, "Search error: %s\n", err->errstr);
         break;
         }

      case 's' :
         {
         QString mydir = QString (dir);
         Desk *maxdesk = new Desk(mydir, QString());
         err_info *err;

         // decode everything in the given directory and checksum it
         err = maxdesk->checksum();
         if (err)
            printf("checksum error: %s", err->errstr);
         break;
         }

      case 't' :
         {
#if 0
         QString fname = QString (dir);
         Desk maxdesk (QString(), QString());

         dirmodel_tests ();
//      maxdesk.runTests ();
//      rle_test ();

      // decode everything in the given directory and checksum it
//	 if (e = maxdesk.test_decomp_comp (fname), e)
//      if (maxdesk.test_compare_with_tiff (fname))
//    if (maxdesk.test (fname))
//	   printf ("test error %s\n", e->errstr);
#endif
         // Build a clean argv for QTest (drop -t and optional suite name)
#ifdef ENABLE_TEST
         {
         const char *filter = (optind < argc) ? argv[optind] : nullptr;

         /* keep the results visible if a test hangs and is killed, and
            report errors to the console rather than in a dialog */
         setvbuf (stdout, NULL, _IONBF, 0);
         utilSetHeadless (true);

         /* on Windows Qt sends test results and log messages to the
            debugger unless told to use stderr */
         qputenv ("QT_FORCE_STDERR_LOGGING", "1");
         char *qt_argv[] = { argv[0], nullptr };
         int qt_argc = 1;
         int result = test_run(qt_argc, qt_argv, &app, filter);

         if (result) {
            qInfo() << "Failed: " << result;
            return 1;
         }
         }
#else
         qInfo() << "Use this to build with tests: qmake CONFIG+=test";
         return 1;
#endif
         break;
         }
      case 'l' :
         return listPages (fname);

      case 275 :    // --kind FILE
         return kindPages (fname);

      case 'j' :
      case 'p' :
         {
         QDir mydir(fname);
         mydir.cdUp();
         Desk desk(dir, QString(), false);
         File *file, *newfile;
         Operation op("Convert file", 0, 0);
         err_info *err;

         file = desk.createFile(dir, fname);
         err = file->load();
         if (!err) {
            File::e_type type = op_type == 'p' ? File::Type_pdf :
                     File::Type_jpeg;

            if (!output_path.isEmpty()) {
               QFileInfo outInfo(output_path);
               QString outDir = outInfo.absolutePath() + '/';
               QString outFname = outInfo.fileName();
               newfile = File::createFile(outDir, outFname, nullptr,
                                          type);
               if (!newfile) {
                  err = File::not_impl();
               } else {
                  err = newfile->create();
                  if (!err)
                     err = file->copyTo(newfile, 3, op, false,
                                     page_start - 1, page_end - 1);
                  delete newfile;
               }
            } else {
               QString leaf = QFileInfo(fname).completeBaseName();
               err = file->duplicateToDesk(&desk, type, leaf, 3, op,
                                           newfile);
            }
         }
         if (err)
            printf("error: %s", err->errstr);
         break;
         }

      case 'm' :
         {
         QDir mydir(fname);
         mydir.cdUp();
         Desk desk(dir, QString(), false);
         File *file, *newfile;
         Operation op("Convert file", 0, 0);
         err_info *err;

         file = desk.createFile(dir, fname);
         err = file->load();
         if (!err) {
            QString leaf = QFileInfo(fname).completeBaseName();

            if (!output_path.isEmpty()) {
               // Child-mode: write to specified output file
               QFileInfo outInfo(output_path);
               QString outDir = outInfo.absolutePath() + '/';
               QString outFname = outInfo.fileName();
               newfile = File::createFile(outDir, outFname, nullptr,
                                          File::Type_max);
               if (!newfile) {
                  err = File::not_impl();
               } else {
                  err = newfile->create();
                  if (!err)
                     err = file->copyTo(newfile, 3, op, false,
                                        page_start - 1, page_end - 1);
                  delete newfile;
               }
            } else {
               int pc = file->pagecount();
               const int PARALLEL_THRESHOLD = 8;
               if (pc >= PARALLEL_THRESHOLD && page_start < 0)
                  err = parallel_convert_to_max(file, fname, leaf,
                                                &desk, jobs);
               else
                  err = file->duplicateToDesk(&desk, File::Type_max,
                           leaf, 3, op, newfile);
            }
         }
         if (err)
            printf("error: %s", err->errstr);
         break;
         }
#if 0
      case 'i' :
         {
         Desk maxdesk (QString(), QString(), false, false, false);
         QString fname = QString (dir);

         // decode print info on the file
         e = maxdesk.dumpInfo (fname, debug);
         if (e)
            printf ("error: %s\n", e->errstr);
         break;
         }
#endif
      case 278 :    // --mcp [DIR]
         utilSetHeadless (true);
         return McpServer::serve (optind < argc
                                     ? QString::fromLocal8Bit (argv [optind])
                                     : QString (), mcpOut);

      case 263 :
         return Mainwindow::runScan (scanRepo, scanDir, scanDevice,
                                     scanPages, scanSettings, scanAutoColour,
                                     scanSideways, scanBlank);

      case 259 :
         {
         QFileInfo info(fname);
         err_info *err = NULL;

         if (info.isFile())
            {
            QString fileDir = info.absolutePath();
            if (!fileDir.endsWith('/'))
               fileDir += '/';
            QString fileName = info.fileName();

            Filemax *max = new Filemax(fileDir, fileName, nullptr);
            err = max->load();
            if (!err)
               err = max->rebuildPreviews();
            if (err)
               fprintf(stderr, "Error processing %s: %s\n",
                       qPrintable(fileName), err->errstr);
            delete max;
            }
         else if (info.isDir())
            {
            QDirIterator it(fname, QStringList() << "*.max",
                            QDir::Files,
                            QDirIterator::Subdirectories);
            while (it.hasNext())
               {
               QString filePath = it.next();
               QFileInfo fi(filePath);
               QString fileDir = fi.absolutePath();
               if (!fileDir.endsWith('/'))
                  fileDir += '/';
               QString fileName = fi.fileName();

               printf("Processing: %s\n", qPrintable(filePath));
               Filemax *max = new Filemax(fileDir, fileName, nullptr);
               err = max->load();
               if (!err)
                  err = max->rebuildPreviews();
               if (err)
                  fprintf(stderr, "Error: %s\n", err->errstr);
               delete max;
               }
            }
         else
            {
            fprintf(stderr, "Not a file or directory: %s\n",
                    qPrintable(fname));
            }
         break;
         }

      case 260 :    // --adjust TYPE FILE
         {
         // look up the adjustment type
         ImageAdjust::e_adjust adjust = ImageAdjust::Adjust_count;
         for (int i = 0; i < ImageAdjust::Adjust_count; i++)
            {
            ImageAdjust::e_adjust a = (ImageAdjust::e_adjust)i;
            if (ImageAdjust::suffix (a).mid (1) == adjust_name ||
                ImageAdjust::name (a).toLower ().contains (adjust_name.toLower ()))
               {
               adjust = a;
               break;
               }
            }
         if (adjust == ImageAdjust::Adjust_count)
            {
            fprintf (stderr, "Unknown adjustment '%s'. Available:\n",
                     qPrintable (adjust_name));
            for (int i = 0; i < ImageAdjust::Adjust_count; i++)
               {
               ImageAdjust::e_adjust a = (ImageAdjust::e_adjust)i;
               fprintf (stderr, "  %s (%s)\n",
                        qPrintable (ImageAdjust::suffix (a).mid (1)),
                        qPrintable (ImageAdjust::name (a)));
               }
            return 1;
            }

         // the input file is the next argument after the option
         if (optind >= argc)
            {
            fprintf (stderr, "--adjust requires a filename argument\n");
            return 1;
            }
         fname = argv[optind];

         QFileInfo fi (fname);
         if (!fi.exists ())
            {
            fprintf (stderr, "File not found: %s\n", qPrintable (fname));
            return 1;
            }

         QString srcDir = fi.absolutePath () + '/';
         QString srcFname = fi.fileName ();
         File::e_type type = File::typeFromName (srcFname);
         File *srcFile = File::createFile (srcDir, srcFname, nullptr, type);
         if (!srcFile)
            {
            fprintf (stderr, "Unsupported file type: %s\n",
                     qPrintable (srcFname));
            return 1;
            }

         err_info *err = srcFile->load ();
         if (err)
            {
            fprintf (stderr, "Error loading %s: %s\n",
                     qPrintable (srcFname), err->errstr);
            delete srcFile;
            return 1;
            }

         int page_count = srcFile->pagecount ();
         printf ("Adjusting %s (%d pages, %s)...\n",
                 qPrintable (srcFname), page_count,
                 qPrintable (ImageAdjust::name (adjust)));
         fflush (stdout);

         // build output filename
         QString outFname;
         if (!output_path.isEmpty ())
            outFname = output_path;
         else
            outFname = fi.absolutePath () + '/' + fi.completeBaseName ()
                       + ImageAdjust::suffix (adjust) + '.' + fi.suffix ();

         QFileInfo ofi (outFname);
         QString outDir = ofi.absolutePath () + '/';
         QString outName = ofi.fileName ();
         File *dstFile = File::createFile (outDir, outName, nullptr, type);
         if (!dstFile)
            {
            fprintf (stderr, "Could not create output file: %s\n",
                     qPrintable (outName));
            delete srcFile;
            return 1;
            }

         err = dstFile->create ();
         if (!err)
            {
            Operation op ("Adjust", page_count, nullptr);
            err = srcFile->processPages (dstFile, op,
               [adjust] (QImage &image, int)
                  { ImageAdjust::apply (image, adjust); },
               quality);
            }

         delete dstFile;
         delete srcFile;

         if (err)
            {
            fprintf (stderr, "Error: %s\n", err->errstr);
            return 1;
            }

         printf ("Output: %s\n", qPrintable (outFname));
         break;
         }

      case -1 :
         QStringList args;
         for (int i = optind; i < argc; i++)
            args << argv[i];
         Mainwindow::runGui(app, args, serverUrl);
#if 0
      case 1 :
         Desk maxdesk (QString(), QString());
         QString fname = QString (dir);

         // convert the file to PDF
         maxdesk.buildIndex (index, fname);
#endif
      }

   /* the command-line operations fall through to here; without an explicit
      return GCC treats the end of the function as unreachable and MinGW
      builds die with an illegal instruction */
   return 0;
   }


