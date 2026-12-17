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
*/

#include <QImage>
#include <QPainter>
#include <QTest>

#include "../ocrpage.h"
#include "../pagecrop.h"
#include "test_pagecrop.h"

void TestPagecrop::testParse()
{
   Pagecrop crop;

   QVERIFY(Pagecrop::parse("10,20,300,400", crop));
   QCOMPARE(crop.rect(), QRect(10, 20, 300, 400));
   QCOMPARE(crop.toString(), QString("10,20,300,400"));
   QVERIFY(Pagecrop::parse(" 0, 0, 1, 1", crop));
   QCOMPARE(crop.rect(), QRect(0, 0, 1, 1));

   const QStringList bad = {
      "", "page", "1,2,3", "1,2,3,4,5", "a,b,c,d", "-1,0,5,5", "0,-1,5,5",
      "0,0,0,5", "0,0,5,0", "0,0,-5,5", "0.5,0,5,5", "0,0,5,1e3",
   };
   for (const QString &str : bad) {
      crop = Pagecrop(QRect(1, 1, 1, 1));
      QVERIFY2(!Pagecrop::parse(str, crop), qPrintable(str));
      QVERIFY(crop.isNull());
   }

   QVERIFY(Pagecrop().isNull());
   QCOMPARE(Pagecrop().toString(), QString());
   QVERIFY(Pagecrop(QRect(5, 5, 0, 10)).isNull());
}

void TestPagecrop::testProps()
{
   QMap<QString, QString> props {{"cover", "page"}};

   QVERIFY(Pagecrop::fromProps(props).isNull());
   Pagecrop(QRect(1, 2, 3, 4)).toProps(props);
   QCOMPARE(props.value("crop"), QString("1,2,3,4"));
   QCOMPARE(props.value("cover"), QString("page"));
   QCOMPARE(Pagecrop::fromProps(props).rect(), QRect(1, 2, 3, 4));

   Pagecrop().toProps(props);
   QVERIFY(!props.contains("crop"));
   QCOMPARE(props.size(), 1);

   // one which cannot be read is no crop
   props.insert("crop", "wide");
   QVERIFY(Pagecrop::fromProps(props).isNull());
}

void TestPagecrop::testShown()
{
   const QSize size(1000, 2000);

   QCOMPARE(Pagecrop().shown(size), QRect(0, 0, 1000, 2000));
   QCOMPARE(Pagecrop(QRect(100, 200, 300, 400)).shown(size),
            QRect(100, 200, 300, 400));

   // kept to the image, and the whole image if none of it is on it
   QCOMPARE(Pagecrop(QRect(900, 1900, 300, 400)).shown(size),
            QRect(900, 1900, 100, 100));
   QCOMPARE(Pagecrop(QRect(1000, 0, 10, 10)).shown(size),
            QRect(0, 0, 1000, 2000));

   // on a preview a tenth the size, rounded out to whole pixels
   const QSize small(100, 200);

   QCOMPARE(Pagecrop().shownOn(size, small), QRect(0, 0, 100, 200));
   QCOMPARE(Pagecrop(QRect(100, 200, 300, 400)).shownOn(size, small),
            QRect(10, 20, 30, 40));
   QCOMPARE(Pagecrop(QRect(105, 205, 290, 390)).shownOn(size, small),
            QRect(10, 20, 30, 40));

   // a sliver is still a pixel
   QCOMPARE(Pagecrop(QRect(995, 0, 5, 3)).shownOn(size, small),
            QRect(99, 0, 1, 1));
}

void TestPagecrop::testWithin()
{
   const QSize size(1000, 2000);

   // the first crop is of the whole page
   Pagecrop crop = Pagecrop().within(size, QRect(100, 200, 500, 600));
   QCOMPARE(crop.rect(), QRect(100, 200, 500, 600));

   // then of what that shows
   crop = crop.within(size, QRect(10, 20, 100, 100));
   QCOMPARE(crop.rect(), QRect(110, 220, 100, 100));

   // nothing past what is shown is kept
   crop = crop.within(size, QRect(50, 50, 500, 500));
   QCOMPARE(crop.rect(), QRect(160, 270, 50, 50));

   // keeping all of the page is no crop
   QVERIFY(Pagecrop().within(size, QRect(0, 0, 1000, 2000)).isNull());
}

void TestPagecrop::testTransform()
{
   const QSize size(1000, 2000);
   const QSize turned(2000, 1000);
   Pagecrop crop(QRect(100, 200, 300, 400));

   QCOMPARE(crop.transformed(File::Transform_rotate90, size).rect(),
            QRect(1400, 100, 400, 300));
   QCOMPARE(crop.transformed(File::Transform_rotate180, size).rect(),
            QRect(600, 1400, 300, 400));
   QCOMPARE(crop.transformed(File::Transform_rotate270, size).rect(),
            QRect(200, 600, 400, 300));
   QCOMPARE(crop.transformed(File::Transform_hflip, size).rect(),
            QRect(600, 200, 300, 400));
   QCOMPARE(crop.transformed(File::Transform_vflip, size).rect(),
            QRect(100, 1400, 300, 400));

   // each undone by its opposite
   for (File::e_transform op : {File::Transform_rotate90,
                                File::Transform_rotate180,
                                File::Transform_rotate270,
                                File::Transform_hflip,
                                File::Transform_vflip}) {
      bool quarter = op == File::Transform_rotate90
                     || op == File::Transform_rotate270;

      QCOMPARE(crop.transformed(op, size)
                  .transformed(File::transformInverse(op),
                               quarter ? turned : size), crop);
   }
   QVERIFY(Pagecrop().transformed(File::Transform_rotate90, size).isNull());
}

void TestPagecrop::testTransformImage()
{
   // a red box on a white page, and a crop around just the box
   QImage image(60, 40, QImage::Format_RGB32);

   image.fill(Qt::white);
   QPainter(&image).fillRect(QRect(10, 5, 20, 8), Qt::red);

   Pagecrop crop(QRect(10, 5, 20, 8));

   for (File::e_transform op : {File::Transform_rotate90,
                                File::Transform_rotate180,
                                File::Transform_rotate270,
                                File::Transform_hflip,
                                File::Transform_vflip}) {
      QImage out = File::transformImage(image, op);
      QRect box = crop.transformed(op, image.size()).shown(out.size());
      QImage part = out.copy(box);
      bool all_red = true;

      for (int y = 0; y < part.height(); y++)
         for (int x = 0; x < part.width(); x++)
            all_red &= part.pixelColor(x, y) == QColor(Qt::red);
      QVERIFY2(all_red, qPrintable(File::transformName(op)));
      QCOMPARE(part.size().width() * part.size().height(), 20 * 8);
   }
}

void TestPagecrop::testWords()
{
   const QSize size(1000, 2000);
   OcrPage ocr;

   ocr.size = size;
   ocr.words << OcrWord {QRect(150, 250, 40, 20), "inside", 90, 0, 0}
             << OcrWord {QRect(10, 10, 40, 20), "outside", 90, 0, 0}
             << OcrWord {QRect(380, 250, 40, 20), "edge", 90, 0, 0}
             << OcrWord {QRect(395, 250, 40, 20), "beyond", 90, 0, 0};

   Pagecrop crop(QRect(100, 200, 300, 400));
   OcrPage shown = crop.wordsShown(ocr, size);

   // a word is kept if its middle is shown, and cut to what is
   QCOMPARE(shown.size, QSize(300, 400));
   QCOMPARE(shown.words.size(), 2);
   QCOMPARE(shown.words[0].text, QString("inside"));
   QCOMPARE(shown.words[0].box, QRect(50, 50, 40, 20));
   QCOMPARE(shown.words[1].text, QString("edge"));
   QCOMPARE(shown.words[1].box, QRect(280, 50, 20, 20));
   QCOMPARE(shown.text(), QString("inside edge"));

   // words read from the part shown go back onto the whole page
   OcrPage read;

   read.size = QSize(300, 400);
   read.words << OcrWord {QRect(50, 50, 40, 20), "again", 80, 0, 0};
   OcrPage whole = crop.wordsWhole(read, size);
   QCOMPARE(whole.size, size);
   QCOMPARE(whole.words[0].box, QRect(150, 250, 40, 20));
   QCOMPARE(crop.wordsShown(whole, size), read);

   // with no crop, or words read at some other size, nothing changes
   QCOMPARE(Pagecrop().wordsShown(ocr, size), ocr);
   QCOMPARE(crop.wordsShown(read, size), read);
   QCOMPARE(crop.wordsWhole(ocr, size), ocr);
}
