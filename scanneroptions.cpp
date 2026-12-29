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


#include <climits>
#include <cmath>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QShowEvent>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include "devicesettings.h"
#include "qscanner.h"
#include "scanneroptions.h"
#include "scanstatus.h"
#include "help.h"

// where the open groups are kept, by title
static const char *const OPEN_KEY = "scanneroptions/open/";

// a fixed-point setting is shown to this many places
static const int DECIMALS = 2;


ScannerOptions::ScannerOptions(QScanner *scanner, QWidget *parent)
   : QDialog(parent), _scanner(scanner), _updating(false), _built(false)
{
   QString model = QString("%1 %2").arg(scanner->vendor(), scanner->model())
                      .trimmed();

   setWindowTitle(model.isEmpty() ? tr("Scanner options")
                                  : tr("Scanner options - %1").arg(model));

   QVBoxLayout *top = new QVBoxLayout(this);

   _find = new QLineEdit(this);
   _find->setPlaceholderText(tr("Find a setting"));
   _find->setClearButtonEnabled(true);
   connect(_find, &QLineEdit::textChanged, this, &ScannerOptions::setFilter);
   top->addWidget(_find);

   _scroll = new QScrollArea(this);
   _scroll->setWidgetResizable(true);
   _content = new QWidget(_scroll);
   _layout = new QVBoxLayout(_content);
   _scroll->setWidget(_content);
   top->addWidget(_scroll, 1);

   _help = new QLabel(this);
   _help->setWordWrap(true);
   _help->setFrameShape(QFrame::StyledPanel);
   _help->setAlignment(Qt::AlignLeft | Qt::AlignTop);
   _help->setMinimumHeight(_help->fontMetrics().lineSpacing() * 3 + 8);
   _help->setText(tr("Point at a setting to see what it does"));
   top->addWidget(_help);

   _status = new QLabel(this);
   _status->setWordWrap(true);
   _status->hide();
   top->addWidget(_status);

   QHBoxLayout *buttons = new QHBoxLayout();

   _defaults = new QPushButton(tr("Scanner &defaults"), this);
   _defaults->setToolTip(tr("Put back the settings the scanner had when "
                            "it was opened"));
   connect(_defaults, &QPushButton::clicked, this,
           &ScannerOptions::scannerDefaults);
   buttons->addWidget(_defaults);

   _revert = new QPushButton(tr("&Revert"), this);
   _revert->setToolTip(tr("Put back the settings as they were when this "
                          "window was opened"));
   connect(_revert, &QPushButton::clicked, this, &ScannerOptions::revert);
   buttons->addWidget(_revert);
   buttons->addStretch();
   buttons->addWidget(Help::makeButton(this, Help::ScannerOptions));

   QPushButton *close = new QPushButton(tr("&Close"), this);
   close->setDefault(true);
   connect(close, &QPushButton::clicked, this, &QDialog::accept);
   buttons->addWidget(close);
   top->addLayout(buttons);

   /* a change of one setting can change which others there are and what
      they may be set to; the scanner can only be asked once a scan is
      over */
   connect(scanner, &QScanner::signalReloadOptions, this, [this]() {
      if (isVisible())
         refresh();
   });
   connect(scanner, &QScanner::signalScanDone, this, [this]() {
      if (isVisible())
         refresh();
   });
   connect(scanner, &QScanner::signalOptionRefused, this,
           &ScannerOptions::showRefused);
   connect(scanner, &QScanner::signalPendingDone, this, [this]() {
      asked();
      if (isVisible())
         refresh();
   });

   resize(560, 640);
}


ScannerOptions::~ScannerOptions()
{
   /* the controls go first, since one may say it has changed as it goes,
      as a box being typed in does when it loses the focus */
   _updating = true;
   delete _content;
   qDeleteAll(_rows);
   qDeleteAll(_groups);
}


void ScannerOptions::build()
{
   if (_built)
      return;
   _built = true;

   const QList<int> main = _scanner->mainOptions();
   Group *group = addGroup(tr("Main"), true);

   QLabel *caption = new QLabel(tr("The settings the scan panel shows"),
                                group->body);
   caption->setEnabled(false);
   group->rows->addWidget(caption);
   for (int opt : main)
      addRow(group, opt);

   group = nullptr;
   for (int opt = 1; opt < _scanner->optionCount(); opt++)
   {
      SANE_Value_Type type = _scanner->getOptionType(opt);

      if (type == SANE_TYPE_GROUP)
      {
         group = addGroup(_scanner->getOptionTitle(opt), false);
         continue;
      }
      if (main.contains(opt))
         continue;
      if (!group)
         group = addGroup(tr("General"), false);
      addRow(group, opt);
   }
   _layout->addStretch();

   // a group of nothing but the panel's settings has nothing left to show
   for (int i = _groups.size() - 1; i >= 0; i--)
   {
      Group *grp = _groups[i];
      bool any = false;

      for (const Row *row : _rows)
         any |= row->group == grp;
      if (!any)
      {
         delete grp->header;
         delete grp->body;
         delete grp;
         _groups.removeAt(i);
      }
   }

   refresh();

   // line the controls up, once the ranges are known
   int width = 0;

   for (const Row *row : _rows)
      width = qMax(width, row->label->sizeHint().width());
   width = qMin(width, 260);

   // and the numbers and their units, so the sliders end together
   int spin = 0, unit = 0;

   for (const Row *row : _rows)
   {
      if (row->slider && row->spin)
         spin = qMax(spin, row->spin->sizeHint().width());
      if (row->slider && row->dspin)
         spin = qMax(spin, row->dspin->sizeHint().width());
      unit = qMax(unit, row->unit->sizeHint().width());
   }
   int autos = 0;

   for (const Row *row : _rows)
      if (row->autoButton)
         autos = qMax(autos, row->autoButton->sizeHint().width());
   for (Row *row : _rows)
   {
      row->label->setMinimumWidth(width);
      if (row->spin)
         row->spin->setMinimumWidth(spin);
      if (row->dspin)
         row->dspin->setMinimumWidth(spin);
      if (row->slider || row->spin || row->dspin)
         row->unit->setMinimumWidth(unit);
      if (row->autoButton)
         row->autoButton->setMinimumWidth(autos);
      else if (autos && row->kind != Button)
         row->autoSlot->setFixedWidth(autos);
      else
         row->autoSlot->hide();
   }

   fitWidth();
}


void ScannerOptions::fitWidth()
{
   int width = 0;

   /* every row, whether shown or not, as a group may be opened or the
      finding change at any time */
   for (const Row *row : _rows)
   {
      QMargins in = row->group->rows->contentsMargins();

      width = qMax(width, row->widget->minimumSizeHint().width()
                          + in.left() + in.right());
   }
   width += _layout->contentsMargins().left()
            + _layout->contentsMargins().right();

   /* keep the window wide enough for the rows, which some styles make
      wider than others, so that they never need scrolling sideways */
   _scroll->setMinimumWidth(width + 2 * _scroll->frameWidth()
                            + _scroll->verticalScrollBar()->sizeHint().width());
}


ScannerOptions::Group *ScannerOptions::addGroup(const QString &title,
                                                bool open)
{
   Group *group = new Group;

   group->title = title;
   group->open = QSettings().value(OPEN_KEY + title, open).toBool();

   group->header = new QToolButton(_content);
   group->header->setText(title);
   group->header->setAutoRaise(true);
   group->header->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
   QFont font = group->header->font();
   font.setBold(true);
   group->header->setFont(font);
   connect(group->header, &QToolButton::clicked, this, [this, group]() {
      openGroup(group, !group->open);
      QSettings().setValue(OPEN_KEY + group->title, group->open);
   });
   _layout->addWidget(group->header);

   group->body = new QWidget(_content);
   group->rows = new QVBoxLayout(group->body);
   group->rows->setContentsMargins(20, 0, 0, 6);
   _layout->addWidget(group->body);

   _groups << group;
   return group;
}


ScannerOptions::Kind ScannerOptions::kindOf(int opt) const
{
   SANE_Value_Type type = _scanner->getOptionType(opt);

   if (!_scanner->isOptionSettable(opt))
      return Shown;
   switch (type)
   {
   case SANE_TYPE_BUTTON:
      return Button;
   case SANE_TYPE_BOOL:
      return Check;
   case SANE_TYPE_INT:
   case SANE_TYPE_FIXED:
      if (_scanner->optionValueSize(opt) != (int)sizeof(SANE_Word))
         return Shown;
      switch (_scanner->getConstraintType(opt))
      {
      case SANE_CONSTRAINT_RANGE:
         return Range;
      case SANE_CONSTRAINT_WORD_LIST:
         return Choice;
      default:
         return Number;
      }
   case SANE_TYPE_STRING:
      return _scanner->getConstraintType(opt) == SANE_CONSTRAINT_STRING_LIST
                ? Choice : Text;
   default:
      return Shown;
   }
}


static QString unitText(SANE_Unit unit)
{
   switch (unit)
   {
   case SANE_UNIT_PIXEL:
      return QObject::tr("pixels");
   case SANE_UNIT_BIT:
      return QObject::tr("bits");
   case SANE_UNIT_MM:
      return QObject::tr("mm");
   case SANE_UNIT_DPI:
      return QObject::tr("dpi");
   case SANE_UNIT_PERCENT:
      return QObject::tr("%");
   case SANE_UNIT_MICROSECOND:
      return QObject::tr("µs");
   default:
      return QString();
   }
}


void ScannerOptions::addRow(Group *group, int opt)
{
   const char *name = _scanner->getOptionName(opt);
   QString title = _scanner->getOptionTitle(opt);

   if (title.isEmpty() && (!name || !*name))
      return;

   Row *row = new Row;

   row->opt = opt;
   row->name = name ? QString(name) : QString();
   row->kind = kindOf(opt);
   row->fixed = _scanner->getOptionType(opt) == SANE_TYPE_FIXED;
   row->group = group;
   row->help = _scanner->getOptionDescription(opt).trimmed();
   if (title.isEmpty())
      title = row->name;
   row->search = QString("%1 %2 %3").arg(title, row->name, row->help)
                    .toLower();

   row->widget = new QWidget(group->body);
   QHBoxLayout *lay = new QHBoxLayout(row->widget);

   lay->setContentsMargins(0, 0, 0, 0);
   row->label = new QLabel(row->kind == Button ? QString() : title,
                           row->widget);
   row->label->setToolTip(row->help);
   lay->addWidget(row->label);
   makeEditor(*row, row->widget);

   QWidget *editor = editorOf(*row);

   if (row->slider)
      lay->addWidget(row->slider, 1);
   if (editor)
   {
      editor->setToolTip(row->help);
      lay->addWidget(editor, row->slider ? 0 : 1);
   }
   row->unit = new QLabel(unitText(_scanner->getUnit(opt)), row->widget);
   lay->addWidget(row->unit);
   if (!row->spin && !row->dspin && row->unit->text().isEmpty())
      row->unit->hide();

   /* a setting the scanner can choose itself has a button for that, and
      the others a space, so that the controls line up */
   if (row->kind != Button && row->kind != Shown
       && _scanner->automaticOption(opt))
   {
      row->autoButton = new QToolButton(row->widget);
      row->autoButton->setText(tr("Auto"));
      row->autoButton->setToolTip(tr("Let the scanner choose this setting"));
      connect(row->autoButton, &QToolButton::clicked, this,
              [this, row] { chooseAuto(*row); });
      row->autoSlot = row->autoButton;
   }
   else
   {
      row->autoSlot = new QWidget(row->widget);
   }
   lay->addWidget(row->autoSlot);

   row->widget->installEventFilter(this);
   for (QWidget *child : row->widget->findChildren<QWidget *>())
      child->installEventFilter(this);
   group->rows->addWidget(row->widget);
   _rows << row;
}


void ScannerOptions::makeEditor(Row &row, QWidget *parent)
{
   Row *rp = &row;

   switch (row.kind)
   {
   case Check:
      row.check = new QCheckBox(parent);
      connect(row.check, &QCheckBox::toggled, this, [this, rp]() {
         apply(*rp);
      });
      break;
   case Range:
      row.slider = new QSlider(Qt::Horizontal, parent);
      row.slider->setTracking(false);
      Q_FALLTHROUGH();
   case Number:
      if (row.fixed)
      {
         row.dspin = new QDoubleSpinBox(parent);
         row.dspin->setDecimals(DECIMALS);
         row.dspin->setKeyboardTracking(false);
         row.dspin->setRange(-32768, 32767);
         connect(row.dspin, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
                 this, [this, rp](double val) {
            if (_updating)
               return;
            if (rp->slider)
            {
               QSignalBlocker block(rp->slider);
               rp->slider->setValue(qRound(val * 100));
            }
            apply(*rp);
         });
      }
      else
      {
         row.spin = new QSpinBox(parent);
         row.spin->setKeyboardTracking(false);
         row.spin->setRange(INT_MIN, INT_MAX);
         connect(row.spin, QOverload<int>::of(&QSpinBox::valueChanged),
                 this, [this, rp](int val) {
            if (_updating)
               return;
            if (rp->slider)
            {
               QSignalBlocker block(rp->slider);
               rp->slider->setValue(val);
            }
            apply(*rp);
         });
      }
      if (row.slider)
      {
         // follow the slider as it moves; set the scanner when it stops
         auto show = [rp](int val) {
            if (rp->dspin)
            {
               QSignalBlocker block(rp->dspin);
               rp->dspin->setValue(val / 100.0);
            }
            else
            {
               QSignalBlocker block(rp->spin);
               rp->spin->setValue(val);
            }
         };
         connect(row.slider, &QSlider::sliderMoved, this, show);
         connect(row.slider, &QSlider::valueChanged, this,
                 [this, rp, show](int val) {
            if (_updating)
               return;
            show(val);
            apply(*rp);
         });
      }
      break;
   case Choice:
      row.combo = new QComboBox(parent);
      connect(row.combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
              this, [this, rp]() {
         apply(*rp);
      });
      break;
   case Text:
      row.edit = new QLineEdit(parent);
      connect(row.edit, &QLineEdit::editingFinished, this, [this, rp]() {
         if (rp->edit->isModified())
            apply(*rp);
         rp->edit->setModified(false);
      });
      break;
   case Button:
      row.button = new QPushButton(_scanner->getOptionTitle(row.opt), parent);
      connect(row.button, &QPushButton::clicked, this, [this, rp]() {
         apply(*rp);
      });
      break;
   case Shown:
      row.value = new QLabel(parent);
      row.value->setTextInteractionFlags(Qt::TextSelectableByMouse);
      break;
   }
}


QWidget *ScannerOptions::rowFor(const QString &name)
{
   build();
   for (const Row *row : _rows)
      if (row->name == name)
         return row->widget;
   return nullptr;
}


QWidget *ScannerOptions::editorOf(const Row &row)
{
   if (row.check)
      return row.check;
   if (row.spin)
      return row.spin;
   if (row.dspin)
      return row.dspin;
   if (row.combo)
      return row.combo;
   if (row.edit)
      return row.edit;
   if (row.button)
      return row.button;
   return row.value;
}


QWidget *ScannerOptions::editorFor(const QString &name)
{
   build();
   for (const Row *row : _rows)
      if (row->name == name)
         return editorOf(*row);
   return nullptr;
}


QString ScannerOptions::formatWord(int opt, int value) const
{
   if (_scanner->getOptionType(opt) != SANE_TYPE_FIXED)
      return QString::number(value);

   QString str = QString::number(SANE_UNFIX(value), 'f', DECIMALS);

   // 300.00 is 300 and 2.50 is 2.5
   while (str.contains('.') && (str.endsWith('0') || str.endsWith('.')))
      str.chop(1);
   return str;
}


QString ScannerOptions::settingText(int opt, const QString &value) const
{
   switch (_scanner->getOptionType(opt))
   {
   case SANE_TYPE_BOOL:
      return value.toInt() ? tr("on") : tr("off");
   case SANE_TYPE_INT:
   case SANE_TYPE_FIXED:
   {
      QString unit = unitText(_scanner->getUnit(opt));
      QString num = formatWord(opt, value.toInt());

      return unit.isEmpty() ? num : QString("%1 %2").arg(num, unit);
   }
   default:
      return value;
   }
}


QString ScannerOptions::valueText(int opt) const
{
   int size = _scanner->optionValueSize(opt);

   switch (_scanner->getOptionType(opt))
   {
   case SANE_TYPE_BOOL:
      return _scanner->saneWordValue(opt) ? tr("Yes") : tr("No");
   case SANE_TYPE_INT:
   case SANE_TYPE_FIXED:
      if (size != (int)sizeof(SANE_Word))
         return tr("A list of %1 values, which cannot be changed here")
                   .arg(size / (int)sizeof(SANE_Word));
      return formatWord(opt, _scanner->saneWordValue(opt));
   case SANE_TYPE_STRING:
      return _scanner->saneStringValue(opt);
   default:
      return QString();
   }
}


void ScannerOptions::updateChoices(Row &row)
{
   QStringList texts;
   QVariantList data;

   if (_scanner->getOptionType(row.opt) == SANE_TYPE_STRING)
   {
      for (const QString &str : _scanner->getStringList(row.opt))
      {
         texts << str;
         data << str;
      }
   }
   else
   {
      for (SANE_Word word : _scanner->saneWordList(row.opt))
      {
         texts << formatWord(row.opt, word);
         data << word;
      }
   }

   bool same = row.combo->count() == texts.size();

   for (int i = 0; same && i < texts.size(); i++)
      same = row.combo->itemData(i) == data[i];
   if (!same)
   {
      row.combo->clear();
      for (int i = 0; i < texts.size(); i++)
         row.combo->addItem(texts[i], data[i]);
   }

   QVariant cur;

   if (_scanner->getOptionType(row.opt) == SANE_TYPE_STRING)
      cur = _scanner->saneStringValue(row.opt);
   else
      cur = _scanner->saneWordValue(row.opt);
   row.combo->setCurrentIndex(row.combo->findData(cur));
}


void ScannerOptions::updateRange(Row &row)
{
   SANE_Word min = _scanner->getRangeMin(row.opt);
   SANE_Word max = _scanner->getRangeMax(row.opt);
   SANE_Word quant = _scanner->getRangeQuant(row.opt);

   if (row.fixed)
   {
      double step = quant > 0 ? SANE_UNFIX(quant) : 1.0;

      row.dspin->setRange(SANE_UNFIX(min), SANE_UNFIX(max));
      row.dspin->setSingleStep(step);
      row.slider->setRange(qRound(SANE_UNFIX(min) * 100),
                           qRound(SANE_UNFIX(max) * 100));
      row.slider->setSingleStep(qMax(1, qRound(step * 100)));
   }
   else
   {
      row.spin->setRange(min, max);
      row.spin->setSingleStep(quant > 0 ? quant : 1);
      row.slider->setRange(min, max);
      row.slider->setSingleStep(quant > 0 ? quant : 1);
   }
   row.slider->setPageStep(qMax(row.slider->singleStep(),
                                (row.slider->maximum()
                                 - row.slider->minimum()) / 10));
}


void ScannerOptions::updateRow(Row &row)
{
   row.active = _scanner->isOptionActive(row.opt);
   if (!row.active)
      return;

   int opt = row.opt;

   switch (row.kind)
   {
   case Check:
      row.check->setChecked(_scanner->saneWordValue(opt) != 0);
      break;
   case Range:
      updateRange(row);
      Q_FALLTHROUGH();
   case Number:
   {
      int val = _scanner->saneWordValue(opt);

      if (row.dspin)
         row.dspin->setValue(SANE_UNFIX(val));
      else
         row.spin->setValue(val);
      if (row.slider)
         row.slider->setValue(row.fixed ? qRound(SANE_UNFIX(val) * 100)
                                        : val);
      break;
   }
   case Choice:
      updateChoices(row);
      break;
   case Text:
      if (!row.edit->hasFocus())
         row.edit->setText(_scanner->saneStringValue(opt));
      break;
   case Button:
      break;
   case Shown:
      row.value->setText(valueText(opt));
      break;
   }
}


void ScannerOptions::refresh()
{
   // the scanner cannot be asked anything while it is scanning
   if (!_built || _scanner->isScanning())
      return;

   _updating = true;
   for (Row *row : _rows)
      updateRow(*row);

   // mark what differs from the scanner's defaults
   const QMap<QString, QString> cur = _scanner->settings();
   const QMap<QString, QString> defs = _scanner->defaults();

   for (Row *row : _rows)
   {
      bool changed = row->active && cur.contains(row->name)
                     && defs.contains(row->name)
                     && cur[row->name] != defs[row->name];
      QFont font = row->label->font();

      font.setBold(changed);
      row->label->setFont(font);

      QString tip = row->help;

      if (changed)
      {
         if (!tip.isEmpty())
            tip += "\n\n";
         tip += tr("Changed from the scanner's default of %1")
                   .arg(settingText(row->opt, defs[row->name]));
      }
      row->label->setToolTip(tip);
   }
   _revert->setEnabled(!_opened.isEmpty() && cur != _opened);

   bool differ = false;

   for (auto it = defs.cbegin(); !differ && it != defs.cend(); ++it)
      differ = cur.contains(it.key()) && cur[it.key()] != it.value();
   _defaults->setEnabled(differ);

   updateVisible();
   _updating = false;
}


void ScannerOptions::updateVisible()
{
   for (Group *group : _groups)
   {
      bool any = false;

      for (Row *row : _rows)
      {
         if (row->group != group)
            continue;

         bool show = row->active
                     && (_filter.isEmpty() || row->search.contains(_filter));

         row->widget->setVisible(show);
         any |= show;
      }

      // while finding, open whichever groups have something found
      bool open = _filter.isEmpty() ? group->open : any;

      group->header->setVisible(any);
      group->header->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
      group->body->setVisible(open && any);
   }
}


void ScannerOptions::setFilter(const QString &text)
{
   _filter = text.trimmed().toLower();
   updateVisible();
}


void ScannerOptions::openGroup(Group *group, bool open)
{
   group->open = open;
   updateVisible();
}


bool ScannerOptions::groupOpen(const QString &title)
{
   build();
   for (const Group *group : _groups)
      if (group->title == title)
         return group->body->isVisibleTo(this);
   return false;
}


void ScannerOptions::setGroupOpen(const QString &title, bool open)
{
   build();
   for (Group *group : _groups)
      if (group->title == title)
         openGroup(group, open);
}


void ScannerOptions::apply(Row &row)
{
   if (_updating)
      return;

   int opt = row.opt;

   asking(opt);
   switch (row.kind)
   {
   case Check:
      _scanner->setWord(opt, row.check->isChecked() ? SANE_TRUE : SANE_FALSE);
      break;
   case Range:
   case Number:
      _scanner->setWord(opt, row.dspin ? SANE_FIX(row.dspin->value())
                                       : row.spin->value());
      break;
   case Choice:
   {
      QVariant data = row.combo->currentData();

      if (!data.isValid())
         return;
      if (_scanner->getOptionType(opt) == SANE_TYPE_STRING)
         _scanner->setString(opt, data.toString());
      else
         _scanner->setWord(opt, data.toInt());
      break;
   }
   case Text:
      _scanner->setString(opt, row.edit->text());
      break;
   case Button:
      _scanner->pressButton(opt);
      break;
   case Shown:
      return;
   }
   applied();
}


void ScannerOptions::chooseAuto(Row &row)
{
   if (_updating)
      return;
   asking(row.opt);
   _scanner->setAuto(row.opt);
   applied();
}


void ScannerOptions::asking(int opt)
{
   // this stays until it is done, which during a scan is at the end of it
   _asked << opt;
   _refused = false;
}


void ScannerOptions::asked()
{
   _asked.clear();
   _status->setVisible(_refused);
}


void ScannerOptions::showRefused(int opt, int status)
{
   /* the control goes back to what the scanner has, so say why. Where
      several are set at once, the first says enough. The program sets some
      itself, which may not be there to set, and that is no concern here */
   if (_refused || (!_asked.contains(opt) && !_asked.contains(-1)))
      return;
   _refused = true;
   _status->setText(tr("The scanner did not take the change to %1. %2")
                       .arg(_scanner->getOptionTitle(opt),
                            ScanStatus::text(SANE_Status(status))));
   _status->show();
}


void ScannerOptions::applied()
{
   if (_scanner->isScanning())
   {
      _status->setText(tr("The scanner takes the change once the scan "
                          "is over"));
      _status->show();
      return;
   }

   /* the panel shows some of these, and the scanner may have changed
      others to suit */
   asked();
   _scanner->reloadOptions();
   if (!isVisible())
      refresh();
}


void ScannerOptions::revert()
{
   asking(-1);
   _scanner->setOptionsByName(_opened);
   if (!_scanner->isScanning())
      asked();
   if (!isVisible())
      refresh();
}


void ScannerOptions::scannerDefaults()
{
   asking(-1);
   _scanner->setOptionsByName(_scanner->defaults());
   if (!_scanner->isScanning())
      asked();
   if (!isVisible())
      refresh();
}


void ScannerOptions::showHelp(const Row &row)
{
   QString title = _scanner->getOptionTitle(row.opt);
   QString text = QString("<b>%1</b>").arg(title.toHtmlEscaped());

   if (!row.help.isEmpty())
      text += ": " + row.help.toHtmlEscaped();
   _help->setText(text);
}


ScannerOptions::Row *ScannerOptions::rowOf(QObject *obj)
{
   for (; obj; obj = obj->parent())
      for (Row *row : _rows)
         if (row->widget == obj)
            return row;
   return nullptr;
}


bool ScannerOptions::eventFilter(QObject *obj, QEvent *event)
{
   if (event->type() == QEvent::Enter || event->type() == QEvent::FocusIn)
   {
      Row *row = rowOf(obj);

      if (row)
         showHelp(*row);
   }
   return QDialog::eventFilter(obj, event);
}


void ScannerOptions::showEvent(QShowEvent *event)
{
   QDialog::showEvent(event);
   build();
   if (!event->spontaneous() && !_scanner->isScanning())
   {
      _opened = _scanner->settings();
      _asked.clear();
      _refused = false;
      _status->hide();
   }
   refresh();
}


void ScannerOptions::done(int result)
{
   // keep what was set here, should the program not get to save it
   if (!_scanner->isScanning())
      DeviceSettings::save(_scanner, DeviceSettings::last);
   QDialog::done(result);
}
