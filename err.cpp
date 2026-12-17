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


#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <QDebug>
#include <QStringList>

#include "err.h"
#include "utils.h"

static const char *err_msg [ERR_count] =
   {
   "OK",
   "Out of memory (%d bytes)",
   "Page number %d out of range (0..%d)",
   "Invalid (null) name",
   "Failed to read %d bytes",
   "Failed to write %d bytes",
   "Cannot open file '%s'",
   "Chunk at pos %d not found",
   "Signature failure (%x)",
   "Could not find image chunk for page %d",
   "Decompression - invalid data",
   "Cannot make unique filename from '%s'",
   "Cannot process that file format",
   "Unknown file type",
   "Could not remove file '%s' (%s)",
   "Failed to generate preview image",
   "Operation cancelled (%s)",
   "Could not make temporary file",
   "Could not execute '%s'",
   "Unknown pixel depth (%d)",
   "File '%s' already exists",
   "Could not rename file from '%s' to '%s'",
   "Bermuda chunk corrupt at %x",
   "G4 compression failed",
   "G4 decompression failed",
   "JPEG compression failed",
   "The stack has no pages",
   "Could not create directory '%s'",
   "Could not write image to '%s' as %s",
   "Could not read multi-page images from file '%s'",
   "Could not convert image '%s' to greyscale",
   "PDF file '%s' does not contain images",
   "Directory '%s' not found",
   "Could not rename directory to '%s'",
   "File position %d out of range (%d..%d)",
   "Unable to read image header information ('%s')",
   "Unable to read preview",
   "No trash directory is defined",
   "No scanning directory is defined",
   "Scanning cancelled",
   "Invalid annot block data",
   "Could not find tesseract: please install package tesseract-ocr (cmd: %s, error: %s)",
   "Not available for this file type",
   ("There is no folder to scan into: choose one, or add a repository "
      "with File > Add repository"),
   "Cannot open document '%s' as it is locked",
   "Cannot find any pages in source document '%s'",
   "PDF creation error: '%s'",
   "File '%s' is not open",
   "OCR engine '%s' not present or broken (Error: %s)",
   "PDF preview features require the poppler-qt6 or poppler-qt5 library - please install it and rebuild paperman",
   "Cannot close file '%s'",
   "Cannot add file '%s' to zip file",
   "Transfer file '%s' corrupt on line %d",
   "Failed to read username: uid = %d",
   "Failed to find my own username '%s' in the transfer config file '%s'",
   "Lost access to file '%s' - persistent model index no longer valid",
   "Could not remove file '%s'",
   "Could not copy file from '%s' to '%s'",
   "Cannot stack type '%s' on to type '%s' - please convert first",
   "PDF decoder returned too little image data for '%s' page %d - expected %d but got %d",
   "Cannot read PDF file '%s'",
   "Cannot write to envelope file '%s': %s",
   "Not supported in delivermv",
   "Cannot read from envelope file '%s': %s",
   "Socket error %d",
   "File '%s' not loaded yet",
   "File type '%s' not supported",
   "File type '%s' only supports a single page",
   "Cannot %s: Exif tool error '%s'",
   "Directory '%s' is already present as '%s'",
   "Directory '%s' could not be added",
   "Directories '%s' and '%s' ('%s') overlap - dropping the latter",
   "Could not remove directory '%s'",
   "SQL error: %s",
   "Search index not open",
   "Could not open file '%s' for reading",
   "Remote transform failed: %s",
   "Could not fetch remote file: %s",
   "Remote %s failed: %s",
   "Cannot move stacks between repositories",
   "Invalid page property '%s'",
   "The crop cannot be undone",
   };


static err_info static_err;
static err_info static_copy;


/* An error on its own often says only that something is missing, not
   which part of paperman went looking for it. With PAPERMAN_ERR_TRACE
   set, each error is followed by the stack which made it, and is shown
   whether or not the log is on, since someone who sets it is looking
   for exactly this */

static bool err_tracing (void)
   {
   static int tracing = -1;

   if (tracing < 0)
      tracing = getenv ("PAPERMAN_ERR_TRACE") != NULL;

   return tracing;
   }


/** Say that an error has been made, and where it came from

    \param e   the error just made */

void err_report (err_info *e)
   {
   if (!err_tracing ())
      {
      qCDebug (logErr, "**Error: %s (in %s)", e->errstr, e->func_name);
      return;
      }

   qWarning ().noquote ()
      << QString ("**Error: %1 (in %2)").arg (e->errstr).arg (e->func_name);

   /* The frames which make the error are no help in finding out who
      wanted it, so drop them. They are dropped by name rather than by
      counting, since whether each one is really on the stack depends
      on what the compiler decided to inline; a frame with no name at
      all is one of these too, since the ones here are private to their
      own file and the compiler may split a function in half */
   const QStringList trace = utilBacktrace (0);
   bool started = false;

   for (const QString &line : trace)
      {
      if (!started && (line.startsWith ("err_") || line.contains ("merr_make")
                       || line.contains ("(+0x")))
         continue;
      started = true;
      qWarning ().noquote () << QString ("   %1").arg (line);
      }
   }


err_info *err_copy (err_info *err)
   {
   if (err)
      {
      static_copy = *err;
      return &static_copy;
      }
   return err;
   }


err_info *err_vmake (const char *func_name, int errnum, va_list ptr)
   {
   static_err.func_name = func_name;
   static_err.errnum = errnum;
   vsnprintf (static_err.errstr, sizeof (static_err.errstr), err_msg [errnum],
              ptr);
   return &static_err;
   }


err_info *err_make (const char *func_name, int errnum, ...)
   {
   va_list ptr;
   err_info *e;

   va_start (ptr, errnum);
   e = err_vmake (func_name, errnum, ptr);
   va_end (ptr);
   err_report (e);

   return e;
   }


err_info *err_make_new (const char *func_name, int errnum, ...)
   {
   va_list ptr;
   err_info *e = new err_info;

   e->func_name = func_name;
   e->errnum = errnum;
   va_start (ptr, errnum);
   vsnprintf (e->errstr, sizeof (e->errstr), err_msg [errnum], ptr);
   va_end (ptr);
   err_report (e);

   return e;
   }


err_info *err_subsume (const char *func_name, err_info *err, int errnum, ...)
   {
   va_list ptr;
   if (!err)
      return NULL;
   err_info serr, *e;

   serr = *err;
   va_start (ptr, errnum);
   e = err_vmake (func_name, errnum, ptr);
   va_end (ptr);
   strcat (e->errstr, ": ");
   strcat (e->errstr, serr.errstr);
   err_report (e);

   return e;
   }


int err_systemf (const char *cmd, ...)
   {
   char str [256];
   va_list ptr;

   va_start (ptr, cmd);
   vsnprintf (str, sizeof (str), cmd, ptr);
   va_end (ptr);
//   printf ("cmd: %s.\n", str);
   return system (str);
   }


/** fix a filename so that it can be passed to a shell:

   - quotes ' */

void err_fix_filename (const char *in, char *out)
   {
   for (; *in; in++)
      {
      if (strchr ("\' &()$", *in))
         *out++ = '\\';
//      if (*in == '$')
//         *out++ == '$';
      *out++ = *in;
      }
   *out = '\0';
   }


/* util_bytes_to_user: convert a number of bytes to a more useful string
representation. Eg 5653 becomes 5k. Similar (I hope) to the way the filer
does it. buff must hold at least UTIL_BYTES_LEN characters */

char *util_bytes_to_user (char *buff, unsigned bytes)
    {
    if (bytes < 0x1000)
       snprintf (buff, UTIL_BYTES_LEN, "%4d ", bytes);
    else
       {
       bytes = (bytes + 512) >> 10;
       if (bytes < 0x1000)
          snprintf (buff, UTIL_BYTES_LEN, "%4dK", bytes);
       else
          {
          bytes = (bytes + 512) >> 10;
          snprintf (buff, UTIL_BYTES_LEN, "%4dM", bytes);
          }
       }
    return buff;
    }

