#ifndef TEST_FILE_H
#define TEST_FILE_H

#include <QObject>

#include "suite.h"

class TestFile: public Suite
{
   Q_OBJECT
public:
    using Suite::Suite;

private slots:
   //! typeFromName maps extensions (and unknown extensions) to e_type
   void testTypeFromName();

   //! a stack can have any characters in its name, and so can its folder
   void testAccentedNames();

   //! a page's details are read from its own chunk, not by walking them all
   void testImageInfoOneChunk();

   //! moving a .max's pages reads and writes only its page table
   void testReorderTouchesTable();

   //! a slow exiftool is waited for, rather than its answer lost
   void testSlowExiftool();

   //! a stack's pages can be put in a new order, which is kept in its file
   void testReorderPages();

   //! Removing pages from a PDF, and putting them back, as undo does
   void testPdfRemovePages();

   //! what reading a stack costs is counted with the stack's file
   void testStackIo();

   //! a folder's layout file is counted as it is read and written
   void testDeskIo();

   //! a stack's pages' records are read as they are needed, not all on
   //! opening it, and are right when they are
   void testLazyPageRecords();

   //! a scanned colour page is kept, greyed or made mono by its pixels
   void testAutoColour();

   //! Decode a page of a stack while pages are added to it
   void testAddWhileRendering();

   //! Check real scanned pages against what each should be stored as
   void testCorpus();

   //! A blank page is found whether it arrives raw or as the scanner's JPEG
   void testBlankJpeg();

   //! A page the scanner ended early is stored at the length which arrived
   void testShortJpegPage();

   //! A JPEG arriving in pieces decodes the same as one arriving whole
   void testJpegInChunks();

   //! A page longer than the scanner said still decodes
   void testJpegLongerThanExpected();

   //! A page which stops short of the height its JPEG promised is
   //! stored at the length which arrived
   void testJpegStopsShort();

   //! A page longer than the scanner said it would be does not run off
   //! the end of the lines waiting for it
   void testJpegTallerThanSaid();

   //! A page cut short by a jam is stored at the length which arrived
   void testRawPageCutShort();

   //! A sheet narrower than the window has the backing cut off its sides
   void testNarrowSheetCrop();

   //! A sheet which went through askew keeps its corners
   void testSkewedSheetCrop();

   //! A page the scanner straightened is cut from its black ground
   void testDeskewedSheetCrop();

   //! A list of pages to remove which does not match the stack is survivable
   void testRemovePagesMismatch();

   //! Test that pages fed sideways are turned upright as they are stored
   void testSideways();

   //! Test a sideways page is cut off at the edge of the sheet
   void testSidewaysCrop();

   //! typeName/typeExt round-trip and stay aligned with e_type
   void testTypeNameAndExt();

   //! envFromName/envToName round-trip; unknown name returns Env_count
   void testEnvNames();

   //! decodePageNumber/encodePageNumber round-trip for the _pN convention
   void testPageNumberCodec();

   //! A JPEG stack whose first pages are missing still opens
   void testJpegStackMissingPages();

   //! A stack converted to JPEG is named after the file of its first page
   void testJpegCopyName();

   //! Moving or copying a JPEG stack takes the file of each of its pages
   void testJpegStackFiles();

   //! A page of only a few lines, as a jam leaves behind, is stored
   void testTinyPageStored();

   //! extMatchesType compares the file's own type against the supplied ext
   void testExtMatchesType();

   //! not_impl returns a non-null err with a stable code
   void testNotImpl();

   //! createFile dispatches each e_type to the right subclass and sets
   //! basename/leaf/ext/pathname consistently
   void testCreateFileDispatch();

   //! Loading and pulling basic metadata from each real fixture
   void testFixtureMetadata();

   //! encodeFile/decodeFile round-trips position + sizes through a string
   void testEncodeDecode();

   //! getImage on Filemax/Filepdf/Filejpeg returns a populated image with
   //! plausible size and bpp; Fileother returns not_impl
   void testGetImage();

   //! getPreviewPixmap returns a non-null pixmap smaller than the full image
   void testGetPreviewPixmap();

   //! setThumbnail makes Fileother::pixmap return the injected image rather
   //! than the generic unknown placeholder
   void testFileotherSetThumbnail();

   //! Fileother stubs out every mutation with not_impl, and duplicate()
   //! signals 'not supported' without erroring
   void testFileotherMutationsNotImpl();

   //! supportsJpeg + the base addPageJpeg fallback reflect each type's
   //! actual capability: only Filepdf advertises JPEG support
   void testSupportsJpeg();

   //! stackItem rejects stacking files of different types before dispatching
   //! to the per-subclass stackStack
   void testStackItemTypeMismatch();

   //! getword/gethw return real file bytes even when the read straddles
   //! the end of a cache window
   void testCacheBoundaryReads();

   //! a rotated max page keeps its resolution
   void testTransformKeepsDpi();

   //! cropPage crops a max page and undo brings back all of it
   void testCropPageMax();

   //! a crop keeps the words read from the page, giving those on the
   //! part shown, and words read from the part shown fit the whole page
   void testCropPageText();

   //! a max page is kept whole when cropped, its crop a setting which is
   //! no property to copy, and undo takes it away
   void testCropKeepsPage();

   //! a cropped page turned shows the same part, turned
   void testCropTurn();

   //! a page cropped afresh shows the part of the whole page asked for,
   //! more than before or all of it, with its cover kept in place
   void testRecrop();

   //! a cropped page copied is cropped once, and one moved keeps its crop
   void testCropCopy();

   //! fitting a stack crops only the pages that need it, undoably
   void testCropPagesFit();

   //! a crop survives the file being closed and opened again
   void testCropPageReload();

   //! cropPage cuts a JPEG page down and undo restores the file exactly
   void testCropPageJpeg();

   //! cropPage sets a PDF page's crop box and the image follows it
   void testCropPagePdf();

   //! a PDF page whose scan does not fill it is cropped where the scan is
   void testCropPagePdfScan();

   //! a turned PDF page is cropped as it is shown
   void testCropPagePdfRotated();

   //! transformPage rotates and mirrors pages of each file type
   void testTransformPage();

   //! PDF pages render correctly after rotation, mono and colour
   void testPdfMonoRender();

   //! a black-and-white page in a PDF is read as it is, not drawn, and so
   //! comes back to a .max file as exactly the page it was
   void testPdfMonoKept();

   // a page which draws a form, not an image, is rendered
   void testPdfFormPageRender();

   //! a re-rendered transformed page matches the reference image
   //! transformed in memory
   void testTransformMatchesReference();

   //! transforming an empty stack reports an error and leaves the
   //! file intact
   void testTransformEmptyStack();

   //! a rotated page is cached for display and stays consistent with
   //! the file
   void testTransformImageCache();

   //! jpeg annotations round-trip through exiftool, including the
   //! multi-line ocr text
   void testJpegAnnotations();

   //! transformPage() on a jpeg rewrites the image on disk
   void testJpegTransform();

   //! removePages then restorePages round-trips the page count without
   //! crashing (restorePages must open the file before reading chunks)
   void testRemoveRestorePages();

   //! A stack read from a directory of one-page files answers sizes,
   //! titles and annotations from info.json, pixels from the page files
   //! that have arrived, and "not loaded yet" for the ones that have not
   void testSparseStack();

   //! The desk leaves out files whose names start with a dot
   void testDeskSkipsDotFiles();

   //! A page's text is its words, or else what the file itself has
   void testTextOfPage();

   //! Stacks are arranged by name, date or size
   void testArrangeBy();

   //! A server's stacks take their size and time from its listing
   void testArrangeListed();

   //! what OCR read from a page stays with it through each page operation
   void testMaxOcr();

   //! a page's properties stay with it through each page operation
   void testMaxProps();

   //! a page record with bytes of PaperPort's where the properties are
   //! linked, but no marker, reads as a page with no properties
   void testMaxPropsNoMarker();

   //! keys and values which would break a 'key=value' line are refused
   void testMaxPropsInvalid();

   //! looking for a page's text leaves the file closed, text or none
   void testMaxPageTextCloses();

   //! a stack's own properties stay with it whatever happens to its pages
   void testMaxStackProps();
   void testPdfStackProps();

   //! a page's cover box turns and mirrors with the page
   void testCoverTransform();

   //! cropping a page keeps what it keeps of the cover, or drops it,
   //! and undoing the crop puts back the cover there was
   void testCoverCrop();

   //! a cover which is the whole page, or not a cover, is left alone
   void testCoverLeftAlone();

   //! a stack's cover is the first page with one, read with little I/O
   void testFindCover();

   //! a stack's cover is kept in the .paperdesk while the stack is as it
   //! was, and looked for again once it changes
   void testCoverNote();

   //! a stack held a page at a time gives each page's words from that
   //! page's own file, and is never written to
   void testSparseOcr();

   //! writing to an older stack, which keeps no page dates, leaves each
   //! page showing the date it showed before, not 1970
   void testOldStackDates();

   //! a PDF made from a stack has its pages' words as searchable text
   void testPdfTextLayer();

   //! a page added to a PDF is the size of its image at its resolution
   void testPdfPageSize();

   //! a PDF which Paperman made keeps the words read from each page
   void testPdfPageOcr();

   //! a PDF keeps the stack's title, author, keywords and notes
   void testPdfInfo();

   //! a PDF keeps the titles of its pages
   void testPdfPageTitles();

   //! a PDF keeps the properties of its pages
   void testPdfPageProps();

   //! a PDF gives the resolution of each page's image
   void testPdfDpi();

   /** a .max made a PDF and back keeps what it holds besides its images:
       each page's words, title, time, properties and resolution, and the
       stack's title, author, keywords, notes and own properties */
   void testPdfRoundTrip();

   /** a .max page kept as a JPEG goes into a PDF as that same JPEG, grey
       or colour, rather than being encoded again */
   void testPdfJpegKept();

   //! an uncompressed tile at the corner of an image stays within it
   void testTileAtCorner();

   /** a stack need not have an OCR annotation, whatever is in its place,
       but one with any other annotation out of place is refused */
   void testAnnotSize();

   //! an error left on a stack does not stop it being read
   void testLoadAfterError();

private:
   //! Copy a file from test/files into destDir; returns full path
   QString copyFixture(const QString &name, const QString &destDir);
};

#endif // TEST_FILE_H
