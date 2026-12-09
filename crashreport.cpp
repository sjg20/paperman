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

X-Comment: On Debian GNU/Linux systems, the complete text of the GNU General
 Public License can be found in the /usr/share/common-licenses/GPL file.
*/

/* Once the program has crashed, little can be relied on: the heap may be
   damaged and a lock may be held by the thread which crashed. So the
   handlers here allocate nothing and use only the system's own calls,
   writing from buffers set up by CrashReport::install(). What they
   write, they write a line at a time, so that whatever is found before
   something goes wrong is kept */

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QSysInfo>

#include <atomic>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <stdexcept>
#include <thread>

#include "config.h"
#include "crashreport.h"

#if defined(Q_OS_WIN)
#include <windows.h>
#include <dbghelp.h>
#elif !defined(Q_OS_WASM)
#include <dlfcn.h>
#include <execinfo.h>
#include <fcntl.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#define CRASH_POSIX
#endif

namespace
{

//! how many reports which have been dealt with are kept
const int keep_done = 5;

// there is nothing to catch crashes with in a web browser
#if defined(Q_OS_WIN) || defined(CRASH_POSIX)

//! how many of the program's last messages a report gives
const int msg_count = 24;

//! the longest message kept, with its type and the nul
const int msg_len = 240;

//! the most places in a stack which a report gives
const int max_frames = 64;

bool installed;
bool test_mode;            //!< crashing on purpose, for a test

//! the start of each report: the program, its version and the system
char header [1024];

//! the program's last messages, a ring of them
char msgs [msg_count][msg_len];
std::atomic<unsigned> msg_next;
QtMessageHandler old_handler;

//! what an exception which nothing caught said, if there was one
char uncaught [msg_len];
std::terminate_handler old_terminate;

//! set by the first crash, so that a crash while reporting it is not
std::atomic<bool> crashing;

#ifdef Q_OS_WIN
wchar_t dir [MAX_PATH];
DWORD main_thread;
ULONGLONG start_ms;

typedef BOOL (WINAPI *dump_fn) (HANDLE, DWORD, HANDLE, MINIDUMP_TYPE,
                                PMINIDUMP_EXCEPTION_INFORMATION,
                                PMINIDUMP_USER_STREAM_INFORMATION,
                                PMINIDUMP_CALLBACK_INFORMATION);
dump_fn write_dump;
#elif defined(CRASH_POSIX)
char dir [4096];
pthread_t main_thread;
time_t start_secs;
char alt_stack [64 * 1024];
#endif

/** A line of a report, put together without allocating, and written to
    the report's file as each line is finished */
class Out
   {
public:
   void str (const char *s)
      {
      while (*s)
         put (*s++);
      }

   void put (char ch)
      {
      if (_len < sizeof (_buf))
         _buf [_len++] = ch;
      }

   void hex (uint64_t val)
      {
      char digits [16];
      int count = 0;

      str ("0x");
      do
         {
         digits [count++] = "0123456789abcdef" [val & 15];
         val >>= 4;
         }
      while (val);
      while (count)
         put (digits [--count]);
      }

   void dec (uint64_t val, int width = 0)
      {
      char digits [20];
      int count = 0;

      do
         {
         digits [count++] = '0' + val % 10;
         val /= 10;
         }
      while (val);
      while (count < width)
         digits [count++] = '0';
      while (count)
         put (digits [--count]);
      }

   //! the line so far, as a string, for a line which is not written
   const char *text ()
      {
      _buf [qMin (_len, sizeof (_buf) - 1)] = '\0';
      return _buf;
      }

   //! finish the line and write it
   void line ()
      {
      put ('\n');
      flush ();
      }

   void flush ()
      {
#ifdef Q_OS_WIN
      DWORD done;

      if (_file != INVALID_HANDLE_VALUE)
         WriteFile (_file, _buf, (DWORD)_len, &done, NULL);
#elif defined(CRASH_POSIX)
      if (_file >= 0 && write (_file, _buf, _len) < 0)
         {
         // nothing more can be done
         }
#endif
      _len = 0;
      }

#ifdef Q_OS_WIN
   HANDLE _file = INVALID_HANDLE_VALUE;
#else
   int _file = -1;
#endif

private:
   char _buf [1024];
   size_t _len = 0;
   };

Out out;

/** put a date and time into a line, as 2026-12-09 10:11:12 or, for a file
    name, 20261209-101112 */
void putTime (Out &line, int year, int month, int day, int hour, int min,
              int sec, bool for_name)
   {
   line.dec (year, 4);
   if (!for_name)
      line.put ('-');
   line.dec (month, 2);
   if (!for_name)
      line.put ('-');
   line.dec (day, 2);
   line.put (for_name ? '-' : ' ');
   line.dec (hour, 2);
   if (!for_name)
      line.put (':');
   line.dec (min, 2);
   if (!for_name)
      line.put (':');
   line.dec (sec, 2);
   }

//! the last part of a path, after its last separator
template <typename T> const T *leaf (const T *path)
   {
   const T *last = path;

   for (const T *ptr = path; *ptr; ptr++)
      if (*ptr == '/' || *ptr == '\\')
         last = ptr + 1;
   return last;
   }

//! keep each message, and pass it on to whatever was handling them
void keepMessage (QtMsgType type, const QMessageLogContext &ctx,
                  const QString &msg)
   {
   /* debugging messages are left out, as there can be a great many of
      them when the log is on */
   if (type != QtDebugMsg && !crashing)
      {
      QByteArray text = msg.toUtf8 ();
      char *slot = msgs [msg_next++ % msg_count];
      int len = qMin ((int)text.size (), msg_len - 3);

      slot [0] = type == QtInfoMsg ? 'I' : type == QtWarningMsg ? 'W'
            : type == QtCriticalMsg ? 'C' : 'F';
      slot [1] = ' ';
      memcpy (slot + 2, text.constData (), len);
      slot [len + 2] = '\0';

      // a message may run over several lines; keep it to one
      for (char *ptr = slot; *ptr; ptr++)
         if (*ptr == '\n' || *ptr == '\r')
            *ptr = ' ';
      }
   if (old_handler)
      old_handler (type, ctx, msg);
   }

/** note what an exception which nothing caught said, then go on as the
    program would have */
void onTerminate ()
   {
   std::exception_ptr exc = std::current_exception ();

   if (exc)
      {
      const char *what = "of a kind which is not a std::exception";
      std::string text;

      try
         {
         std::rethrow_exception (exc);
         }
      catch (const std::exception &e)
         {
         text = e.what ();
         what = text.c_str ();
         }
      catch (...)
         {
         }
      strncpy (uncaught, what, sizeof (uncaught) - 1);
      }
   if (old_terminate)
      old_terminate ();
   abort ();
   }

/** create the report's file, named from the time; the minidump has the
    same name with a different ending

   \param stem    returns the name, without its ending
   \returns true if it was created */
bool openReport (char *stem, size_t size)
   {
   Out name;
   size_t len;

#ifdef Q_OS_WIN
   SYSTEMTIME now;

   GetSystemTime (&now);
   name.str ("crash-");
   putTime (name, now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute,
            now.wSecond, true);
   name.put ('-');
   name.dec (GetCurrentProcessId ());
#else
   struct timespec ts;
   struct tm tm;

   clock_gettime (CLOCK_REALTIME, &ts);
   gmtime_r (&ts.tv_sec, &tm);
   name.str ("crash-");
   putTime (name, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
            tm.tm_min, tm.tm_sec, true);
   name.put ('-');
   name.dec (getpid ());
#endif

   // the line is not written: it is just somewhere to build the name
   const char *built = name.text ();

   for (len = 0; len < size - 1 && built [len]; len++)
      stem [len] = built [len];
   stem [len] = '\0';

#ifdef Q_OS_WIN
   wchar_t path [MAX_PATH + 64];
   size_t pos = 0;

   for (const wchar_t *ptr = dir; *ptr && pos < MAX_PATH; ptr++)
      path [pos++] = *ptr;
   path [pos++] = L'\\';
   for (const char *ptr = stem; *ptr; ptr++)
      path [pos++] = *ptr;
   for (const char *ptr = ".txt"; *ptr; ptr++)
      path [pos++] = *ptr;
   path [pos] = 0;
   out._file = CreateFileW (path, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                            FILE_ATTRIBUTE_NORMAL, NULL);
   return out._file != INVALID_HANDLE_VALUE;
#else
   char path [sizeof (dir) + 64];
   size_t pos = 0;

   for (const char *ptr = dir; *ptr && pos < sizeof (dir); ptr++)
      path [pos++] = *ptr;
   path [pos++] = '/';
   for (const char *ptr = stem; *ptr; ptr++)
      path [pos++] = *ptr;
   for (const char *ptr = ".txt"; *ptr; ptr++)
      path [pos++] = *ptr;
   path [pos] = 0;
   out._file = open (path, O_WRONLY | O_CREAT | O_EXCL, 0600);
   return out._file >= 0;
#endif
   }

//! write the start of a report: the header, the time and the thread
void writeStart (bool main)
   {
   out.str (header);
   out.flush ();

   out.str ("time: ");
#ifdef Q_OS_WIN
   SYSTEMTIME now;

   GetSystemTime (&now);
   putTime (out, now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute,
            now.wSecond, false);
   out.str (" UTC, after ");
   out.dec ((GetTickCount64 () - start_ms) / 1000);
#else
   struct timespec ts;
   struct tm tm;

   clock_gettime (CLOCK_REALTIME, &ts);
   gmtime_r (&ts.tv_sec, &tm);
   putTime (out, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
            tm.tm_min, tm.tm_sec, false);
   out.str (" UTC, after ");
   out.dec (ts.tv_sec - start_secs);
#endif
   out.str ("s");
   out.line ();

   out.str ("thread: ");
   out.str (main ? "main" : "other");
   out.line ();
   }

//! write the end of a report: the exception nothing caught and messages
void writeEnd ()
   {
   if (*uncaught)
      {
      out.str ("uncaught exception: ");
      out.str (uncaught);
      out.line ();
      }

   unsigned next = msg_next;
   bool any = false;

   for (unsigned i = 0; i < msg_count; i++)
      {
      const char *msg = msgs [(next + i) % msg_count];

      if (!*msg)
         continue;
      if (!any)
         {
         out.str ("messages:");
         out.line ();
         any = true;
         }
      out.str ("  ");
      out.str (msg);
      out.line ();
      }
   }

#ifdef Q_OS_WIN

//! put a place in the stack into a line, as module+offset
void putPlace (Out &line, DWORD64 pc)
   {
   static wchar_t wname [MAX_PATH];
   static char name [MAX_PATH * 3];
   HMODULE mod = NULL;

   if (GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
                           | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCWSTR)pc, &mod)
       && GetModuleFileNameW (mod, wname, MAX_PATH)
       && WideCharToMultiByte (CP_UTF8, 0, leaf (wname), -1, name,
                               sizeof (name), NULL, NULL))
      {
      line.str (name);
      line.put ('+');
      line.hex (pc - (DWORD64)mod);
      }
   else
      line.hex (pc);
   }

const char *exceptionName (DWORD code)
   {
   switch (code)
      {
      case EXCEPTION_ACCESS_VIOLATION:
         return "access violation";
      case EXCEPTION_STACK_OVERFLOW:
         return "stack overflow";
      case EXCEPTION_INT_DIVIDE_BY_ZERO:
         return "division by zero";
      case EXCEPTION_ILLEGAL_INSTRUCTION:
         return "illegal instruction";
      case EXCEPTION_PRIV_INSTRUCTION:
         return "privileged instruction";
      case EXCEPTION_IN_PAGE_ERROR:
         return "page could not be read in";
      case EXCEPTION_BREAKPOINT:
         return "breakpoint";
      case EXCEPTION_DATATYPE_MISALIGNMENT:
         return "misaligned data";
      case 0x40000015:   // STATUS_FATAL_APP_EXIT
         return "abort";
      default:
         return "exception";
      }
   }

//! write each place in the stack, from the context of the crash
void writeStack (const CONTEXT *crashed)
   {
   static CONTEXT ctx;

   ctx = *crashed;
   out.str ("stack:");
   out.line ();
   for (int i = 0; i < max_frames; i++)
      {
#if defined(__aarch64__) || defined(_M_ARM64)
      DWORD64 pc = ctx.Pc, sp = ctx.Sp;
#elif defined(__x86_64__) || defined(_M_X64)
      DWORD64 pc = ctx.Rip, sp = ctx.Rsp;
#else
      DWORD64 pc = 0, sp = 0;
#endif
      if (!pc)
         break;
      out.str ("  ");
      out.dec (i);
      out.put (' ');
      putPlace (out, pc);
      out.line ();

#if defined(__aarch64__) || defined(_M_ARM64) || defined(__x86_64__) \
   || defined(_M_X64)
      DWORD64 base = 0;
      PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry (pc, &base, NULL);

      if (fn)
         {
         PVOID data;
         DWORD64 frame;

         RtlVirtualUnwind (UNW_FLAG_NHANDLER, base, pc, fn, &ctx, &data,
                           &frame, NULL);
         }
      else
         {
         /* a function which calls nothing has no unwinding information,
            and leaves its return address where its caller put it */
#if defined(__aarch64__) || defined(_M_ARM64)
         ctx.Pc = ctx.Lr;
#else
         DWORD64 ret;
         SIZE_T got;

         // the stack may not be what it should, so read it with care
         if (!ReadProcessMemory (GetCurrentProcess (), (LPCVOID)sp, &ret,
                                 sizeof (ret), &got) || got != sizeof (ret))
            break;
         ctx.Rip = ret;
         ctx.Rsp += 8;
#endif
         }
#if defined(__aarch64__) || defined(_M_ARM64)
      if (ctx.Pc == pc && ctx.Sp == sp)
         break;
#else
      if (ctx.Rip == pc && ctx.Rsp == sp)
         break;
#endif
#else
      (void)sp;
      break;
#endif
      }
   }

struct Crash
   {
   EXCEPTION_POINTERS *ep;
   DWORD thread;
   };

/** write the report and minidump for a crash; this runs in a thread of
    its own, so that there is room on its stack even when the crash was
    the crashed thread's stack running out */
DWORD WINAPI reportCrash (LPVOID arg)
   {
   const Crash *crash = (const Crash *)arg;
   const EXCEPTION_RECORD *rec = crash->ep->ExceptionRecord;
   char stem [64];

   if (!openReport (stem, sizeof (stem)))
      return 0;
   writeStart (crash->thread == main_thread);

   out.str ("crash: ");
   out.str (exceptionName (rec->ExceptionCode));
   out.str (" (");
   out.hex (rec->ExceptionCode);
   out.put (')');
   if (rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION
       && rec->NumberParameters >= 2)
      {
      ULONG_PTR kind = rec->ExceptionInformation [0];

      out.str (kind == 0 ? " reading " : kind == 1 ? " writing "
               : " running ");
      out.hex (rec->ExceptionInformation [1]);
      }
   out.str (" at ");
   putPlace (out, (DWORD64)rec->ExceptionAddress);
   out.line ();

   writeStack (crash->ep->ContextRecord);
   writeEnd ();
   CloseHandle (out._file);
   out._file = INVALID_HANDLE_VALUE;

   if (write_dump)
      {
      wchar_t path [MAX_PATH + 64];
      size_t pos = 0;

      for (const wchar_t *ptr = dir; *ptr && pos < MAX_PATH; ptr++)
         path [pos++] = *ptr;
      path [pos++] = L'\\';
      for (const char *ptr = stem; *ptr; ptr++)
         path [pos++] = *ptr;
      for (const char *ptr = ".dmp"; *ptr; ptr++)
         path [pos++] = *ptr;
      path [pos] = 0;

      HANDLE file = CreateFileW (path, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                                 FILE_ATTRIBUTE_NORMAL, NULL);

      if (file != INVALID_HANDLE_VALUE)
         {
         MINIDUMP_EXCEPTION_INFORMATION info;

         info.ThreadId = crash->thread;
         info.ExceptionPointers = crash->ep;
         info.ClientPointers = FALSE;
         write_dump (GetCurrentProcess (), GetCurrentProcessId (), file,
                     (MINIDUMP_TYPE)(MiniDumpNormal | MiniDumpWithThreadInfo
                                     | MiniDumpWithUnloadedModules),
                     &info, NULL, NULL);
         CloseHandle (file);
         }
      }
   return 0;
   }

void report (EXCEPTION_POINTERS *ep)
   {
   static Crash crash;
   HANDLE thread;

   crash.ep = ep;
   crash.thread = GetCurrentThreadId ();
   thread = CreateThread (NULL, 256 * 1024, reportCrash, &crash, 0, NULL);
   if (thread)
      {
      WaitForSingleObject (thread, 60000);
      CloseHandle (thread);
      }
   }

LONG WINAPI onException (EXCEPTION_POINTERS *ep)
   {
   const EXCEPTION_RECORD *rec = ep->ExceptionRecord;

   /* GCC throws a C++ exception as one of these. One which nothing
      catches reaches here, and MinGW's own handler, which this replaces,
      lets it go on, so that the C++ runtime calls std::terminate(); that
      aborts, which is reported along with what the exception said */
   if ((rec->ExceptionCode == 0x20474343        // STATUS_GCC_THROW
        || rec->ExceptionCode == 0x21474343     // STATUS_GCC_UNWIND
        || rec->ExceptionCode == 0x22474343)    // STATUS_GCC_FORCED
       && !(rec->ExceptionFlags & EXCEPTION_NONCONTINUABLE))
      return EXCEPTION_CONTINUE_EXECUTION;

   if (!crashing.exchange (true))
      report (ep);

   /* let Windows go on as it would have, so that it keeps its own
      record of the crash too; a test wants no more than the report */
   return test_mode ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
   }

void onAbort (int)
   {
   if (!crashing.exchange (true))
      {
      alignas (16) static CONTEXT ctx;
      static EXCEPTION_RECORD rec;
      static EXCEPTION_POINTERS ep;

      RtlCaptureContext (&ctx);
      rec.ExceptionCode = 0x40000015;   // STATUS_FATAL_APP_EXIT
#if defined(__aarch64__) || defined(_M_ARM64)
      rec.ExceptionAddress = (PVOID)ctx.Pc;
#elif defined(__x86_64__) || defined(_M_X64)
      rec.ExceptionAddress = (PVOID)ctx.Rip;
#endif
      ep.ExceptionRecord = &rec;
      ep.ContextRecord = &ctx;
      report (&ep);
      }
   if (test_mode)
      _exit (3);
   }

void installHandlers ()
   {
   HMODULE dbghelp = LoadLibraryW (L"dbghelp.dll");
   ULONG reserve = 64 * 1024;

   if (dbghelp)
      write_dump = (dump_fn)(void *)GetProcAddress (dbghelp,
                                                    "MiniDumpWriteDump");
   main_thread = GetCurrentThreadId ();
   start_ms = GetTickCount64 ();

   // keep some stack in hand, for when the main thread's runs out
   SetThreadStackGuarantee (&reserve);
   SetUnhandledExceptionFilter (onException);
   signal (SIGABRT, onAbort);
   }

#elif defined(CRASH_POSIX)

void putPlace (Out &line, void *pc)
   {
   Dl_info info;

   if (dladdr (pc, &info) && info.dli_fname && info.dli_fbase)
      {
      line.str (leaf (info.dli_fname));
      line.put ('+');
      line.hex ((uintptr_t)pc - (uintptr_t)info.dli_fbase);
      }
   else
      line.hex ((uintptr_t)pc);
   }

const char *signalName (int sig)
   {
   switch (sig)
      {
      case SIGSEGV:
         return "segmentation fault";
      case SIGBUS:
         return "bus error";
      case SIGILL:
         return "illegal instruction";
      case SIGFPE:
         return "arithmetic error";
      case SIGABRT:
         return "abort";
      default:
         return "signal";
      }
   }

void onSignal (int sig, siginfo_t *info, void *)
   {
   char stem [64];

   if (!crashing.exchange (true) && openReport (stem, sizeof (stem)))
      {
      void *pcs [max_frames];
      int count;

      writeStart (pthread_equal (pthread_self (), main_thread));

      out.str ("crash: ");
      out.str (signalName (sig));
      out.str (" (signal ");
      out.dec (sig);
      out.put (')');
      if (sig != SIGABRT)
         {
         out.str (" at address ");
         out.hex ((uintptr_t)info->si_addr);
         }
      out.line ();

      count = backtrace (pcs, max_frames);
      out.str ("stack:");
      out.line ();
      for (int i = 0; i < count; i++)
         {
         out.str ("  ");
         out.dec (i);
         out.put (' ');
         putPlace (out, pcs [i]);
         out.line ();
         }
      writeEnd ();
      close (out._file);
      out._file = -1;
      }

   /* the handler has been put back to the default, so this ends the
      program as the signal would have, once this returns */
   signal (sig, SIG_DFL);
   raise (sig);
   }

void installHandlers ()
   {
   static const int sigs [] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT };
   struct sigaction act;
   stack_t stack;
   void *pcs [1];

   main_thread = pthread_self ();
   start_secs = time (NULL);

   /* the first backtrace() loads the library which unwinds the stack,
      which is not something to do after a crash */
   backtrace (pcs, 1);

   // somewhere to run the handler when the stack has run out
   stack.ss_sp = alt_stack;
   stack.ss_size = sizeof (alt_stack);
   stack.ss_flags = 0;
   sigaltstack (&stack, NULL);

   memset (&act, '\0', sizeof (act));
   act.sa_sigaction = onSignal;
   act.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
   sigemptyset (&act.sa_mask);
   for (int sig : sigs)
      sigaction (sig, &act, NULL);
   }

#endif

#endif  // Q_OS_WIN || CRASH_POSIX

//! crash, in a function of its own so that it shows in the stack
Q_NEVER_INLINE void crashHere ()
   {
   /* the compiler can neither know that this is null nor leave out the
      write, so it does not optimise it away */
   volatile int *volatile ptr = nullptr;

   *ptr = 1;
   }

}  // namespace


void CrashReport::install (const char *program, const QString &where)
   {
#if defined(Q_OS_WIN) || defined(CRASH_POSIX)
   if (installed)
      return;
   installed = true;

   QString path = where.isEmpty () ? defaultDir () : where;
   QDir ().mkpath (path);
   test_mode = qEnvironmentVariableIsSet ("PAPERMAN_CRASH_TEST");

   QString head = QString ("Paperman crash report\n"
                           "program: %1 %2\n"
                           "qt: %3\n"
                           "system: %4, %5 %6, %7\n")
      .arg (program, CONFIG_version_str, qVersion (),
            QSysInfo::prettyProductName (), QSysInfo::kernelType (),
            QSysInfo::kernelVersion (), QSysInfo::currentCpuArchitecture ());

#ifdef Q_OS_WIN
   /* the time the program was linked, which tells one build of a version
      from another when looking for the right debug information */
   const char *image = (const char *)GetModuleHandleW (NULL);
   const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)(image
      + ((const IMAGE_DOS_HEADER *)image)->e_lfanew);
   DWORD stamp = nt->FileHeader.TimeDateStamp;

   if (stamp)
      head += QString ("built: %1\n").arg (QDateTime::fromSecsSinceEpoch (
         stamp).toUTC ().toString ("yyyy-MM-dd hh:mm:ss"));

   QString native = QDir::toNativeSeparators (QDir (path).absolutePath ());
   int len = qMin ((int)native.size (), (int)MAX_PATH - 1);

   memcpy (dir, native.utf16 (), len * sizeof (wchar_t));
   dir [len] = 0;
#else
   QByteArray native = QFile::encodeName (QDir (path).absolutePath ());

   strncpy (dir, native.constData (), sizeof (dir) - 1);
#endif
   QByteArray text = head.toUtf8 ();

   strncpy (header, text.constData (), sizeof (header) - 1);

   old_handler = qInstallMessageHandler (keepMessage);
   old_terminate = std::set_terminate (onTerminate);
   installHandlers ();

   if (test_mode)
      crashNow (qgetenv ("PAPERMAN_CRASH_TEST"));
#else
   Q_UNUSED (program);
   Q_UNUSED (where);
#endif
   }


QString CrashReport::defaultDir ()
   {
   QString dir = qEnvironmentVariable ("PAPERMAN_CRASH_DIR");

   if (!dir.isEmpty ())
      return dir;
   return QStandardPaths::writableLocation (
            QStandardPaths::GenericDataLocation) + "/paperman/crashes";
   }


QStringList CrashReport::pending (const QString &dir)
   {
   QStringList found;
   const QFileInfoList list = QDir (dir).entryInfoList ({"crash-*.txt"},
                                    QDir::Files, QDir::Time);

   for (const QFileInfo &info : list)
      found << info.filePath ();
   return found;
   }


QString CrashReport::dumpFor (const QString &report)
   {
   QFileInfo info (report);
   QString dump = info.path () + "/" + info.completeBaseName () + ".dmp";

   return QFile::exists (dump) ? dump : QString ();
   }


void CrashReport::done (const QString &report)
   {
   QFileInfo info (report);
   QDir dir = info.dir ();
   QString stem = info.completeBaseName ();

   dir.remove (stem + ".done");
   dir.rename (info.fileName (), stem + ".done");

   const QFileInfoList list = dir.entryInfoList ({"crash-*.done"},
                                                 QDir::Files, QDir::Time);
   for (int i = keep_done; i < list.size (); i++)
      {
      QString old = list [i].completeBaseName ();

      dir.remove (old + ".done");
      dir.remove (old + ".dmp");
      }
   }


void CrashReport::crashNow (const QByteArray &how)
   {
   qWarning ("crashing on purpose: %s", how.constData ());
   if (how == "abort")
      abort ();
   else if (how == "throw")
      throw std::runtime_error ("a test of the crash report");
   else if (how == "thread")
      {
      std::thread thread (crashHere);

      thread.join ();
      }
   else
      crashHere ();
   }
