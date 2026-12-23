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
   File:       filemax.h
   Started:    26/6/09

   This file implmenents a max stack, which is a file containing a set
   of scanned images and other information
*/


#include <QDateTime>
#include <QHash>
#include <QMap>
#include <QRecursiveMutex>
#include <QImage>

#include "file.h"
#include "utils.h"

struct decode_info;
struct debug_info;


class Filemaxpage;
class Pagecrop;


typedef struct debug_info
   {
   // debugging things which control the code
   int level;       // debug level to us
   int max_steps;   // number of decode steps to do (normally INT_MAX)
   int start_tile;  // start tile to decode
   int num_tiles;   // number of tiles to decode (normally INT_MAX)
   FILE *logf;      // file to send debug ascii data to
   FILE *compf;     // file to which compression info is written

   // from here on, debug status info
   int step;        // current step
   } debug_info;


typedef struct cache_info
   {
   QByteArray buff;
//    byte *buff;
//   int alloced;   //!< amount alloced to cache
//   int size;      //!< size of cache
   int pos;       //!< file position of data in cache
   int len;       //!< number of valid bytes in the cache
   } cache_info;


typedef struct tile_info
   {
   byte *buf;  // buffer to hold data
   int size;  // size of tile data
   int code;  // unknown
   int other;  // unknown
   } tile_info;


typedef struct part_info
   {
   int start;
   int size;      /* size in header, as adjusted by us */
   int raw_size;  /* size as indicated by header */
   byte *buf;    // the actual data
   } part_info;


typedef struct chunk_info
   {
   int start;
   int size;
   int chunkid;   // all chunks related to a particular page have the same chunkid
   int flags;
   int textflag;
   int titletype;
   int type;
   bool used;
   cpoint image_size;    // image size in pixels
   cpoint preview_size;  // preview size in pixels
   cpoint dpi;           // dots per inch
   int bits;      // bits per pixel
   int channels;  // number of channels
   cpoint tile_size;  // size of this tile
   cpoint tile_extent;  // number of tiles across and down
   int tile_count;      // total number of tiles
   int tile_line_bytes; // number of bytes in a tile's line

   // line_bytes is the number of bytes in an image line
   int line_bytes;      // total number of bytes in a line
   tile_info *tile;     // info about tiles
   int image_start;  /* offset from start+0x20 to preview image */
   int code;         // tile code
//   int part_count;
//    part_info *part;
   QVector<part_info> parts;
   int after_part;  /* file pointer after part directory */
   byte *image;   /* binary image data */
   int image_bytes;  // number of bytes in image
   byte *preview;  // preview image
   int preview_bytes;  // number of bytes in preview data
   byte *buf;       // buffer which holds the chunk data
   bool loaded;   //!< true if chunk exists in memory
   bool saved;    //!< true if chunk has been save to file
   } chunk_info;


typedef struct page_info
   {
   int chunkid;
   int roswell;

   int have_roswell; // true if the following fields are valid
   int image;
   int noti1, noti2, title, text;
   int ocr;             //!< Paperman's OCR chunk, with the page's words
   int props;           //!< Paperman's chunk of the page's properties
   QDateTime timestamp;

   QString titlestr;     //!< page title
   bool title_loaded;    //!< true if page title string has been loaded
   bool title_saved;     //!< false if page title has been updated since loading
   } page_info;



class Filemax : public File
   {
   Q_OBJECT
   friend class TestFile;

public:
   Filemax (const QString &dir, const QString &filename, Desk *desk);
   ~Filemax ();

   /*********** functions which the base class should implement **********/

   // load / save / create

   err_info *load (void) override;  // was desk->ensureMax

   err_info *reload (void) override;

   err_info *create (void) override;

   err_info *flush (void) override;

   err_info *remove (void) override;


   // accessing and changing metadata

   int pagecount (void) override;

   err_info *getPageTitle (int pagenum, QString &title) override;

   err_info *getAnnot (e_annot type, QString &text) override;

   err_info *putAnnot (QHash<int, QString> &updates) override;

   err_info *putEnvelope (QStringList &env) override;

   err_info *getPageText (int pagenum, QString &str) override;
   err_info *getPageOcr (int pagenum, OcrPage &page) override;
   err_info *putPageOcr (int pagenum, const OcrPage &page) override;
   err_info *getPageProps (int pagenum,
                           QMap<QString, QString> &props) override;
   err_info *putPageProps (int pagenum,
                           const QMap<QString, QString> &props) override;
   err_info *getStackProps (QMap<QString, QString> &props) override;
   err_info *putStackProps (const QMap<QString, QString> &props) override;
   err_info *findCover (int &pagenum, QString &text) override;
   err_info *getPageTime (int pagenum, QDateTime &when) override;
   err_info *putPageTimes (const QMap<int, QDateTime> &times) override;

   int getSize (void) override;

   err_info *renamePage (int pagenum, QString &name) override;

   err_info *transformPage (int pagenum, e_transform op) override;
   err_info *cropPage (int pagenum, const QRectF &area,
                       QByteArray &undo) override;
   err_info *uncropPage (int pagenum, const QByteArray &undo) override;
   err_info *recropPage (int pagenum, const QRectF &area,
                         QByteArray &undo) override;
   err_info *getPageCrop (int pagenum, QRect &rect) override;
   err_info *getWholeImage (int pagenum, QImage &image, QSize &Size,
                            QSize &trueSize, int &bpp) override;

   /** get the resolution a page was scanned at, in dots per inch, across
       and down; a page from before this was recorded says 300 */
   err_info *getDpi (int pagenum, QSize &dpi) override;

   /** get a page kept as a JPEG, as a grey or colour page from a scanner
       which sends JPEG is, as that JPEG file */
   err_info *getPageJpeg (int pagenum, QByteArray &jpeg) override;

   err_info *getImageInfo (int pagenum, QSize &size,
         QSize &true_size, int &bpp, int &image_size, int &compressed_size,
         QDateTime &timestamp) override;

   err_info *getPreviewInfo (int pagenum, QSize &Size, int &bpp) override;



   // image related
   QPixmap pixmap (bool recalc = false) override;

   err_info *getPreviewPixmap (int pagenum, QPixmap &pixmap,
                               bool blank) override;

   /** Decode the preview embedded in the file for a page, as a QImage.
    *  This is what getPreviewPixmap() is built on; it exists separately
    *  because QPixmap needs a GUI application, and the server has only
    *  a QCoreApplication.  Reading the preview avoids decoding the
    *  full-resolution page just to make a thumbnail.
    *
    *  \param pagenum   page number within the stack
    *  \param out       returns the preview image
    *  \param blank     true to show the image as 'blank'
    *  \returns error, or NULL if none */
   err_info *getPreviewImage (int pagenum, QImage &out, bool blank);

   /** Read this stack as a directory of pages rather than one file.

       A remote stack is fetched a page at a time: @p dir holds an
       info.json describing every page (as the server's /info route
       returns it) and a page-N.max, itself a one-page max file, for
       each page that has arrived.  The stack knows its page count,
       sizes, titles and annotations from info.json alone, so it can be
       laid out before any page is fetched; a page's pixels come from
       its own file, and asking for one that has not arrived yet fails
       with ERR_file_not_loaded_yet1 so the caller can fetch it.

       Nothing here writes: changes go to the server and the affected
       page file is refetched.  Call before load(). */
   void setPageDir (const QString &dir);

   /** True if the stack reads its pages from a directory */
   bool isSparse (void) const { return !_pageDir.isEmpty (); }

   /** True if the file for @p pagenum has arrived */
   bool hasPage (int pagenum) const;

   /** Forget any parsed state for @p pagenum so its file is read
       afresh, e.g. after it has been fetched or refetched */
   void pageArrived (int pagenum);

   /** Name of the file holding one page in a page directory */
   static QString pageFileName (int pagenum);

   err_info *getImage (int pagenum, bool do_scale,
       QImage &image, QSize &Size, QSize &trueSize, int &bpp,
       bool blank) override;


   // operations on files
   err_info *addPage (const Filepage *mp, bool flush) override;

   /** add a page kept as the given JPEG, as a scanner which sends JPEG
       gives it, titled by its number */
   err_info *addPageJpeg (const QByteArray &jpegData, int width, int height,
                          bool colour, const QSize &dpi) override;

   // a page given as a JPEG is kept so, though others are not made one
   bool keepsJpeg () override { return true; }

   err_info *removePages (QBitArray &pages,
         QByteArray &del_info, int &count) override;

   err_info *restorePages (QBitArray &pages,
      QByteArray &del_info, int count) override;

   virtual err_info *reorderPages (const QVector<int> &order) override;

   err_info *unstackPages (int pagenum, int pagecount, bool remove,
       File *dest) override;

   err_info *stackStack (File *src) override;

   err_info *duplicate (File *&fnew, File::e_type type, const QString &uniq,
      int odd_even, Operation &op, bool &supported) override;


   /** rebuild missing greyscale previews in the file */
   err_info *rebuildPreviews ();

   /** rebuild a stub greyscale preview for a single page, if needed */
   err_info *rebuildPagePreview (int pagenum);

   /*********** end of functions which the base class should implement ******/

public:
   static void chunk_init (chunk_info &chunk);

   static void part_resize (QVector<part_info> &parts, int count);

   static void part_init (part_info &part);

   static void page_init (page_info &page);
   static void page_resize (QVector<page_info> &pages, int count);

   static void chunk_resize (QVector<chunk_info> &chunks, int count);

private:
   void debug_page (page_info *page);

   void debug_pages (void);

   /** check if any error has been recorded against the max file. If so, clear
   it and return it */
   err_info *max_checkerr (void);

   /** read a 32-bit signed word from the max file at the given position

      \param max      the max file to read from
      \param pos      the position to read
      \param *wordp   returns the word read

      \returns err_info containing erro or NULL if ok */
   err_info *getworde (int pos, int *wordp);

   /** read a 32-bit word from a max file at a given position

      If an error occurs, this is recorded in the max structure, and this
      read and all subsquent ones will return -1, until max_checkerr()
      is called to clear the error.

      \param max      the max file to read from
      \param pos      the position to read

      \returns the word read, or -1 on error */
   int getword (int pos);

   /** read a 16-bit unsigned halfword from the max file at the given position

      \param max      the max file to read from
      \param pos      the position to read
      \param *wordp   returns the word read

      \returns err_info containing errno or NULL if ok */
   err_info *gethwe (int pos, int *valuep);

   /** read a 16-bit unsigned halfword from a max file at a given position

      If an error occurs, this is recorded in the max structure, and this
      read and all subsquent ones will return -1, until max_checkerr()
      is called to clear the error.

      \param max      the max file to read from
      \param pos      the position to read

      \returns the halfword read, or -1 on error */
   int gethw (int pos);

   err_info *getbytee (int pos, int *bytep);

   err_info *merr_make (const char *func_name, int errnum, ...);

   /** read data into the cache and return a pointer to it. This data will
   survive until the next max_cache_data() call */
   err_info *max_cache_data (cache_info &cache, int pos,
         int size, int min, byte **datap);

   /** checks the cache for the required data (a single word) and returns it if
   available. If not, it loads the cache with the next 4k of data starting at
   that position, and returns the required data */
   byte *max_check_scache (int pos);

   /* read data into the given buffer */
   err_info *max_read_data (int pos, byte *buf, int size);

   /* write data to a max file:

      \param max    the max file
      \param pos    file position to write to
      \param data   data to write
      \param size   number of bytes to write */
   err_info *max_write_data (int pos, byte *data, int size);

   void max_clear_cache (cache_info &cache, int pos = 0, int size = -1);

   /** read a header for an image 'part' - images consist of a number of parts
   each containing different types of data. This function reads the position
   and size of a particular part

      \param max     max file being processed
      \param part    place to put returned information
      \param pos     position of part header info in file

      \returns err_info error, or NULL if ok */
   err_info *read_part (part_info &part, int pos);

   unsigned getbits (struct decode_info &decode, int count);

   int update_table (struct decode_info &decode, byte *inptr, int width,
                         short *table);

   // decode an uncompressed line
   void do_uncomp (struct decode_info &decode, int bits_used);

   err_info *decomp (struct decode_info &decode, byte *inptr, int bits_used, int width,
                   short *table_prev, short *table, int *bits_usedp);

   /* takes a table of (start, end) positions and sets pixels in the line between each pair of positions */
   void output (short *table, byte *destptr, int width);

   err_info *do_compressed (struct decode_info &decode);

   void free_tables (struct decode_info &decode);

   void setup_huffman_13 (unsigned *src, unsigned *src2, unsigned *tab);

   void setup_huffman_7 (unsigned *in, unsigned *out);

   err_info *setup_tables (struct decode_info &decode);

   void do_single (struct decode_info &decode);

   err_info *decode_compressed_tile (struct decode_info &decode, int size);

   err_info *decode_tileinfo (chunk_info &chunk);

   err_info *decode_tile (chunk_info &chunk,
            struct decode_info &decode, int code, int pos, int size, byte *ptr,
            cpoint &tile_size);

   err_info *decode_tiledata (chunk_info &chunk,
                     decode_info &decode, byte *&imagep, QSize *image_size);

   err_info *decode_preview (chunk_info &chunk, int flip,
            byte **previewp);

   /** decode an image from a chunk into the given byte buffer. If image_size is
       not NULL then it specifies the image size of the destination buffer, which
       may be smaller in the x dimension only */
   err_info *decode_image (chunk_info &chunk, byte *&imagep, QSize *image_size);

   err_info *decode_init (decode_info &decode, chunk_info &chunk,
                        byte *data, byte *image, int stride, cpoint &tile_size);

   const char *check_chunk (int start);

   err_info *alloc_part (chunk_info &chunk);

   void chunk_free (chunk_info &chunk);

   err_info *read_chunk_buf (chunk_info &chunk);

   void write_bermuda (byte *buf);

   /** read the header of the chunk at the given file position. This does not
   read all the chunk's data, but just the header information, and information
   about the parts inside, if any

      \param chunk   chunk to read from
      \param pos     start position to read from

      \returns error (NULL for ok) */
   err_info *read_chunk (chunk_info &chunk, int pos);

   err_info *chunk_ensure (chunk_info &chunk);

   /** find a chunk at the given position. If tempp, then it may be loaded temporarily
   in which case *tempp will be set to true on exit


      chunkp   set to point to the chunk, or NULL If not found */
   err_info *chunk_find (int pos, chunk_info *&chunkp, bool *tempp);

   void max_set_debug (struct debug_info *debug);

   void max_set_debug_compf (struct debug_info *debug, FILE *compf);

   err_info *update_titlestr (page_info *page, const QString &title);

   err_info *ensure_all_chunks (void);

   err_info *page_read_roswell (page_info &page);

   /** read a page's record (roswell) if it has not been read yet: the
       records are read as they are needed, not all when the file is opened

      \param page  the page
      \returns error, or NULL if OK */
   err_info *ensure_roswell (page_info &page);

   /** write the file's page table with the pages in a new order, changing
       nothing else in the file

      \param pages  the pages, in their new order
      \returns error, or NULL if OK */
   err_info *write_page_order (const QVector<page_info> &pages);

   /** true if every chunk is in the file, so that one can be read from
       there: a page being scanned may so far be only in memory */
   bool allChunksSaved (void) const;

   err_info *setup_max (void);

   char *max_get_shell_filename (void);

   // Open the max file
   err_info *max_openf();

   void max_free (void);

   /** find the chunk assocated with a page image and return it. If it has not
   been loaded from the file yet, and tempp is non-NULL, then temporarily
   load it, without loading all other chunks. This is an optimisation to
   allow previews to be loaded quickly

      \param pagenum     pagenum to find
      \param chunkp      returns chunk
      \param tempp       on entry, non-NULL to allow temporary loading, or
                        NULL to force full loading of max file
                        on exit, value indicates whether chunk is
                        temporary, and thus should be freed (with free-chunk())
                        when it is finished with. Only value if err returns NULL

      \param err   returns err_info, or NULL if no error */
   err_info *find_page_chunk (int pagenum,
               chunk_info *&chunkp, bool *tempp, page_info **pagep);

   err_info *find_page (int pagenum, page_info* &page);

   err_info *max_get_text (int pagenum, char **textp);

   err_info *load_annot (void);

   //! load the envelope data
   err_info *load_envelope (void);

   err_info *max_get_annot (int type, char **strp);

   err_info *max_put_annot (char *str_list []);

   err_info *max_get_preview (int pagenum, char **titlestr,
            cpoint *size, int *bpp, byte **previewp);

   err_info *max_get_preview_info (int pagenum, char **titlestr,
            cpoint *size, int *bpp);

   err_info *max_get_image (int pagenum, cpoint *size, cpoint *true_size,
                        int *bpp, byte **imagep, int *image_size);

   err_info *max_free_image (int pagenum);

   bool max_get_preview_maxsize (cpoint *size);

   //! Ensure that the file is open
   err_info *ensure_open();

   //! Ensure that the file is closed
   void ensure_closed();

   /** Holds the file open for as long as it is in scope

       Every ensure_open() must be matched by an ensure_closed() or the
       file is never closed, and on Windows nothing can then delete or
       rename it. The CALL() macro returns as soon as anything fails, so
       a function that closes at its end only gives the count back on the
       paths it thinks about; this gives it back on all of them */
   class Open
      {
   public:
      Open (Filemax *max);
      ~Open ();

      //! the error from opening the file, or NULL
      err_info *err (void) const { return _err; }

   private:
      Filemax *_max;
      err_info *_err;
      };

   err_info *max_open_file();

   err_info *dodump (FILE *f, byte *ptr, int start, int count);

   err_info *dump (FILE *f, int start, int count);

   err_info *dumpc (FILE *f, int start);

   err_info *dump_block (FILE *f, const char *name, int pos);

   void chunk_dump (int num, chunk_info &chunk);
   void chunks_dump (void);

   err_info *show_file (FILE *f);

   /** replace a page

      \param max     max file containing page
      \param page    page to replace
      \param mp      new maxpage to replace it with */
   err_info *max_replace_page (page_info &page, Filemaxpage &mp);

   /** read the resolution a page is recorded at

      \param pagenum  page to look at
      \param dpi      returns dots per inch across and down
      \returns error, or NULL if ok */
   err_info *page_dpi (int pagenum, QPoint &dpi);

   /** read a page's image as the file keeps it, without its crop

      The arguments are as for getImage() */
   err_info *whole_image (int pagenum, QImage &image, QSize &Size,
                          QSize &trueSize, int &bpp, bool blank);

   /** read the details of a page's image as the file keeps it, without
       its crop

      The arguments are as for getImageInfo() */
   err_info *image_info (int pagenum, QSize &size, QSize &true_size,
                         int &bpp, int &image_size, int &compressed_size,
                         QDateTime &timestamp);

   /** read all of a page's properties, its crop too

      \param pagenum  the page
      \param props    returns the properties
      \returns error, or NULL if ok */
   err_info *read_page_props (int pagenum, QMap<QString, QString> &props);

   /** keep a page's properties, in place of all it has, its crop too

      \param pagenum  the page
      \param props    the properties, or an empty map to remove them
      \returns error, or NULL if ok */
   err_info *write_page_props (int pagenum,
                               const QMap<QString, QString> &props);

   /** read a page's crop, from its properties

      \param pagenum  the page
      \param crop     returns the crop, or no crop if it has none
      \returns error, or NULL if ok */
   err_info *page_crop (int pagenum, Pagecrop &crop);

   /** change a page's crop, keeping its other properties

      \param pagenum  the page
      \param crop     the new crop, or no crop to remove it
      \returns error, or NULL if ok */
   err_info *set_crop (int pagenum, const Pagecrop &crop);

   /** read the JPEG file which a page's image chunk holds as its only
       tile, as getPageJpeg() gives it

      \param chunk  the page's image chunk, with the file open
      \param jpeg   returns the JPEG file's bytes
      \returns error, or NULL if ok */
   err_info *chunk_jpeg (chunk_info &chunk, QByteArray &jpeg);

   /** replace the image of a page, keeping its details

      \param info     the page
      \param pagenum  its number
      \param image    the new image
      \param dpi      the resolution to record for it
      \returns error, or NULL if ok */
   err_info *store_image (page_info &info, int pagenum, const QImage &image,
                          const QPoint &dpi);

   /** compress a page image and store the info in mp->chunk

      \param mp   holds information about width, height, etc.
      \param buf  image buffer to compress
      \param size size of image buffer */
   err_info *max_compress_page (Filepage *mp, byte *buf, int size);

   err_info *max_update_page_image (int pagenum, int width, int height,
                 int depth, int stride, byte *buf, int size);

   void write_max_header (void);

   /** converts the information in the various chunk->... variables into
      a buffer of chunk data in chunk->buf. What is actually written there
      depends on the type of the chunk


      \param chunk    chunk to build
      \param force    true to build the buf even if it already exists
                      otherwise we will just update a few flags */
   err_info *build_chunk (chunk_info &chunk, bool force = false);

   err_info *remove_chunk (chunk_info &chunk);

   err_info *remove_chunknum (int pos);

   err_info *restore_chunknum (int pos);

   err_info *alloc_chunk (int chunk_size,
            chunk_info **chunkp);

   /* insert a new chunk into a max file. If posp, then *posp should contain
   the current position of the chunk, or 0 if it doesn't current exist in
   the max file. It will then return the position allocated to the new chunk.
   It may need to move if the new size is larger than the old.

   new_chunk->size must be set up correctly
   new_chunk->start will be set up by this function

      \param max        max file to add chunk to
      \param new_chunk  new chunk to add
      \param posp       pointer to old chunk position / returns new position

      \returns NULL if ok, else err_info * */
   err_info *insert_chunk (chunk_info &new_chunk, int *posp);

   err_info *create_bermuda (void);

   err_info *create_annot (void);

   err_info *create_envelope (void);

   /** create or replace the chunk which holds the stack's properties

      \param data  the properties, as they are kept */
   err_info *create_stack_props (const QByteArray &data);

   err_info *create_roswell (page_info &page);

   err_info *create_title (page_info &page);

   //! create or update a page's OCR chunk, holding what was read from it
   err_info *create_ocr (page_info &page, const QByteArray &data);

   //! create or update a page's properties chunk, holding them as text
   err_info *create_props (page_info &page, const QByteArray &data);

   /** read the data of a chunk which starts with its size, as the OCR
       and properties chunks do

      \param pos   the chunk's position in the file
      \param type  the chunk's expected type (CT_...)
      \param data  returns the data
      \returns error, or NULL if ok */
   err_info *read_sized_chunk (int pos, int type, QByteArray &data);

   err_info *page_add (int chunkid, const QString &titlestr,
            page_info *&pagep);

   err_info *write_max (FILE *f);

   /** write a set of pages to a given filename

      Note that this will destroy maxpage in the process, so the call does
         not need to free it

      \param fname filename to write to
      \param maxpage info on each page
      \param count number of pages */
   err_info *max_write (const char *fname, Filepage *maxpage, int count);

   err_info *merge_chunk (Filemax *src, int chunk_pos, int *new_pos);

   err_info *flush_chunks (void);

   err_info *flush_pages (void);

   err_info *ensure_titlestr (int pagenum, page_info &page);

   err_info *merge_chunks (Filemax *src,
            page_info &dstpage, page_info &srcpage);

   err_info *max_rename_page (int pagenum, char *newname);

   err_info *free_page (page_info &page);

   err_info *restore_page (page_info &page);

   err_info *remove_page (page_info *page);

   err_info *remove_pages (int pagenum, int count);

   err_info *remove_page_list (int count, const int *del, void *in_del_info);

   err_info *restore_page_list (int count, const int *del, const void *in_del_info);

   err_info *max_setup_page (page_info &page, const Filemaxpage &maxpage);

   err_info *max_add_page (const Filemaxpage *maxpage, bool do_flush);

   err_info *chunk_unload (int pos);

   err_info *max_unload (int pagenum);

private:
//    char *_fname;                                               /* file name */
   FILE *_fin;     // the open file

   /** What info.json says about one page of a sparse stack */
   struct SparsePage
      {
      QSize size;
      QSize trueSize;      //!< as getImageInfo() reports it: tile-padded
      QSize previewSize;
      int bpp = 0;
      int imageBytes = 0;
      int compressed = -1;
      QDateTime timestamp;
      QString text;
      bool hasText = false;
      };

   /** Build the page list of a sparse stack from info.json */
   err_info *loadSparse (void);

   /** Pathname of the file holding @p pagenum */
   QString pageFile (int pagenum) const;

   /** The one-page stack holding @p pagenum, opened on first use.
       Fails with ERR_file_not_loaded_yet1 if its file is not here. */
   err_info *child (int pagenum, Filemax *&max);

   void dropChildren (void);

   QString _pageDir;                  //!< set for a sparse stack
   QVector<SparsePage> _sparse;       //!< per-page facts from info.json
   QHash<int, Filemax *> _children;   //!< opened page files, by page
   QMap<int, QString> _sparseAnnot;   //!< annotations, keyed by e_annot
   int _open_count;  // ensure_open() calls not yet matched by ensure_closed()
   /** serialises use of _fin and the caches: the render thread reads pages
       while the GUI thread reads or writes others of the same stack */
   QRecursiveMutex _file_mutex;
//   byte *data;                                              /* file data */

   int _version;         // version number
   // the main cache
   cache_info _cache;    // main cache, for large reads
   cache_info _scache;   // small cache, for byte/halfword/word reads

   // the 4k cache (for word, halfword and byte reads
//    byte *_cache_4k;
//   int _cache_4k_pos;       //!< file position of data in cache

//    int _size;                                                  /* file size */
   int _chunk0_start;
   QVector <chunk_info> _chunks;
//   int _page_count;
//   int _page_alloced;
//   int chunk_count;     // number of chunks
//   int chunk_alloced;   // number of chunks actually allocated (space)
//   int start_pagenum;
   int _signature; // file signature
   int _bermuda, _tunguska, _annot, _trail;
   int _envelope;
   int _stack_props;    //!< position of the stack's properties chunk, or 0
   int _b0, _b4;
   QVector <page_info> _pages;
//   int _type;   // type of file (FILET_...)
   QByteArray _hdr;
//    byte *_hdr;
//    int _hdr_size;
   int _chunkid_next;   // the next chunkid value to allocate in the file
   bool _hdr_updated;   //!< the header has been updated since last saved
   struct debug_info *_debug;  // debug info
   bool _version_a;  //!< true if this is an old version A file

   /* the first read which failed since max_checkerr() was last called: the
      ones after it are not tried. This is apart from err(), which is for
      the user to see: an error left there must not stop the file being
      read */
   err_info *_read_err = nullptr;
   bool _all_chunks_loaded;  //!< true if all chunk data has been loaded

   /* cache of a page image just produced by transformPage(), so the
      display refresh that follows can reuse it instead of decoding the
      page from the file again.  Invalidated by flush(), so any other
      write to the file clears it */
   QImage _xform_image;     //!< the cached decoded image (null if none)
   int _xform_page;         //!< page it is for, or -1 if none
   int _xform_bpp;          //!< stored bits per pixel of the cached page
   };


// 8bpp preview encode/decode (nibble-based format)
int decode_8bpp_preview (byte *ptr, byte *end, byte *out, byte *out_end);
int encode_8bpp_preview (byte *raw, int size, byte *out);


class Filemaxpage : public Filepage
   {
public:
   Filemaxpage (void);
   ~Filemaxpage (void);

   /** compress the page */
   err_info *compress (void);

public:
   // debug stuff
   char *_maxdata;  //!< maxdata for this page
   struct chunk_info _chunk;   //!< the chunk data
   struct debug_info _debug;
   };
