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

#include <climits>
#include <QTableView>
#include "ui_presetadd.h"
#include "ui_pscan.h"
#include "scancontrol.h"

class QStandardItemModel;
class Folderlist;
class PaperSizes;

class Preset
{
public:
    Preset(QString name, QScanner::format_t format, int dpi, bool duplex,
           bool auto_colour = false);
    ~Preset();

    /** returns true if the other preset, with every setting given, is
        one this preset would give, ignoring name: a setting this one has
        as Any, which Pscan::presetResolve() could not find, may be
        anything */
    bool matches(Preset &other);

    // extra items in the presets combobox, after the real presets. The value
    // indicates how far it is past _presents.size()
    enum preset_item_t {
       add = 0,
       update,    // update the preset last chosen with the settings now
       rename,
       delete_it,
       custom,    // "<custom>" item
    };

    //! a setting a preset does not have, and so leaves as it is
    enum { Any = INT_MIN };

    QString _name;
    QScanner::format_t _format;
    bool _auto;   // scan in colour, storing pages without it as grey or mono
    int _dpi;     // x & y dots-per-inch must be the same
    bool _duplex;

    /* Settings a preset need not have, taken as the usual ones when it
       has not (see Pscan::presetResolve()): the standard presets have
       none, nor do those saved before these were kept */
    QString _size;   // paper size, by name, empty for any
    int _feed;       // index in Feed: upright or which way sideways
    int _autosize;   // 0 or 1
    int _deskew;     // 0 or 1
    int _bright;     // brightness, or exposure in mono
    int _contrast;

    /* All of the scanner's other settings, when the preset was asked to
       keep them, and the model of scanner they are for, since they mean
       nothing to another: both empty when not kept */
    QString _device;
    QMap<QString, QString> _options;

    bool _valid;  // preset is valid
};

class Presetadd : public QDialog, public Ui::Presetadd
{
    Q_OBJECT

public:
    Presetadd(QWidget* parent = 0, Qt::WindowFlags fl = Qt::WindowFlags());
    ~Presetadd();
};

class Pscan : public QDialog, public Ui::Pscan
{
    friend class TestQscanner;
    friend class TestPscan;
    friend class TestScreenshots;
    friend class TestVideo;

    Q_OBJECT

public:
    /* the Auto button's id among the modes, which are otherwise the
       scanner's formats */
    enum { AutoId = 100 };

    Pscan(QWidget* parent = 0, const char* name = 0, bool modal = false, Qt::WindowFlags fl = Qt::WindowFlags());
    ~Pscan();

    virtual QString getStackName( void );
    virtual QString getPageName( void );
    virtual void setupBright();
    // called when the window is closing, to save settings
    void closing (void);

    // save presets and geometry to QSettings immediately
    void saveSettings (void);

    // Reapply the currently-selected preset to the scan dialog. Used after
    // the scanner is reconnected, since the new SANE handle starts with
    // default options.
    void reapplyCurrentPreset (void);
   /** Set which buttons can be pressed

      \param scanning   true while a scan is in progress
      \param waiting    true while that scan waits for the user to
                        clear the scanner, when Scan means carry on */
   void checkEnabled (bool scanning, bool waiting = false,
                      bool stuck = false);

   // Tell pscan that a scan is starting
   void scanStarting();

   /* Hand the paper size the panel is showing to the scanner, so that a
      scan is the size of the page the user chose rather than whatever
      window the scanner happens to be holding */
   void applyPageSize (void);

   /** Work through another control of the scanner, such as a test's, or
       with nullptr go back to the program's own */
   void setControl (ScanControl *ctl);

   /** Show the scanner's settings, now that they may have changed */
   void refresh (void);

   /** shows whether new scans are kept as PDFs or as .max files, as the
       choice may have changed in the Options dialog */
   void showFileType (void);

public slots:
    /** Show a new scanner's settings, or with nullptr, that there is none */
    virtual void scannerChanged( QScanner * scanner );

    /** Show and set the Auto-size box to match the scanner's option */
    void updateAutoSize (void);

    /** Show and set the Straighten box to match the scanner's option */
    void updateDeskew (void);

    /** Offer the long size only while it is of use, see the .cpp */
    void updateLongSize (bool cutting);
    virtual void setMainwidget( Mainwidget * main );
    virtual void source_clicked();
    virtual void settings_clicked();
    virtual void on_format_idClicked( int );
    virtual void pendingDone();
    virtual void adf_clicked();
    virtual void duplex_clicked();
    virtual void autosize_clicked();
    virtual void deskew_clicked();
    virtual void sideways_activated(int how);
    virtual void res_activated( int id );
    virtual void brightChanged( int bright );
    virtual void contrastChanged( int contrast );
    virtual void reset_clicked();
    virtual void scan_clicked();
    virtual void cancel_clicked();
    void warning (const QString &warning);
    virtual void progress( const char * str );
    virtual void progress( int percent );
    virtual void size_activated( int id );
    //! the paper sizes to offer, as the scanner has them
    virtual void setSizes( PaperSizes * sizes );
    virtual void setScanDialog( ScannerOptions * dialog );
    virtual void progressSize( const char * str );
    //! show the rate pages are arriving at, or clear it with an empty string
    void progressRate( const QString & str );
    virtual void info( const char * str );
    virtual void options_clicked();
    virtual void presetShortcut1();
    virtual void presetShortcut2();
    virtual void presetShortcut3();
    virtual void presetShortcut4();
    virtual void presetShortcut5();
    void on_preset_activated(int item);
    void on_config_clicked();
    void on_stop_clicked ();

    // Select A4 paper-size
    void selectA4();

    // Toggle between US letter and legal
    void toggleLetter();

signals:
    //! the panel is shown, if @shown, else hidden
    void shown(bool shown);

protected:
    void reject() override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

protected:
    Mainwidget *_main;

    //! the scanner, its option dialog and its sizes, as far as we have them
    QScanControl _real;

    //! what the panel works through: _real, unless a test gives its own
    ScanControl *_ctl;

    // the usual paper size, A4 or US letter, depending on what paperconf
    // says, numbered as the scanner's sizes are
    int _default_papersize_id;

    std::vector<Preset> _presets;

    // true to check the preset combbox to see an item matches current settings
    bool _do_preset_check;

    /* the preset last chosen, which Update, Rename and Delete act on, or
       -1 if none */
    int _chosen;

    /* a preset chosen while there was no scanner, to give to the scanner
       once there is one, or -1 if none */
    int _pending;

    //! name of the long size in our list, when it has been added
    QString _long_name;

    /* true while a scan is waiting for the user to clear the scanner,
       when Scan means carry on rather than start another scan */
    bool _waiting;

    // List of folders found using the folderName search
    Folderlist *_folders;

    virtual void languageChange();

    // these sizes, numbered as the scanner's sizes are
    int _papersize_a4;
    int _papersize_letter;
    int _papersize_legal;

private:
    void init();

    /** read in the scanning-related settings from QSettings */
    void readSettings();

    /** add a new preset to the list of presets and the preset combo */
    void presetAdd(const Preset& preset);

    /** select a preset item, numbered from 0 */
    void presetSelect(int item);

    //! \returns the preset to start with on a first run, and on Reset
    int defaultPreset(void);

    /** set whether a particular preset item is enabled or not */
    void presetSetEnabled(enum Preset::preset_item_t index, bool enabled);

    /** return the preset which matches the current settings, or -1 if none */
    int presetLocate();

    /** \returns the preset with each setting it does not have given as
        the usual one */
    Preset presetResolve(const Preset &pre);

    /** Fill in a Preset object with the current settings

       \param keep   true to keep all of the scanner's other settings too */
    Preset presetCreate(QString name, bool keep = false);

    /** check if the preset combobox needs updating */
    void presetCheck();

    /** allow the user to add a new preset */
    void presetAddUser();

    /** add a preset with the panel's settings

       \param keep   true to keep all of the scanner's other settings too,
                     which another preset with the same panel settings
                     may not have, so that is allowed
       \returns an empty string if done, else why not */
    QString presetAddNamed(const QString &name, bool keep = false);

    //! say in a preset's tooltip whether it keeps the scanner's settings
    void presetTip(int item);

    /** allow the user to delete a preset */
    void presetDeleteUser();

    /** delete a preset, numbered from 0 */
    void presetDelete(int item);

    /** set the chosen preset to the settings now in the panel */
    void presetUpdateUser();

    /** allow the user to rename the chosen preset */
    void presetRenameUser();

    /** rename a preset, numbered from 0 */
    void presetRename(int item, const QString &name);

    /** name the Update item after the chosen preset, and enable the items
        which act on it */
    void presetMenuUpdate();

    //! fill the size list from the sizes the scanner offers
    void loadSizes (void);

    /** Select a preset using a shortcut; item is numbered from 1 */
    void presetShortcut(uint item);

    /** Select one of the scanner's paper sizes and mirror it in our own
        page-size combo.

        The scanner's list changes, and its numbers with it, whenever the
        page size changes, so look the size up just before calling this.

       \param id   the size, numbered as the scanner's sizes are, or -1 to
                   do nothing */
    void selectSize(int id);

    /** Move the focus to the folder 'find' field */
    void focusFind();
};
