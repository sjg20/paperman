#ifndef TEST_OCRSEARCH_H
#define TEST_OCRSEARCH_H

#include <QObject>

#include "suite.h"

class TestOcrSearch: public Suite
{
   Q_OBJECT
public:
    using Suite::Suite;

private slots:
   //! A page is read at about its true resolution, and never for ever
   void testTesseractStuck();

   //! Test OCR indexing a file
   void testOcrIndexing();

   //! Test searching indexed OCR text
   void testOcrSearch();

   //! Test re-indexing existing OCR text
   void testReindexing();

   //! Test search with no results
   void testSearchNoResults();

   //! Test with realistic sample document text
   void testRealDocument();

   //! the words, lines and paragraphs read from tesseract's TSV output
   void testOcrPageFromTsv();

   //! a page's words are kept and read back, in any script
   void testOcrPageBytes();

   //! tesseract reads a page's words, with where each is
   void testOcrPageTesseract();

   //! the background reader reads each page not yet read, once
   void testReaderReadsPages();

   //! a PDF Paperman made is read and keeps its words; others are not
   void testReaderPdf();

   //! a page which moves while it is read has its words stored with it
   void testReaderPageMoves();

   //! a stack is still read when the desktop lets go of it
   void testReaderFileGone();

   //! the reader says when a stack is done, and how many pages it read
   void testReaderSaysStackRead();

   //! a stack asked for again while it is being read is not read twice
   void testReaderNoDoubleRead();

   //! one page can be given to the reader, and only it is read
   void testReaderOnePage();

   //! a stack is read by its path, through the desktop's File if any
   void testReaderByPath();

   //! a stack which is renamed or moved is read where it has gone
   void testReaderStackMoves();

   //! several pages are read at once
   void testReaderWorkers();

   //! stacks still to read are carried on with after a restart
   void testReaderRemembers();

   //! reading can be paused, and stacks dropped from it
   void testReaderPauseStop();

   //! each page's picture is got off this thread, safely
   void testReaderOffThread();

   //! what the user types is always a valid query, matching word starts
   void testMatchQuery();

   //! the index follows the stacks as their text changes and they go
   void testIndexSync();
   void testIndexFacts();

   //! an index kept away from the stacks can be searched while it is
   //! being written, and brought up to date a stack at a time
   void testIndexElsewhere();

   //! the server's index of a repository is built on a thread of its
   //! own, kept up to date as stacks change, and searched meanwhile
   void testRepoIndex();

   //! Only one of those with the same index open looks through the stacks
   void testRepoIndexShared();

   //! Words which do not all match are made the best of, with dates
   void testSearchPages();

   //! text in a stack's OCR annotation, where OCR used to put it, is
   //! found on the stack's first page
   void testIndexOcrAnnotation();

   //! a stack's title, author, keywords and notes are found, with its
   //! first page
   void testIndexDetails();

   //! an index built by an older version, which lacks text now found,
   //! is built again
   void testIndexVersion();

   //! the server's reader reads the unread pages of every stack in a
   //! repository but the hidden ones, and puts the words in each in one
   //! step, keeping the stack's permissions
   void testRepoReaderReads();

   //! what has been read, or found to have nothing on it, is not read
   //! again until it changes, even after a restart
   void testRepoReaderResumes();

   //! a stack which changes while it is being read is read again as it
   //! is now, and one which arrives is read at once
   void testRepoReaderChanges();
};

#endif // TEST_OCRSEARCH_H
