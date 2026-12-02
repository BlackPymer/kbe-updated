/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#pragma once

#include <QColor>
#include <QString>

class QApplication;

/*!
 * Small application-wide theme manager.
 *
 * KBE used to rely on the platform default look.  The theme manager applies
 * a consistent Fusion palette plus a stylesheet that is shared by the main
 * window and by editor plugins (stylesheets are application-wide in Qt).
 */
class AppTheme
{
public:
    enum Theme
    {
        Light = 0,
        Dark
    };

    static Theme currentTheme();
    static bool isDark();
    static void setTheme(Theme theme);
    static void applySavedTheme();

    static QColor accent();
    static QColor background();
    static QColor panel();
    static QColor text();
    static QColor mutedText();
    static QColor border();
    static QColor grid();
    static QColor nodeFill();

    static QString name(Theme theme);

private:
    static void apply(Theme theme);
};
