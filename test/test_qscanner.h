#ifndef TEST_QSCANNER_H
#define TEST_QSCANNER_H

#include <QObject>

#include "suite.h"

class TestQscanner: public Suite
{
   Q_OBJECT
public:
   using Suite::Suite;

private slots:
   //! Opening a scanner succeeds and is queryable.
   void testOpen();

   //! The fake scanner's options are described as its back end has them
   void testOptionInfo();

   //! The device list, opening, closing and leaving SANE
   void testDeviceList();

   //! Setting options keeps them in range and says what has changed
   void testSetOption();

   //! Settings are set by name from text, and written out as elements
   void testSettingsByName();

   //! A login comes from the password file, or from asking the user
   void testLogin();
   void testOptionDialogLayout();
   void testAutoSize();
   void testAutoSizePanel();
   void testScanGuiTiming();

   //! reconnect() leaves the scanner in an open, usable state.
   void testReconnectKeepsOpen();

   //! After reconnect(), setting DPI through QScanner sticks.
   //! (This is what reapplyCurrentPreset() ultimately relies on.)
   void testReapplyDpiAfterReconnect();

   //! The option dialog shows a setting the scan panel changes
   void testDialogFollowsPanel();

   //! Setting the format picks the mode and asks for JPEG for grey and
   //! colour only, saying when JPEG is asked for but not on offer
   void testSetFormat();

   //! Settings changed during a scan reach the scanner once it is over
   void testHoldWhileScanning();

   //! After QScanner::reconnect(), a freshly built options window can be
   //! made against the new SANE handle (the mainwidget rebuild-on-reconnect
   //! contract).
   void testScanDialogRebuildAfterReconnect();

   //! An options window not rebuilt after reconnect does no harm, now that
   //! QScanner keeps its own settings across the reconnect
   void testStaleScanDialogAfterReconnect();

   //! reconnect() snapshots and restores scanner state so the user's
   //! settings (DPI, duplex, format, etc) survive the teardown.
   void testReconnectPreservesSettings();

   //! The pscan dialog controls (resolution, ADF, duplex, reset) drive
   //! the scanner settings.
   void testPscanControls();

   //! The panel copes with the scan dialog, and the preview it owns,
   //! going away, as when another scanner is chosen
   void testPscanDialogGone();

   //! The Alt-L paper-size toggle keeps the size sent to the scanner in
   //! step with the size shown in the combo, across repeated toggles.
   void testPscanPaperToggle();

   //! Test a sideways feed turns the paper size round for the scanner
   void testPscanPaperSideways();

   //! A scan with a sideways feed turns the page size back afterwards,
   //! so that what is saved with the device is still the page size
   void testSidewaysPageSizeRestored();

   //! A scan with a sideways feed leaves a window as wide as the scanner
   //! takes, such as Full size, the way round it is
   void testSidewaysFullWidthKept();

   //! A scan is the size the panel shows, whatever window the scanner
   //! was left holding
   void testPanelPageSizeApplied();

   //! The Straighten box follows what the scanner can do and is set to
   void testPscanDeskew();

   //! Scan is offered again while a scan waits for a misfeed to be cleared
   void testPscanResume();

   //! A scan without the window, with no scanner, does not wait on a dialog
   void testHeadlessNoScanner();

   //! The scan panel starts with colour at 200dpi on a first run only
   void testPscanFirstPreset();

   //! libsane is pointed at the SANE in a Mac package
   void testBundledSane();

   //! Auto is a mode of the scan panel, which presets keep
   void testPscanAutoMode();
   void testPscanPresetSettings();

   //! A sheet longer than US legal can be scanned while the scanner crops
   void testPscanLong();

   //! The long size is offered for a sheet fed sideways, unturned
   void testPscanLongSideways();

   void testPscanFullSize();

   //! Full size on a feeder is as long as the longest paper it takes
   void testPscanFullSizeLength();

   //! Full size is the same window whichever way the sheets are fed
   void testPscanFullSizeSideways();

   void testScanNoWidth();

   //! The size the user chose is called a maximum while the scanner crops
   void testPscanMaxSize();

   //! The paper sizes cover the scanner's reach, the user's own size and
   //! the usual sheets, each with a window in proportion to the sheet
   void testPaperSizes();

   //! Choosing a paper size sets the page and the window
   void testPaperSizeSelect();

   //! A scanner's settings are kept under a name, in place of the last,
   //! and come back by that name
   void testDeviceSettingsSave();

   //! A preset can keep and put back a setting the panel does not show
   void testPresetKeepsScannerSettings();

   //! The option window sets the scanner and shows what it can now set
   void testOptionsSet();

   //! The option window finds settings by name and description
   void testOptionsFind();

   //! The option window marks changed settings and puts them back
   void testOptionsRevert();

   //! The scanner chooses a setting it can choose itself
   void testScannerAuto();

   //! A setting the scanner can choose itself has a button to have it
   //! choose
   void testOptionsAuto();

   //! A change in the option window during a scan waits for its end
   void testOptionsWhileScanning();

   //! The option window says so if the scanner refuses a change
   void testOptionsRefused();
};

#endif // TEST_QSCANNER_H
