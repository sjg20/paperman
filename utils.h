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
/*
   Project:    Maxview
   Author:     Simon Glass
   Copyright:  2001-2009 Bluewater Systems Ltd, www.bluewatersys.com
   File:       utils.h
   Started:    5/6/09

   This file contains utility functions which don't belong anywhere else.
*/


#ifndef __utils_h
#define __utils_h


#include <cstdio>

#include <QList>
#include <QLoggingCategory>
#include <QString>

#include <QTextStream>
#include <QVariantList>

class QCoreApplication;
class QDate;
class QDateTime;
class QDropEvent;
class Operation;

typedef unsigned char byte;

typedef struct cpoint
   {
   int x, y;
   } cpoint;

// Based on simpletreemodel/treeitem.h Qt5 example
class TreeItem
{
public:
    explicit TreeItem(const QVector<QVariant> &data, TreeItem *parentItem = nullptr);
    ~TreeItem();

    void appendChild(TreeItem *child);

    TreeItem *child(int row);

    // Find a child by dirName()
    TreeItem *child(const QString& name) const;

    const TreeItem *childConst(int row) const;
    bool isDir() const;
    void setDir(bool isdir);
    int childCount() const;
    int columnCount() const;
    QVariant data(int column) const;
    QString dirName() const;
    int row() const;
    TreeItem *parentItem();
    void dump(int indent = 0) const;

    /**
     * @brief Write the tree below this item, one item to a line
     * @param level  Depth of this item; use 0 for the root
     * @param mtimes true to include the mtime() of each directory
     */
    void write(QTextStream& stream, int level, bool mtimes = false) const;

    //! Read what write() wrote, with the mtime() of each directory if there
    static bool read(QTextStream& stream, TreeItem *parent, int level);
    void freeChildren();
    static void freeTree(TreeItem *tree);

    /**
     * @brief Adopt the children of another parent
     * @param old_parent Parent containing children to adopt
     *
     * All children become children of this tree and are removed from the old
     * parent
     */
    void adopt(TreeItem *old_parent);

    //! Take all the children out of this item, which no longer owns them
    QVector<TreeItem *> takeChildren();

    /**
     * @brief Get when the directory was last seen to change
     *
     * This is its modification time on disk, in ms since 1970, when its
     * children were listed, or 0 if that is not known
     */
    qint64 mtime() const { return m_mtime; }
    void setMtime(qint64 mtime) { m_mtime = mtime; }

    /**
     * @brief Find a node in the tree
     * @param pathRelative path to the node, starting from tee root
     * Return: pointer to the tree item, or NULL if not found
     */
    const TreeItem *findItem(QString path) const;

    /* returns a writeable TreeItem */
    TreeItem *findItemW(QString path);

    /**
     * @brief See whether this item's subdirectories are the ones given
     * @param names  Leaf names of the subdirectories, in any order
     * Return: true if they are the same; files are not considered
     */
    bool sameDirs(const QStringList& names) const;

private:
    QVector<TreeItem*> m_childItems;
    QVector<QVariant> m_itemData;
    TreeItem *m_parentItem;
    bool m_isDir;  // true if this is a directory
    qint64 m_mtime = 0;  // see mtime()
};

/** retrieves a list of sizes from the Qt settings file.

    The setting used is base + "splitter/n/size" where n runs from
    1 to however many it finds.

    This function returns true if any records can be read, and updates
    the size array with a list of the numbers read.

    \param base      base name for setting
    \param size      size array to add to */
bool getSettingsSizes (QString base, QList<int> &size);

/** writes the given size settings out to the Qt settings file.

    The setting used is base + "splitter/n/size" where n runs from
    1 to the number of elements in the list */
void setSettingsSizes (QString base, QList<int> &size);

/** make a thumbnail of a JPEG file (quickly)

   The preview is taken from the current image scalled by PREVIEW_SIZE in each direction. The output
   buffer is either a 1 byte per pixel greyscale preview, or a 3 byte per pixel colour preview. In
   the latter case, the order of red and green is swapped from normal, as required by maxview format.

   Preview data is inverted - that means that the bottom row of the image appears first.

   \param data      data buffer containing JPEG file
   \param insize    data buffer size (number of bytes of JPEG data)
   \param *destp    returns an allocated buffer containing the preview data
   \param *dest_sizep  returns the allocated buffer size
   \param *sizep    returns the preview size

   \returns the last valid row of JPEG data decoded (can be used to crop the image) */
int jpeg_thumbnail (byte *data, int insize, byte **destp, int *dest_sizep, cpoint *sizep);

/** decode JPEG data into an image

   \param data        the JPEG data to decode
   \param size        the size of the data buffer
   \param dest        destimation buffer (which must be big enough)
   \param line_bytes  number of bytes per line in the output
   \param max_width   if not -1, then this is the maximum width available in the destination */
void jpeg_decode (byte *data, int size, byte *dest, int line_bytes,
                  int bpp, int max_width, int max_height);

/** Cut the sides off a JPEG without decoding it

   The pixels are left exactly as the scanner sent them: only the blocks
   outside the columns wanted are dropped, so nothing is decoded and
   nothing is encoded again. A cut can only fall on a block boundary, so
   the left edge moves out to the boundary below it and a little more of
   the page is kept than was asked for.

   \param data   the JPEG data
   \param size   how many bytes of it there are
   \param lo     the first column wanted
   \param hi     the last column wanted
   \param out    returns the cropped JPEG
   \returns the column the result starts at, or -1 if it could not be
            cropped, in which case the JPEG should be stored as it is */
int jpegCrop (const byte *data, int size, int lo, int hi, QByteArray &out);

/** split a filename into its name and its extension, which starts at the
    last dot, so that a name may hold dots of its own

   \param fname  the filename, with no directory
   \param ext    returns the extension, with its dot, or an empty string if
                 the filename has no dot
   \returns the filename without the extension */
QString removeExtension (const QString &fname, QString &ext);

/** JPEG-encode an image tile

   \param image       source pixels
   \param tile_size   tile size in pixels (the width may be padded
                      beyond the source image)
   \param outbuff     output buffer
   \param size        in: buffer size; out: encoded size, or -1 if the
                      output did not fit in the buffer
   \param bpp         source depth (8, 24 or 32)
   \param line_bytes  source bytes per line
   \param quality     JPEG quality (0-100)
   \param valid_width number of pixels present in each source row; any
                      further (padding) columns repeat the last valid
                      pixel rather than reading beyond the source.
                      -1 means the full tile width is valid */
void jpeg_encode (byte *image, cpoint *tile_size, byte *outbuff, int *size,
            int bpp, int line_bytes, int quality, int valid_width = -1);

void memtest (const char *name);

QImage utilConvertImageToGrey (QImage &image);

QImage util_smooth_scale_image (QImage &image, QSize size);

/** creates a temporary file and returns its name. You should allocate
PATH_MAX + 1 bytes for the input string

   \param tmp  place to put temporary file
   \returns error, or NULL if all ok */
struct err_info *util_get_tmp (char *tmp);

/** build a zip file from a list of files

   \param zip     zip file
   \param fnamelist list of filenames to add to the zip (without their path) */
err_info *util_buildZip (QString &zip, const QStringList &fnamelist);

#define UTIL_PAGE_PREFIX "_p"

/** given a filename, try to make it unique by adding numbers, etc.

   Any text from UTIL_PAGE_PREFIX onwards is ignored (this allows use to
   check for files with page number suffixes.

   \param fname    the original filename (excluding extension)
   \param dir      the directory to check
   \param ext      the file extension with dot - e.g. ".max"
   \param returns  the unique filename (without extension or directory), or
                     null if nothing unique can be found (probably a
                     filesystem fault) */
QString util_findNextFilename (QString fname, QString dir, QString ext);

/** As util_findNextFilename(), but with @p names as the files there are,
    as for a folder on a server, whose files are not on this disk */
QString util_findNextName (QString fname, const QStringList &names);

/** increment a filename

   There are various rules. It will increment numbers on the end of a filename, but only if
   single digit, or preceeded by _. Otherwise it will append a number, or _ + number if a number
   already exists

   \param name   old name, returns new name
   \param useNum true to use a number on the end of the name, else append _ if a number is present */
void util_incrementFilename (QString &name, bool useNum = true);

/* given a filename, check that it is unique with the supplied directory. If 
not, mangle the name with numbers until if becomes unique. Keep the extension
the same */
QString util_getUnique (QString fname, QString dir, QString ext);

/** get the login name of the current user 

   \param userName   returns user name, or "whoami" if not found
   \returns error, or NULL if ok */
err_info *util_getUsername (QString &userName);

/* Remove single quotes ' at the start and end of a string if present.

  \param str   String to process
  \returns string without quotes, or unchanged if there are no quotes */
/** How long something took, to read at a glance: 45s, 1m4s, 1h2m3s

   \param ms   how many milliseconds it took
   \returns the time as a string */
QString utilTimeStr (qint64 ms);

/** Log what paperman was built from and which scanner libraries it has
    loaded, with the date each was built

    \param when   a word saying at what point this is being logged */
void utilLogBuild (const char *when);

/** Write what every message box says to the log as it appears, so that
    what the user was told is in the log with everything else

    \param app   the application whose dialogs to watch */
void utilLogDialogs (QCoreApplication *app);

/** Write to the log how the program looks, with the style, the colour
    scheme the desktop asks for and the colours in use, which decide
    whether the dark icons are used */
void utilLogLook (void);

/** Diagnostics which are only of interest when something is being
    investigated: the view changing, errors as they are created, pages
    being read. These are quiet unless --log is used, so that a normal run
    says nothing */
Q_DECLARE_LOGGING_CATEGORY (logView)
Q_DECLARE_LOGGING_CATEGORY (logErr)
Q_DECLARE_LOGGING_CATEGORY (logBuild)
Q_DECLARE_LOGGING_CATEGORY (logOcr)
Q_DECLARE_LOGGING_CATEGORY (logUndo)
Q_DECLARE_LOGGING_CATEGORY (logModel)

/** Turn on the diagnostic categories above, for when the log is wanted */
void utilLogEnable (void);

/** Report something going wrong, without saying it over and over

    The first time a thing goes wrong it is reported as it happens;
    while the same thing keeps happening it is only counted, and the
    count is given when something else goes wrong or when paperman
    stops. A fault which affects every page of a scan therefore costs
    two lines rather than one per page.

    \param what   what went wrong, as the user should read it */
void utilReportOnce (const QString &what);

/** Give the count of whatever utilReportOnce() is still holding, so
    that it is in the log before something which needs to be read
    alongside it */
void utilReportFlush (void);

/** how many frames of a stack are worth printing */
#define MAX_TRACE_DEPTH 64

/** Say what the program is in the middle of doing, innermost first

    Each frame is given as the name of the function and the file it came
    from, as far as those can be worked out; a frame with no name at all
    is given as the address. This needs glibc and returns nothing
    without it.

    \param skip   how many frames to leave off the top, so that a caller
                  which prints this itself need not show itself doing so
    \return the frames above the caller, innermost first */
QStringList utilBacktrace (int skip);

QString utilRemoveQuotes (QString str);

/**
 * @brief Find a year in a filename
 * @param fname    Filename to check
 * @param foundPos Position in fname where the match was found
 * @return year (e.g. 2024) or 0 if none found
 *
 * Supported options are:
 *
 * 1. a year number as yyyy
 * 2. mmmyy or yymmm where mmm is a 3-character month name, yy 2-digit year
 */
int utilDetectYear(const QString& fname, int& foundPos);

/**
 * @brief Find a month in a filename
 * @param fname   Filename to check
 * @param foundPos Position in fname where the match was found
 * @return month (1=January, 12=December) or 0 if none
 */
int utilDetectMonth(const QString& fname, int& foundPos);

/**
 * @brief Suggest possible existing directories and new ones to create
 * @param date     Date to use for searching
 * @param matches  Returns a sorted list of matches
 * @param missing  Returns a list of directories which could be created to make
 *                 a better match
 * @param keep_other_dates  Include directories dated with another year or
 *                 month, ranked after the rest. Without this they are
 *                 dropped, which suits suggestion lists but not searches
 * @return List of matches in order of quality
 */
QStringList utilDetectMatches(const QDate& date, QStringList& matches,
                              QStringList& missing,
                              bool keep_other_dates = false);

/**
 * @brief Find the folders whose months utilDetectMatches() will look at
 * @param date     Date to use
 * @param matches  Folders to look through
 * @return Those named for the year of @date or the year before, with the
 *         year as the last part of the path
 */
QStringList utilYearFolders(const QDate& date, const QStringList& matches);

/**
 * @brief Check if a particular drop event is supported by Paperman
 * @param event         Event to check
 * @param allowedTypes  List of allowed types, e.g.
 *                      {"application/vnd.text.list", "text/uri-list"}
 * @return true if OK, false if not
 *
 * A warning is shown if the type is not supported
 */
bool utilDropSupported(QDropEvent *event, const QStringList& allowedTypes);

/**
 * @brief Open a file, as fopen() does, whatever characters its path has
 * @param path  Path of the file
 * @param mode  As for fopen()
 * @return the file, or nullptr if it cannot be opened
 */
FILE *utilOpenFile(const QString& path, const char *mode);

/**
 * @brief Scan a directory to discover files and subdirectories
 * @param dirPath  Path to scan, without training "/"
 * @param op       Operation to update
 * @return Tree, with the children containing the subdirectories and files in
 *     @dirPath
 */
TreeItem *utilScanDir(QString dirPath, Operation *op);

/**
 * @brief Bring a tree from utilScanDir() up to date with what is on disk
 * @param dirPath  Path of the directory, without trailing "/"
 * @param item     Item for the directory; everything below it is updated
 * @return true if anything in the tree has changed
 *
 * Adding, renaming or removing something in a directory changes its
 * modification time. This looks at that time for each directory in the tree and
 * lists only those where it is not the same as when they were last listed, so
 * it is much quicker than utilScanDir()
 */
bool utilSyncTree(const QString& dirPath, TreeItem *item);

/**
 * @brief List the subdirectories that utilScanDir() would find in a directory
 * @param dirPath  Path to look in, without trailing "/"
 * @return Their leaf names, without looking inside them
 */
QStringList utilListDirs(const QString& dirPath);

/**
 * @brief Write a tree to a text file
 * @param fname  Output filename
 * @param tree   Tree to write
 * @return true if oK, false on error
 *
 * The format is a flattened tree, one file/dir per line, with the number of
 * leading spaces indicating the level of each file/dir, for example:
 *
 *  02feb
 *   1 albertons.max
 *   big_purchase
 *    tv.max
 *  03mar
 */
bool utilWriteTree(QString fname, TreeItem *tree);

/**
 * @brief Read in a flattened cache
 * @param fname     Input filename
 * @param rootName  Name to use for root node
 * @return Pointer to the tree, or nullptr on failure
 *
 * This reads the same file written by utilScanDir(), producing a tree matching
 * the one that was written
 */
TreeItem *utilReadTree(QString fname, QString rootName);

/**
 * @brief Set the correct permissions for a file
 * @param fname  Filename to update
 * @return true if OK, false on error
 */
bool utilSetGroup(const QString& fname);

/**
 * @brief Set the correct group for a directory
 * @param fname  Filename to update
 * @return true if OK, false on error
 */
bool utilSetDirGroup(const QString& dirname);

/**
 * @brief Get the login name of the user
 * @return login name, or "" if not found
 */
QString utilUserName();

/** record that the program is running without a user at the screen (the
    test suite or the command-line scan mode): error reports go to the
    console instead of a modal dialog, which would otherwise wait forever */
void utilSetHeadless(bool headless);
bool utilHeadless();

class QPalette;
class QStyle;

#ifndef QT_NO_WIDGETS
/** the colours for painting items in the page and desktop views: the
    application's, which are not the style's own when paperman is set to be
    light or dark whatever the desktop is. They are kept until the style or
    the application's colours change */
const QPalette &utilStylePalette(QStyle *style);
#endif

/** rename a file, retrying briefly if it fails

    On Windows a file which has just been written is often still held
    open for a moment by the search indexer or virus scanner, so a rename
    can fail transiently; Windows also refuses to rename a file another
    process has open

    \param from   existing path
    \param to     new path, which must not exist
    \param error  returns the error string on failure
    \returns true on success */
bool utilRenameFile(const QString &from, const QString &to, QString *error);

/** replace a file with another in one step, retrying briefly as for
    utilRenameFile(): at every moment the file is either the old one or
    the new one, so a crash cannot lose it

    \param from   existing path, on the same filesystem as @to
    \param to     path to replace, which need not exist
    \param error  returns the error string on failure
    \returns true on success */
bool utilReplaceFile(const QString &from, const QString &to, QString *error);

/** set a file's date, such as to put back what it was before a change which
    is not to its contents as the user sees them

    \param path   the file
    \param when   its new date of modification
    \param error  returns the error string on failure
    \returns true on success */
bool utilSetFileDate(const QString &path, const QDateTime &when,
                     QString *error);

/**
 * @brief Set up the utils file
 * @param group  Name of the public group to use for utilSetGroup()
 */
void utilInit(const QString& group);

/**
 * @brief Detect the effective colour depth of an image
 * @param image  Image to analyse (32bpp ARGB, or 8/1bpp indexed)
 * @return 1 for monochrome, 8 for greyscale, 24 for colour
 *
 * For images with depth <= 8 the stored depth is returned directly.
 * For 32bpp images all pixels are scanned; a channel spread of <= 10 is
 * treated as greyscale (handles scanner colour noise).  Anti-aliased text
 * fringes (grey values near black or white) are treated as monochrome
 * since at 300 DPI the thresholded result is visually identical.
 */
int utilImageDepth(const QImage &image);

/**
 * @brief Convert an image to a lower colour depth
 * @param image         Image to convert
 * @param target_depth  Desired depth: 1, 8 or 24
 * @return Converted image (may share data if no conversion is needed)
 */
QImage utilReduceDepth(QImage &image, int target_depth);

#ifndef QT_NO_WIDGETS
#include "svgicon.h"

class QWidget;

/** Give each action and button in a widget the icon its 'paperIcon'
 *  property names, which the .ui files set in place of an icon
 *
 * @param widget   the widget, whose children are looked through */
void utilSetIcons (QWidget *widget);
#endif

/** check whether the current desktop theme is dark
 *
 * @return true if the window text is brighter than the window background */
bool utilIsDarkMode(void);

#endif
