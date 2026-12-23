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


#include <QDataStream>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include "wasm/noprocess.h"
#include <QStandardPaths>
#include <QTemporaryFile>

#include "err.h"


#include "ocrtess.h"
#include "ocrpage.h"
#include "utils.h"



Ocrtess::Ocrtess (void)
   {
   _engine = OCRE_tesseract;
   }


Ocrtess::~Ocrtess ()
   {
   }


/* tesseract is found on the PATH, so this works with a distribution
   package on Linux and an MSYS2 or installer package on Windows */
static QString tesseractPath (void)
   {
   return QStandardPaths::findExecutable ("tesseract");
   }


err_info *Ocrtess::init (void)
   {
   if (tesseractPath ().isEmpty ())
      return err_make (ERRFN, ERR_ocr_engine_not_present_or_broken2,
         "tesseract", "tesseract is not on the PATH");
   return NULL;
   }


err_info *Ocrtess::imageToText (QImage &image, QString &text)
   {
   OcrPage page;

   CALL (imageToPage (image, page));
   text = page.text ();
   return NULL;
   }


int Ocrtess::resolutionFor (const QSize &size)
   {
   /* A4 and letter paper are 11 to 12 inches long. This need not be
      close. tesseract takes nothing below 70 */
   return qBound (70, qMax (size.width (), size.height ()) / 11, 600);
   }


Ocrtess::e_run Ocrtess::run (const QString &exe, const QStringList &exe_args,
                             const QSize &size, QString &error)
   {
   QProcess proc;
   QString program = exe;
   QStringList args = exe_args;

   if (_background)
      {
      QProcessEnvironment env = QProcessEnvironment::systemEnvironment ();

      env.insert ("OMP_THREAD_LIMIT", "1");
      proc.setProcessEnvironment (env);

      QString nice = QStandardPaths::findExecutable ("nice");
      if (!nice.isEmpty ())
         {
         args = QStringList () << "-n" << "15" << exe << args;
         program = nice;
         }
      }
   QElapsedTimer timer;

   timer.start ();
   proc.start (program, args);
   qint64 pid = proc.processId ();
   qCDebug (logOcr).noquote () << QString ("ocr: tesseract %1 reading %2x%3")
      .arg (pid).arg (size.width ()).arg (size.height ());

   if (!proc.waitForFinished (_limit_ms)
       && proc.state () != QProcess::NotRunning)
      {
      proc.kill ();
      proc.waitForFinished ();
      qCDebug (logOcr).noquote ()
         << QString ("ocr: tesseract %1 stopped after %2ms").arg (pid)
            .arg (timer.elapsed ());
      return Run_too_long;
      }

   bool ok = proc.error () == QProcess::UnknownError
             && proc.exitStatus () == QProcess::NormalExit
             && proc.exitCode () == 0;
   qCDebug (logOcr).noquote () << QString ("ocr: tesseract %1 %2 in %3ms")
      .arg (pid).arg (ok ? "done" : "failed").arg (timer.elapsed ());
   error = QString::fromUtf8 (proc.readAllStandardError ());
   return ok ? Run_ok : Run_failed;
   }


err_info *Ocrtess::imageToPage (QImage &image, OcrPage &page)
   {
   // this function should really use tesseract as a library

   QString exe = tesseractPath ();
   if (exe.isEmpty ())
      return err_make (ERRFN, ERR_ocr_engine_not_present_or_broken2,
         "tesseract", "tesseract is not on the PATH");

   /* tesseract reads PNG directly and writes <base>.tsv, with a row for
      each word giving where it is, so give it a unique base name in the
      temporary directory */
   QTemporaryFile base (QDir::tempPath () + "/maxviewXXXXXX");
   if (!base.open ())
      return err_make (ERRFN, ERR_could_not_make_temporary_file);
   QString tmp = base.fileName () + ".png";
   QString out = base.fileName () + ".tsv";
   if (!image.save (tmp, "PNG"))
      return err_make (ERRFN, ERR_cannot_open_file1, qPrintable (tmp));

   QStringList args = QStringList () << tmp << base.fileName () << "--dpi"
      << QString::number (resolutionFor (image.size ()));
   QString error;
   e_run result = run (exe, QStringList (args) << "tsv", image.size (),
                       error);

   /* working out how the page is laid out can go on for ever, but reading
      it all as one block of text does without that */
   if (result == Run_too_long)
      result = run (exe, QStringList (args) << "--psm" << "6" << "tsv",
                    image.size (), error);
   QFile::remove (tmp);
   if (result == Run_failed)
      {
      QFile::remove (out);
      return err_make (ERRFN, ERR_tesseract_not_present2, qPrintable (exe),
                       qPrintable (error));
      }

   /* one which cannot be read either way is as good as blank: an error
      here would leave the pages after it in the stack unread as well */
   if (result == Run_too_long)
      {
      QFile::remove (out);
      qCWarning (logOcr) << "ocr: gave up on a page of" << image.size ();
      page = OcrPage ();
      page.size = image.size ();
      return NULL;
      }

   QFile file (out);
   if (!file.open (QIODevice::ReadOnly))
      return err_make (ERRFN, ERR_cannot_open_file1, qPrintable (out));

   QByteArray tsv = file.readAll ();
   file.close ();
   QFile::remove (out);
   if (!OcrPage::fromTsv (tsv, image.size (), page))
      return err_make (ERRFN, ERR_tesseract_not_present2, qPrintable (exe),
                       "its output could not be read");
   return NULL;
   }

