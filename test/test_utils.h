#ifndef TEST_UTILS_H
#define TEST_UTILS_H

#include <QObject>

#include "suite.h"

class QTemporaryDir;

class TreeItem;

class TestUtils: public Suite
{
   Q_OBJECT
public:
    using Suite::Suite;

private slots:
   //! Test that the user name is found without a controlling terminal
   //! what is read and written is counted, in all, by file and by action
   void testIoStats();

   //! a filename's extension starts at its last dot
   void testRemoveExtension();

   void testUserName();

   //! writing to something which has gone is an error, not the end of the run
   void testBrokenPipe();

   void testTimeStr();
   void testDetectYear();
   void testDetectMonth();
   void testDetectMatches();

   //! Only the folders holding the months in question are picked out
   void testYearFolders();

   //! A tree item's subdirectories are compared, leaving out its files
   void testSameDirs();

   //! Subdirectories are listed by the rules which a scan uses
   void testListDirs();

   void testScanDir();
   void testSyncTree();
   void testAdopt();
   void testFindItem();
   void testImageDepth();

   //! Test 8bpp preview encode/decode roundtrip
   void testPreview8bppRoundtrip();

   //! Decoding a page whose JPEG data stops short must not run off the end
   void testJpegDecodeShort();

   //! A colour page decoded to 32 bits has each pixel opaque
   void testJpegDecodeOpaque();

   //! Cutting the sides off a JPEG leaves the pixels it keeps untouched
   void testJpegCrop();

   //! Test preview encode/decode against the greyscale test image
   void testPreviewFromJpeg();

   //! jpeg_thumbnail() survives truncated and corrupt JPEG data
   void testJpegThumbnailCorrupt();

   //! md5_buffer() produces the RFC 1321 test-vector digests
   void testMd5();

   //! jpeg_thumbnail() scales a JPEG down through the epeg decoder
   void testJpegThumbnail();

   //! whitenBackground() cleans a dingy scan without losing the text
   void testImageAdjustWhiten();

   //! the main window's views and text boxes take the theme's colours
   void testWindowFollowsPalette();

   //! paperman can be light or dark whatever the desktop is, and switches
   //! at once
   void testAppearance();

   //! a box to tick can be seen when it is dark, before it is ticked
   void testDarkTicks();

   //! each icon draws, in the palette's text colour, or its own for status
   void testIcons();

   //! utilReplaceFile() puts a file in place of another, or where there
   //! is none, and leaves the original alone when it cannot
   void testReplaceFile();
private:
   // Create files in a temporary directory structure used for testing
   void createDirStructure(QTemporaryDir& tmp);

   // Create an empty file in a directory
   void touch(const QString& dirpath, QString fname);

   // Compare two trees recursively
   void compare_trees(TreeItem *node1, TreeItem *node2);
};

#endif // TEST_UTILS_H
