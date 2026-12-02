/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#pragma once

#include <QApplication>
#include <QColor>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPixmap>
#include <QPolygonF>

/*!
 * Tiny, dependency-free line-icon set.  Keeping icons vector-drawn in code
 * means they stay crisp on HiDPI displays and can follow the active theme
 * (light/dark) without shipping a second set of bitmaps.
 */
namespace IconPainter {

inline QPixmap draw(const QString &name, const QColor &color, int size = 28)
{
    const qreal dpr = 2.0;
    QPixmap pixmap(int(size * dpr), int(size * dpr));
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);

    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing, true);

    QPen pen(color, 1.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    const qreal s = size;
    const auto P = [s](qreal x, qreal y) { return QPointF(x * s / 28.0, y * s / 28.0); };

    if (name == "select")
    {
        QPolygonF arrow;
        arrow << P(6, 4) << P(21, 14) << P(14, 15.5) << P(10.5, 23);
        p.setBrush(color);
        p.drawPolygon(arrow);
    }
    else if (name == "pair")
    {
        p.drawLine(P(5, 21), P(21, 9));
        p.setBrush(color);
        QPolygonF head;
        head << P(22, 8) << P(17, 9.5) << P(19.5, 14);
        p.drawPolygon(head);
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(P(4, 20), 2.2, 2.2);
    }
    else if (name == "bus")
    {
        QPen thick(color, 4.0, Qt::SolidLine, Qt::RoundCap);
        p.setPen(thick);
        p.drawLine(P(10, 4), P(10, 22));
        p.setPen(pen);
        p.drawLine(P(10, 18), P(21, 18));
        p.setBrush(color);
        p.drawEllipse(P(10, 4), 2.6, 2.6);
        p.drawEllipse(P(21, 18), 2.2, 2.2);
    }
    else if (name == "contour")
    {
        QPen dashed(color, 1.9, Qt::DashLine, Qt::RoundCap);
        p.setPen(dashed);
        p.drawRoundedRect(QRectF(P(4, 5), P(22, 21)), 4, 4);
    }
    else if (name == "align-grid")
    {
        p.setBrush(color);
        for (int x = 0; x < 3; ++x)
            for (int y = 0; y < 3; ++y)
                p.drawEllipse(P(8 + x * 6, 8 + y * 6), 1.3, 1.3);
    }
    else if (name == "align-tuple")
    {
        QPen thick(color, 2.6, Qt::SolidLine, Qt::RoundCap);
        p.setPen(thick);
        p.drawLine(P(5, 9), P(23, 9));
        p.drawLine(P(5, 14), P(23, 14));
        p.drawLine(P(5, 19), P(23, 19));
    }
    else if (name == "align-vert")
    {
        QPen thick(color, 2.6, Qt::SolidLine, Qt::RoundCap);
        p.setPen(thick);
        p.drawLine(P(9, 5), P(9, 23));
        p.drawLine(P(14, 5), P(14, 23));
        p.drawLine(P(19, 5), P(19, 23));
    }
    else if (name == "align-horz")
    {
        QPen thick(color, 2.6, Qt::SolidLine, Qt::RoundCap);
        p.setPen(thick);
        p.drawLine(P(5, 9), P(23, 9));
        p.drawLine(P(5, 14), P(23, 14));
        p.drawLine(P(5, 19), P(23, 19));
    }
    else if (name == "select-inout")
    {
        p.drawArc(QRectF(P(4, 6), P(20, 18)), 30 * 16, 250 * 16);
        p.setBrush(color);
        QPolygonF a;
        a << P(23, 7) << P(17, 8) << P(21, 13);
        p.drawPolygon(a);
    }
    else if (name == "select-subgraph")
    {
        p.drawEllipse(P(6, 8), 3, 3);
        p.drawEllipse(P(21, 6), 3, 3);
        p.drawEllipse(P(16, 21), 3, 3);
        p.drawLine(P(8.5, 9), P(18.5, 7));
        p.drawLine(P(8, 10.5), P(15, 19));
        p.drawLine(P(20, 9), P(17, 18));
    }
    else if (name == "export-image")
    {
        p.drawRoundedRect(QRectF(P(4, 6), P(23, 22)), 3, 3);
        p.drawEllipse(P(9, 10), 1.7, 1.7);
        QPainterPath path;
        path.moveTo(P(5.5, 20));
        path.lineTo(P(12, 13));
        path.lineTo(P(17, 18));
        path.lineTo(P(20, 15));
        path.lineTo(P(22, 17));
        p.drawPath(path);
    }
    else if (name == "zoom-in" || name == "zoom-out")
    {
        p.drawEllipse(P(12, 12), 7, 7);
        p.drawLine(P(17, 17), P(23, 23));
        p.drawLine(P(9, 12), P(15, 12));
        if (name == "zoom-in")
            p.drawLine(P(12, 9), P(12, 15));
    }
    else if (name == "new")
    {
        QPainterPath page;
        page.moveTo(P(7, 4));
        page.lineTo(P(17, 4));
        page.lineTo(P(22, 9));
        page.lineTo(P(22, 23));
        page.lineTo(P(7, 23));
        page.closeSubpath();
        p.drawPath(page);
        p.drawLine(P(17, 4), P(17, 9));
        p.drawLine(P(17, 9), P(22, 9));
        p.drawLine(P(14.5, 13), P(14.5, 19));
        p.drawLine(P(11.5, 16), P(17.5, 16));
    }
    else if (name == "open")
    {
        QPainterPath folder;
        folder.moveTo(P(4, 9));
        folder.lineTo(P(11, 9));
        folder.lineTo(P(13, 12));
        folder.lineTo(P(23, 12));
        folder.lineTo(P(21, 22));
        folder.lineTo(P(4, 22));
        folder.closeSubpath();
        p.drawPath(folder);
    }
    else if (name == "save" || name == "save-as")
    {
        p.drawRoundedRect(QRectF(P(5, 5), P(23, 23)), 2.5, 2.5);
        p.drawRect(QRectF(P(9, 6), P(18, 11)));
        p.drawRect(QRectF(P(9, 19), P(19, 22)));
        p.drawRect(QRectF(P(9, 9), P(17, 10)));
        if (name == "save-as")
        {
            p.drawLine(P(17, 22), P(23, 16));
            p.drawLine(P(21, 26), P(23, 16));
        }
    }
    else if (name == "close")
    {
        p.drawLine(P(7, 7), P(21, 21));
        p.drawLine(P(21, 7), P(7, 21));
    }
    else if (name == "undo" || name == "redo")
    {
        p.drawArc(QRectF(P(6, 8), P(18, 15)), 40 * 16, 250 * 16);
        p.setBrush(color);
        QPolygonF a;
        if (name == "undo")
            a << P(5, 9) << P(12, 9) << P(8, 15);
        else
            a << P(23, 9) << P(16, 9) << P(20, 15);
        p.drawPolygon(a);
    }
    else if (name == "find")
    {
        p.drawEllipse(P(12, 12), 6.5, 6.5);
        p.drawLine(P(17, 17), P(23, 23));
    }
    else if (name == "live")
    {
        p.drawEllipse(P(12, 12), 3, 3);
        p.drawArc(QRectF(P(6, 6), P(18, 18)), -40 * 16, 80 * 16);
        p.drawArc(QRectF(P(3, 3), P(24, 24)), -40 * 16, 80 * 16);
    }
    else if (name == "theme")
    {
        QPainterPath moon;
        moon.addEllipse(QRectF(P(8, 6), P(20, 24)));
        QPainterPath cut;
        cut.addEllipse(QRectF(P(12, 2), P(24, 20)));
        p.drawPath(moon.subtracted(cut));
    }
    else if (name == "settings")
    {
        p.drawEllipse(P(12, 12), 4, 4);
        for (int i = 0; i < 8; ++i)
        {
            p.save();
            p.translate(P(12, 12));
            p.rotate(i * 45);
            p.drawLine(QPointF(0, -7), QPointF(0, -10));
            p.restore();
        }
    }
    else
    {
        // Generic dot so an unknown name never renders as empty space.
        p.setBrush(color);
        p.drawEllipse(P(12, 12), 3, 3);
    }

    p.end();
    return pixmap;
}

inline QIcon icon(const QString &name, const QColor &color, int size = 28)
{
    QIcon result;
    result.addPixmap(draw(name, color, size), QIcon::Normal, QIcon::Off);
    result.addPixmap(draw(name, color, size), QIcon::Normal, QIcon::On);
    result.addPixmap(draw(name, color, size), QIcon::Active, QIcon::Off);
    result.addPixmap(draw(name, color, size), QIcon::Selected, QIcon::On);
    return result;
}

inline QColor foreground()
{
    return QApplication::palette().color(QPalette::WindowText);
}

} // namespace IconPainter
