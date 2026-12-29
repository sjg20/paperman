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

#ifndef QSCANNER_H
#define QSCANNER_H

extern "C"
{
#include <sane/sane.h>
}

#include <QAtomicInt>
#include <QByteArray>
#include <QDomDocument>
#include <QElapsedTimer>
#include <QMap>
#include <QMultiHash>
#include <QMutex>
#include <QObject>
#include <QStringList>
#include <QVector>

#include <functional>

/** A scanner reached through SANE: finding and opening one, its options,
    the settings Paperman offers for it, and scanning */
class QScanner : public QObject
{
Q_OBJECT
public:
   enum format_t
   {
   mono, dither, grey, colour,
   other
   };

   //! useful buttons on the scanner
   enum button_t
   {
      BUT_scan, BUT_email, BUT_copy, BUT_pdf,
      BUT_count
   };


  //! starts SANE, which the scanner needs before it can find a device
  QScanner();

  //! closes the device if open, and leaves SANE
  ~QScanner();

  /** Point libsane at the back ends and configuration packed into the
      application bundle, when it is run from one: a Mac package carries
      its own SANE, whose install directory is not on the machine. The
      back ends are in Contents/PlugIns/sane and the configuration in
      Contents/Resources/sane.d.

      This must come before anything asks libsane for a scanner, since it
      reads both when it starts.

      \param exe_dir   directory holding the program, Contents/MacOS in a
                       bundle
      \returns true if the bundle has SANE and libsane now looks there */
  static bool useBundledSane(const QString &exe_dir);

  /** Point libsane at back ends and configuration of the program's own,
      as useBundledSane() does for a Mac bundle: a snap carries its own
      SANE too, since it cannot reach the machine's.

      \param backends  directory holding the back ends
      \param conf      directory holding dll.conf and the back ends'
                       configuration
      \param user      directory in which the user may put configuration
                       of their own, such as a network scanner's address,
                       to be taken before that in conf, or empty for none
      \returns true if both are there and libsane now looks there */
  static bool useSaneIn(const QString &backends, const QString &conf,
                        const QString &user = QString());
  /** gives SANE the login for a device which needs one, from the SANE
      password file if it has one for the device, else by asking the
      user. msAuthorizationCancelled is set if the user cancels

      \param resource  the device, followed by $MD5$ and a salt if the
                       back end takes the password as an MD5 hash
      \param username  set to the user name
      \param password  set to the password, or its hash */
  static void qis_authorization(SANE_String_Const resource,
                       SANE_Char username[SANE_MAX_USERNAME_LEN],
                       SANE_Char password[SANE_MAX_PASSWORD_LEN]);

  /** looks in the SANE password file, ~/.sane/pass, for a login for a
      device, ignoring the file if others can read or change it

      \param resource  the device, as qis_authorization() has it
      \param user      set to the user name, if found
      \param password  set to the password, if found
      \returns true if found */
  static bool passFileLogin(const QString &resource, QString *user,
                            QString *password);

  /** asks the user for the login for a device

      \param device    the device's name
      \param secure    true if the password is sent as a hash
      \param user      set to the user name given
      \param password  set to the password given
      \returns false if the user cancels, or there is no one to ask */
  static bool askLogin(const QString &device, bool secure, QString *user,
                       QString *password);

  /** asks SANE for the devices it can find, which deviceCount(), name()
      and the like then give

      \param local_only  true to leave out devices on the network
      \returns true if SANE gave a list, else false, with saneStatus()
               saying why */
  bool getDeviceList(bool local_only);
  //! true if an option can be set by the front end
  bool isOptionSettable(int num);
  /** the number of options the open device has, option 0 among them,
      or -1 if none is open */
  int optionCount();

  //! true if a device is open
  bool isOpen();

  /** chooses the device for openDevice() to open, taking its vendor,
      model and type from the device list if it is there */
  void setDeviceName(SANE_String_Const dev_name);

  /** opens the device chosen by setDeviceName(), and notes the settings
      it starts with, which defaults() gives

      \returns true if it is open, else false, with saneStatus() saying
               why */
  bool openDevice();

  /** Close the device handle and reopen it. Useful for recovering when
    * the scanner returns SANE_STATUS_IO_ERROR after going to sleep and
    * coming back, or after it is turned off and on again. The options
    * are given the values they had; if the scanner cannot be reopened,
    * they are kept for the next try, since it may only be turned off
    *
    * @returns true if the reopen succeeded
    */
  bool reconnect();
  //! the value of a string option, or a null string if it has none
  QString saneStringValue(int num);

  /** the value of a flag, whole number or fixed-point option, the first
      if it holds several, or INT_MIN if it has none */
  int saneWordValue(int num);

  /** all the values of a whole-number or fixed-point option which holds
      more than one, such as a gamma table, or none if it holds one */
  QVector<SANE_Word> saneWordArray(int num);

  //! the values an option may take, if it is limited to a list of words
  QVector<SANE_Word> saneWordList(int num);

  //! an option's type, SANE_TYPE_GROUP if there is no such option
  SANE_Value_Type getOptionType(int num);
  //! closes the device if open, and leaves SANE
  void exitScanner();

  //! the name of a device in the list, by number, or NULL if none
  SANE_String_Const name(int num);

  //! the vendor of a device in the list, by number, or NULL if none
  SANE_String_Const vendor(int num);

  //! the model of a device in the list, by number, or NULL if none
  SANE_String_Const model(int num);

  //! the type of a device in the list, by number, or NULL if none
  SANE_String_Const type(int num);

  //! the number of devices getDeviceList() found
  int deviceCount();

  /** starts SANE, if not started already, which loads the back ends

      \returns true if it is started, else false, with saneStatus()
               saying why */
  bool initScanner();

  //! true if SANE is started
  bool isInit();
  //! how an option's values are limited: by a range, a list or not at all
  SANE_Constraint_Type getConstraintType(int num);

  //! an option's name, such as "resolution", or NULL if there is none
  SANE_String_Const getOptionName(int num);

  //! true if an option applies with the other settings as they are
  bool isOptionActive(int num);

  //! an option's title, as the user sees it
  QString getOptionTitle(int num);

  //! how many groups the back end puts its options in
  int getGroupCount();

  /** the step between the values in an option's range, 0 if any value in
      the range will do, or INT_MIN if it has no range */
  SANE_Word getRangeQuant(int num);

  /** the least value an option may take, from its range or list, or
      INT_MIN if it has neither */
  SANE_Word getRangeMin(int num);

  /** the greatest value an option may take, from its range or list, or
      INT_MIN if it has neither */
  SANE_Word getRangeMax(int num);

  //! the unit of an option's value
  SANE_Unit getUnit(int num);

  //! the strings an option may take, if it is limited to a list of them
  QStringList getStringList(int num);

  //! the title of a group, counting from 1, or a null string if none
  QString getGroupTitle(int num);

  //! the settable option for the top of the scan area, or -1 if none
  int getTlyOption();

  //! the settable option for the left of the scan area, or -1 if none
  int getTlxOption();

  //! the settable option for the bottom of the scan area, or -1 if none
  int getBryOption();

  //! the settable option for the right of the scan area, or -1 if none
  int getBrxOption();
  /** sets an option, emitting signals for what the back end says has
      changed as a result, unless enableReloadSignal() holds them back. A
      whole-number or fixed-point value outside the option's range is
      brought within it

      \param num        the option
      \param v          the value, of the option's type, or NULL for a
                        button
      \param automatic  true to have the scanner choose the value itself,
                        in which case v is not used
      \returns the status from the back end */
  SANE_Status setOption(int num,void* v,bool automatic = false);

  /** cancels the scan, or the frame being read, as soon as the back end
      can */
  void cancel();

  /** reads the next lot of the image being scanned

      \param buf     where to put it
      \param maxlen  the most to read
      \param len     set to the number of bytes read
      \returns SANE_STATUS_EOF at the end of the frame */
  SANE_Status read(SANE_Byte* buf,SANE_Int maxlen,SANE_Int* len);

  //! starts scanning a frame, which read() then fetches
  SANE_Status start();
  //! an option's description, which may be a sentence or two
  QString getOptionDescription(int num);
  //! the size and format of the frame about to be scanned, or being scanned
  SANE_Status getParameters(SANE_Parameters* par);

  //! true to emit the signals setOption() gives, false to hold them back
  void enableReloadSignal(bool status);
  //! the size of an option's value in bytes, or -1 if there is none
  int optionValueSize(int num);
  /** the vertical resolution in dots per inch, which is the horizontal
      one if the back end has only one, or 0 if there is none */
  int yResolutionDpi();

  //! the horizontal resolution in dots per inch, or 0 if there is none
  int xResolutionDpi();
  //! closes the device if open, keeping SANE started
  void close();

  //! true if the last scan was cancelled
  bool cancelled();

  /** set options from a name/value map, as saved settings and --set do,
      after the scan if one is going

      \param omap            the options and their values
      \param allowTransport  also set transport options (see
                             isTransportOption()), as --set may; saved
                             settings may not */
  void setOptionsByName(QMap <QString,QString> omap,
                        bool allowTransport = false);

  /** the scanner's settings by name, as setOptionsByName() takes them:
      each active and settable option with a single value, apart from the
      transport options. Vectors, such as gamma tables, are left out */
  QMap<QString, QString> settings();

  /** the settings the scanner had when it was opened, before anything
      was put back, as settings() gives them */
  QMap<QString, QString> defaults() const { return mDefaults; }

  /** the options behind the settings the scan panel shows: the source,
      duplex, mode, resolution, auto-size, straightening, brightness,
      contrast and threshold, in that order, leaving out any the scanner
      does not have */
  QList<int> mainOptions();

  /** set a string option, after the scan if one is going */
  void setString (int opt, const QString &value);

  /** set an integer, fixed-point or boolean option, after the scan if
      one is going */
  void setWord (int opt, SANE_Word value);

  /** press a button option, after the scan if one is going */
  void pressButton (int opt);

  /** true if the scanner can choose an option's value itself, which
      SANE calls SANE_CAP_AUTOMATIC */
  bool automaticOption (int opt);

  /** have the scanner choose an option's value itself, after the scan
      if one is going. SANE cannot say afterwards whether an option was
      chosen this way, only what its value is */
  void setAuto (int opt);

  /** Is this option a transport knob, which QScanner sets for itself
      (the read chunk size) rather than a scan setting? Such options are
      not saved with a device's settings nor restored from them: a saved
      buffer-size of 4 KB once made every USB read a 4 KB round trip and
      a scan three times slower than the scanner */
  static bool isTransportOption (const QString &name)
     { return name == "buffer-size"; }
  //! the name of the chosen device
  QString name();

  //! the vendor of the chosen device
  QString vendor();

  //! the type of the chosen device, such as "sheetfed scanner"
  QString type();

  //! the model of the chosen device
  QString model();

  //! the status of the last call to SANE which failed
  SANE_Status saneStatus();
  /** adds the device's settings to an element of the settings file, as a
      'sane_option' element for each option which is active and settable,
      apart from the transport options. A vector, such as a gamma table,
      is written to a file of its own beside the settings file, which the
      element names, taking the settings' name from the element's
      'username'

      \param doc    the document to make the elements in
      \param domel  the element to add them to */
  void settingsDomElement(QDomDocument doc,QDomElement domel);
  //! the name under which the device's settings are kept: vendor and model
  QString deviceSettingsName();

  //! sets the type, for a device not in the list
  void setType(QString type);

  //! sets the model, for a device not in the list
  void setModel(QString model);

  //! sets the vendor, for a device not in the list
  void setVendor(QString vendor);

  //! true if the user cancelled the login for the device being opened
  static bool msAuthorizationCancelled;

  /** true if using the auto document feeder */
  bool useAdf (void);

  /** true if using duplex mode */
  bool duplex (void);

  /** format of scan */
  format_t format (void);

  /** set format of scan

      Lineart is called Binary by some back ends, which is tried when
      the scanner has no Lineart. Grey and colour pages can come
      compressed, as JPEG; signalWarning() says when that was asked for
      but the scanner cannot, and is emitted with an empty message
      otherwise, to clear an earlier one

      \param f                   the format
      \param select_compression  true to have grey and colour pages sent
                                 as JPEG */
  void setFormat (format_t f, bool select_compression = false);

  /** true if using JPEG compression */
  bool compression (void);

  /** returns 0 if no ADF, 1 if only ADF, -1 if both or unknown */
  int adfType(void);

  /** set adf */
  bool setAdf (bool adf);

  /** set duplex */
  bool setDuplex (bool duplex);

  /** set DPI */
  void setDpi (int dpi);

  /** set the 'exposure'. This is the threshold for monochrome scans */
  void setExposure (int exposure);

  /** set the brightness */
  void setBrightness (int value);

  /** set the contrast */
  void setContrast (int value);

  /** true if the scanner can find the length of each sheet itself */
  bool hasAutoSize (void);

  /** true if the scanner's auto-size finds the width as well as the
      length, so the paper size no longer decides where a page is cut */
  bool autoSizeTrimsWidth (void);

  //! the current state of the scanner's auto-size
  bool autoSize (void);

  /** turn the scanner's auto-size on or off

      \returns false if the scanner has none */
  bool setAutoSize (bool on);

  //! true if the scanner can straighten and crop a page itself
  bool hasDeskewCrop (void);

  //! the current state of the scanner's straighten-and-crop
  bool deskewCrop (void);

  /** ask the scanner to straighten and crop each page, or stop asking.
      It reads each page in full before passing it on, so the sheets go
      through more slowly

      \returns false if the scanner cannot */
  bool setDeskewCrop (bool on);

  /** get the 'exposure' */
  int getExposure (void);

  /** get the brightness */
  int getBrightness (void);

  /** get the contrast */
  int getContrast (void);

  /** get the range of contrast. Returns true on success

     \param minp    returns minimum value
     \param maxp    returns maximum value

     \returns true if option found and ranges returned are valid, else false */
  bool getRangeContrast (int *minp, int *maxp);

  /** get the range of brightness. Returns true on success

     \param minp    returns minimum value
     \param maxp    returns maximum value

     \returns true if option found and ranges returned are valid, else false */
  bool getRangeBrightness (int *minp, int *maxp);

  /** get the range of exposure. Returns true on success

     \param minp    returns minimum value
     \param maxp    returns maximum value

     \returns true if option found and ranges returned are valid, else false */
  bool getRangeExposure (int *minp, int *maxp);


  /** force reload of options when we know something has changed */
  void reloadOptions (void);

  /**
   * check the scanner buttons and return the value
   *
   * Return: buttoms mask on success, INT_MIN on failure
   */
  int checkButtons (void);

  /** How many checkButtons() failures in a row say that the scanner has
      stopped answering. One alone does not: a scanner can miss one for
      a moment after its cover is shut, while it settles, just when the
      user is about to press Scan on it */
  static constexpr int kButtonFailLimit = 3;

  /** returns true if we are currently scanning

     \returns true if scanning */
  bool isScanning (void);

  /** locate a particular option given its name

     \param settable   if true, then only settable parameters are returned */
  int findOption (const char *opt, bool settable = true);

  /** check if scanner has detected a double-feed condition

     \returns true if double-feed is detected, false otherwise */
  bool checkDoubleFeed (void);

  /** Ask the backend to stop the feeder but keep delivering the pages it
      has already scanned, so that a batch stopped early loses nothing.
      Only backends with a "stop-feed" button offer this (finet today).
      Must be called from the scanning thread, between pages.

     \returns true if the feeder is now stopped and the remaining pages
              will follow, false if the backend cannot do this */
  bool stopFeed (void);

  /** How many finished images the scanner is holding that have not been
      fetched yet, i.e. how far it is ahead of us. Only backends with a
      read-only "images-waiting" option know (finet today)

     \returns the count, or -1 if the backend cannot say */
  int imagesWaiting (void);

  /** Turn on the fast-transfer settings a backend may offer: buffering
      in the scanner ("buffermode"), so it scans ahead rather than
      stopping after every sheet, and JPEG delivery ("compression") in
      colour, which cuts a side from 25 MB to under 1 MB. The patched
      fujitsu backend has both; without them a USB fi-8950 runs at a
      third of its speed. Options a backend lacks are left alone */
  void useFastTransfer (const QStringList &except = QStringList ());

  /** Request the backend to use a smaller per-read chunk so the frontend
      sees the page progressively. No-op if the backend has no
      "buffer-size" option (only the patched fujitsu backend does today).
      Must be called before start(); silently clamped to the option's
      legal range. */
  void setBufferSize (int bytes);

  /** True if libsane provides sane_read_dup and the back end has not
      refused it, in which case readDup() will deliver front and back data
      progressively in a single call. */
  bool hasReadDup (void);

  /** Read both sides of a duplex scan in one call. Caller passes two
      output buffers of the same maxlen; *front_len / *back_len are filled
      with the bytes actually returned for each side. Returns SANE_STATUS_GOOD
      while either side may still produce data; SANE_STATUS_EOF when both
      sides are drained. Asserts hasReadDup(). A back end without the
      extension returns SANE_STATUS_UNSUPPORTED, after which hasReadDup()
      is false for this scanner. */
  SANE_Status readDup (SANE_Byte *front_buf, SANE_Byte *back_buf,
                       SANE_Int max_len,
                       SANE_Int *front_len, SANE_Int *back_len);

  /** Interrupt a sane_start() or sane_read() which another thread is
      waiting in, by calling sane_cancel() as SANE allows. Any other time
      that is an ordinary call, which must not be made while another is
      going on, so nothing is done. It is safe to call from any thread.

      A back end need not take any notice until the command it is waiting
      for has finished, so the call may still take as long as the
      scanner's timeout to return

      \returns true if a call was interrupted */
  bool interrupt (void);

  /** How long the call being made into the back end to start a frame,
      read it or cancel it has been going on, so that a scanner which has
      stopped answering can be noticed while the call waits. It is safe to
      call from any thread

      \param call   if not NULL, set to the name of the call, such as
                    "sane_start"
      \returns the time in milliseconds, or -1 if no such call is being
               made */
  qint64 callTime (QString *call = nullptr) const;

  /** Close the device and leave SANE, as the destructor does, but give
      up waiting after a while. A scanner which has stopped answering
      holds sane_close() up for as long as its timeout, since closing
      sends it a command, so the calls are made on a thread of their own.
      If they do not finish in time they are left to do so there, and
      callsLeft() counts them until they do. Either way this scanner is
      closed afterwards and may be deleted

      \param ms   how long to wait
      \returns true if SANE was left in time */
  bool exitWithin (int ms);

  /** \returns how many lots of calls into SANE are still going on after
               being left to finish on their own, by exitWithin() or by
               a scan which the scanner was not answering. Until they
               finish, the process must leave alone everything they use,
               the back end's library among it */
  static int callsLeft (void);

  /** Count calls into SANE as left to finish on their own, or as done

      \param change   1 as they are left, -1 once they finish */
  static void noteCallsLeft (int change);

private: // Private attributes

  /** notes a call into the back end for callTime() and interrupt() */
  class CallScope;

  /** an option's value, kept by reconnect() to give the new handle */
  struct SavedOption
     {
     QByteArray name;
     QByteArray value;
     SANE_Value_Type type;
     };

  /** what reconnect() kept from the handle it closed, until a new one
      is opened to give it to */
  QList<SavedOption> mReconnectSaved;

  /** see callTime(): the call being made, or NULL if none */
  const char *mCall = nullptr;
  /** true if interrupt() may cancel it */
  bool mCallInterruptible = false;
  /** time since it was made */
  QElapsedTimer mCallTimer;
  /** guards the three above, and is held while interrupt() cancels so
      that the call cannot end, and another begin, meanwhile */
  mutable QMutex mCallLock;

  /** see callsLeft() */
  static QAtomicInt msCallsLeft;

  /** locate option numbers for common options */
  void findOptions (void);

  /** option numbers for common options */
  int mOptionSource = -1;   // option number of 'source'
  int mOptionDuplex = -1;   // option number of 'duplex'
  int mOptionXRes = -1;     // option number of DPI x
  int mOptionYRes = -1;     // option number of DPI y
  int mOptionFormat = -1;   // option number of format
  int mOptionCompression = -1; // option number of compression (for JPEG)
  int mOptionThreshold = -1;
  int mOptionBrightness = -1;
  int mOptionContrast = -1;


  /** sane option numbers for the buttons */
  int mOptionButton [BUT_count];
  int mOptionFunction = -1;  // function number selector
  int mOptionDoubleFeed = -1; // double-feed hardware status (for Fujitsu)
  int mOptionBufferSize = -1; // backend chunk-size knob (patched fujitsu backend)

  //! true once sane_init() has worked, until sane_exit()
  bool mInitOk = false;

  //! the devices from sane_get_devices(), which SANE owns
  const SANE_Device** mpDeviceList = nullptr;

  //! false to hold back signalReloadOptions(), see enableReloadSignal()
  bool mEmitSignals = true;

  //! true while the device is open
  bool mOpenOk = false;

  //! the chosen device: its name and what the device list says of it
  QString mDeviceName;
  QString mDeviceVendor;
  QString mDeviceType;
  QString mDeviceModel;

  //! the open device's handle
  SANE_Handle mDeviceHandle = nullptr;

  //! the number of devices in mpDeviceList
  int mDeviceCnt = 0;

  /** the number of options, or -1 if not yet known. A device keeps the
      same number from when it is opened until it is closed */
  int mOptionNumber = -1;

   /** where each option name sits in the list, so that looking one up
       by name does not mean asking the scanner about every option it
       has. Built when first needed and thrown away when the option
       list changes */
   QMultiHash<QString, int> mOptionByName;
  //! see saneStatus()
  SANE_Status mSaneStatus = SANE_STATUS_GOOD;

  //! see cancelled()
  bool mCancelled = false;
  bool mNoReadDup = false; //!< the back end refused sane_read_dup()

  /** true if we are currently scanning. This inhibits updating the options */
  bool mScanning = false;

  //! the settings the scanner had when opened, from defaults()
  QMap<QString, QString> mDefaults;

private://methods
  //! a device in the list, by number, or NULL if there is none
  const SANE_Device *device (int num);

  /** the descriptor of an option, or NULL if the device is not open or
      has no such option */
  const SANE_Option_Descriptor *descriptor (int num);

  //! the options which start each group, in order
  QList<int> groupOptions ();

  //! the option with a name, settable or not, or -1 if none
  int optionNumberByName (const QString &name);

  /** sets an option from its value as text, as setOptionsByName() takes
      it: a number, a flag such as "yes" or "0", a string, or the name of
      the file holding a vector */
  void setOptionFromText (int opt, const QString &text);
  //! the settable option for the vertical resolution, or -1 if none
  int yResolutionOption();

  /** the settable option for the horizontal resolution, or for both, or
      -1 if none */
  int xResolutionOption();

  //! the value of a resolution option in dots per inch, 0 if inactive
  int resolutionDpi(int opt);

  // set a single option
  void set256 (int opt, int value);

  /** find an option of a given type, as a back end may use a name for
      something else than expected: some have a boolean 'duplex'

      \returns the option's number, or -1 if there is none of that type */
  int findOptionOfType (const char *name, SANE_Value_Type type);

  /** the option behind auto-size, or -1 if there is none

      The finet back end has an auto-size option, which crops the image
      to the paper. The fujitsu back end's nearest thing that costs
      nothing is ald, automatic lower-edge detection, where the scanner
      ends each image at the foot of the sheet instead of the window: the
      width stays the page-width setting. Its hwdeskewcrop would trim the
      width too, but makes the back end read every page in full before it
      can start the next, which loses the buffered feeding and halves the
      speed */
  int autoSizeOption (void);

  /** turn a boolean option on or off, after the scan if one is going

      \returns false if there is no such option */
  bool setBool (int opt, bool on);

  /** hold a change of setting until the scan is over, since a back end
      may not be told anything while it is scanning

      \param set   the change, to make once the scan is over
      \returns true if it was held, false if it can be made now */
  bool deferWhileScanning (std::function<void()> set);

  //! make the changes held during a scan, now that it is over
  void applyPending (void);

  //! changes held until the scan is over, in the order they were asked for
  QList<std::function<void()>> mPending;

  //! get a single option
  int get256 (int opt);

  /** get the range of an option. Returns true on success

     \param opt     option to check (-1 if none)
     \param minp    returns minimum value
     \param maxp    returns maximum value

     \returns true if option found and ranges returned are valid, else false */
  bool get_range (int opt, int *minp, int *maxp);

  SANE_Status do_sane_open (SANE_String_Const name, SANE_Handle *handle);

  SANE_Status do_sane_control_option (SANE_Handle handle, SANE_Int option,
                                        SANE_Action action, void *value,
                                        SANE_Int * info);

  const SANE_Option_Descriptor *do_sane_get_option_descriptor (SANE_Handle handle, SANE_Int option);

  SANE_Status do_sane_start (SANE_Handle handle);

  void do_sane_cancel (SANE_Handle handle);

  SANE_Status do_sane_set_io_mode (SANE_Handle handle, SANE_Bool nbio);

   SANE_Status do_sane_read (SANE_Handle handle, SANE_Byte* buf,SANE_Int maxlen,SANE_Int* len);

   SANE_Status do_sane_get_parameters (SANE_Handle handle, SANE_Parameters * params);//////

   void do_sane_close (SANE_Handle handle);

signals: // Signals
  //! the options may have changed, so anything showing them should look again
  void signalReloadOptions();

  //! the back end set an option to a value near the one asked for
  void signalInfoInexact(int);

  //! the size or format of the frame may have changed
  void signalReloadParams();

  /** signal that an option value has changed */
  void signalSetOption(int);

  /** the back end refused to set an option

      \param num     the option
      \param status  why, as a SANE_Status */
  void signalOptionRefused(int num, int status);

  /** signal that a scan is complete */
  void signalScanDone();

  /** something the user should know about the settings, such as JPEG
      being asked for but not on offer, or an empty message once there
      is nothing to say */
  void signalWarning(const QString &msg);

  /** the settings changed during a scan have now been given to the
      scanner */
  void signalPendingDone();
};

#endif
