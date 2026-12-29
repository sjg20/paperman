#ifndef TEST_FAKESCAN_H
#define TEST_FAKESCAN_H

#include <QImage>
#include <QObject>

#include "fakescan/fakescan.h"
#include "suite.h"

/** The tests' way in to the fake scanner in test/fakescan

    setup() points libsane at the fake scanner, so that it is the only
    scanner a test can find, and opens the back door into it. The rest do
    what a person at the scanner would: see fakescan/fakescan.h */
class Fakescan
{
public:
   /** Point libsane at the fake scanner and open the back door. This
       must come before anything calls sane_init()

       \returns true if the fake scanner is ready, false if it is not
                built here or a real scanner is being tested instead */
   static bool setup (void);

   /** \returns true if setup() found the fake scanner */
   static bool available (void);

   /** empty the hopper and put the scanner back as it started */
   static void reset (void);

   /** Put a sheet in the hopper, behind any already there

       \param front   picture of the front, or a null image for plain paper
       \param back    picture of the back, likewise
       \param dpi     resolution of the pictures, which with their size
                      says how big the sheet is
       \param skew    how far askew it goes through, in degrees clockwise
       \returns true if OK */
   static bool loadSheet (const QImage &front, const QImage &back = QImage (),
                          int dpi = 100, double skew = 0);

   /** \returns how many sheets are still in the hopper */
   static int sheetsLeft (void);

   /** set the colour scanned wherever the window reaches past the sheet */
   static void setBacking (QRgb rgb);

   /** Arrange for something to go wrong, see fakescan_add_fault()

       \param kind    what goes wrong
       \param sheet   which sheet fed, counting from 1
       \param line    how far into the side, or -1 at sane_start()
       \param arg     as the kind says
       \param side    0 for the front, 1 for the back */
   static void addFault (enum fakescan_fault_kind kind, int sheet,
                         int line = -1, int arg = 0, int side = 0);

   /** clear the paper path, as a person does after a jam */
   static void clear (void);

   /** set how long each side takes to scan, see fakescan_set_side_time() */
   static void setSideTime (int ms);

   /** press a button on the scanner, e.g. "scan" */
   static void press (const char *name);

   /** have the next few reads of a button fail, see
       fakescan_miss_buttons() */
   static void missButtons (int count);

   //! have it refuse to change any setting, see fakescan_refuse()
   static void refuse (bool refuse);

   /** \returns what the front end asked of the scanner, a call a line */
   static QStringList log (void);

   /** \returns how many times the front end made a call, see
                fakescan_count() */
   static int count (const char *call);

   /** Have the scanner stop answering a kind of call, see
       fakescan_stall()

       \param call    e.g. "start"
       \param ms      how long each one waits before it fails
       \param deaf    true if sane_cancel() does not end the wait */
   static void stall (const char *call, int ms, bool deaf = false);

   /** Have listing the scanners take a while, or find none, see
       fakescan_listing()

       \param ms      how long it takes
       \param listed  false to find no scanner */
   static void listing (int ms, bool listed = true);

   /** Turn the scanner off or on, see fakescan_power()

       \param on  false to turn it off */
   static void power (bool on);
};

class TestFakescan : public Suite
{
   Q_OBJECT
public:
   using Suite::Suite;

private slots:
   void init ();
   void cleanup ();

   //! The fake scanner is the one scanner libsane offers
   void testDevice ();

   //! A duplex scan sends front then back of each sheet, then runs dry
   void testDuplex ();

   //! A sheet narrower than the window has the backing either side
   void testSheetOnBacking ();

   //! Paperman scans a hopper of sheets into a stack, in order
   //! A scan with no name given takes the pattern chosen in the options
   void testScanNamePattern ();

   void testScanIntoStack ();

   //! a scan goes in the record of activity, with its pages under it
   void testScanRecorded ();

   //! scanning into a folder on a server leaves the stack there, sending
   //! little more than the stack itself
   void testScanIntoServer ();

   //! and a slow server does not hold up the scan
   void testScanIntoSlowServer ();
   void testPreviewSizeFromImage ();
   void testScanRecordsDpi_data ();
   void testScanRecordsDpi ();

   //! a scan to be kept as a PDF becomes one once it is done
   void testScanKeptAsPdf ();

   //! one with a blank page waits until the user has decided about it
   void testScanPdfWaitsForBlank ();
   void testKeysMoveFromScan ();
   void testKeysFollowPlaces ();
   void testScanNameTaken_data ();
   void testScanNameTaken ();
   void testReopenPscan ();

   //! A stack being scanned is shown without an error before its pages come
   void testScanShowsNoError ();

   //! While the scan panel is open, Ctrl+F and F4 choose its folder
   void testFindFolderKeys ();

   //! With ald the page ends at the foot of the sheet, length unknown
   void testAld ();

   //! A JPEG ended at the foot of the sheet still promises the window
   void testAldJpeg ();

   //! A straightened sheet is its own size, but its JPEG is bigger
   void testDeskewCrop ();

   //! A receipt scanned with ald is stored at its own size
   void testReceiptStored ();

   //! A sheet which went through askew is stored straightened
   void testStraightenedSheetStored ();

   //! A jam holds the scanner up until the paper path is cleared
   void testJam ();

   //! A frame can stop short or come to nothing
   void testShortFrames ();

   //! A button press waits to be seen, and the sensors say what happened
   void testButtons ();

   //! A busy scanner takes its time saying so, until it is cleared
   void testBusy ();

   //! A stalled call waits out its time, unless cancelled or cleared
   void testStall ();

   //! A call held up by the scanner can be seen, and interrupted
   void testInterrupt ();

   //! Leaving SANE gives up on a scanner which does not answer
   void testExitWithin ();

   //! Quitting part-way through a scan the scanner stops answering
   //! keeps the pages and does not wait for it
   void testQuitDuringStall_data ();
   void testQuitDuringStall ();

   //! Quitting once the scanner has stopped answering does not wait
   void testQuitAfterStall ();

   //! A scanner which stops answering is reported, and Cancel stops
   //! waiting for it
   void testCancelStall_data ();
   void testCancelStall ();

   //! After a jam, Scan in the panel carries the batch on
   void testResumeFromPanel ();

   //! After a jam, Scan on the scanner carries the batch on
   void testResumeFromScanner ();

   //! It still waits for Scan when the scanner misses a button check
   void testResumeAfterMissedButton ();

   //! A jam nobody clears ends the batch, keeping the pages before it
   void testJamNotCleared ();

   //! Pages the scanner cuts short are stored at their real length
   void testShortPagesStored ();

   //! A scanner which stays busy is given up on quickly
   void testBusyScanner ();

   //! A scanner which stops answering keeps the pages already scanned
   void testStopsAnswering ();
   void testButtonsLeftAloneOnceWedged ();
   void testButtonsWatchedAfterMiss ();
   void testOpenLastWithoutListing ();

   //! A scanner turned off and on again between scans is opened afresh
   void testTurnedOffAndOn ();

   /** A scanner which stays off is asked about until it is turned on, or
       the person gives up */
   void testTurnedOff ();
   void testTurnedOffGiveUp ();

   //! With no one to ask, a scanner which is off just stops the scan
   void testTurnedOffHeadless ();

   //! A scanner which is off when it is first wanted is asked about too
   void testOffAtStart ();

   /** A scanner which is there but not answering, as a misfeed leaves it,
       is not asked about: the person is told to clear it */
   void testStuckAtFirstSheet ();
   void testStuckAfterTimeout ();

   //! The scanner used last can be chosen at once, and opens with its
   //! settings once the search is over
   void testChooser ();

   //! The chooser says when it finds no scanner or one does not open
   void testChooserNone ();

   //! A spoilt JPEG is still stored
   void testCorruptJpegStored ();

   //! The feeder runs ahead, and stop-feed keeps what it has taken
   void testFeeder ();

   //! Stop part-way through a batch keeps every sheet the feeder took
   void testStopKeepsSheets ();

   //! A person can drive the scanner through a directory
   void testControlDir ();

   //! The pages of a stack are numbered after the first
   void testPageNames ();

   //! A page with a note in blue ink stays colour
   void testPenNoteKept ();

   //! A blank page scanned in colour is found blank
   void testBlankColourPage ();

   //! A colour page cut short reads back without a fuss
   void testShortColourPageRead ();

   //! A sheet which went through askew keeps its corners
   void testSkewedCornersKept ();

   //! A page in a window much longer than itself is stored whole
   void testLongWindow ();

   //! A scan does not ask the scanner for every option over and over
   void testOptionLookups ();

   //! The fake scanner can be offered beside the real ones
   void testOfferedBeside ();
};

#endif // TEST_FAKESCAN_H
