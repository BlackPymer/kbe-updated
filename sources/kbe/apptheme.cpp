/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "apptheme.h"
#include "config.h"

#include <QApplication>
#include <QEvent>
#include <QFile>
#include <QPalette>
#include <QSettings>
#include <QStyleFactory>
#include <QTextStream>

namespace {

struct ThemeColors
{
    QColor background;
    QColor panel;
    QColor text;
    QColor muted;
    QColor border;
    QColor hover;
    QColor accent;
    QColor accentSoft;
    QColor grid;
    QColor nodeFill;
};

const ThemeColors &colorsFor(AppTheme::Theme theme)
{
    static const ThemeColors light = {
        QColor("#f5f7fb"),  // background
        QColor("#ffffff"),  // panel
        QColor("#1e293b"),  // text
        QColor("#64748b"),  // muted
        QColor("#dbe3ef"),  // border
        QColor("#eef3fb"),  // hover
        QColor("#2f6fed"),  // accent
        QColor("#e6efff"),  // accent soft
        QColor("#e2e8f2"),  // grid
        QColor("#ffffff")   // node fill
    };

    static const ThemeColors dark = {
        QColor("#0f172a"),
        QColor("#172033"),
        QColor("#e2e8f0"),
        QColor("#94a3b8"),
        QColor("#263449"),
        QColor("#1e2b44"),
        QColor("#6aa6ff"),
        QColor("#1d3557"),
        QColor("#1b2740"),
        QColor("#f8fafc")
    };

    return theme == AppTheme::Dark ? dark : light;
}

QString colorHex(const QColor &color)
{
    return color.name(QColor::HexRgb);
}

QString buildStyleSheet(AppTheme::Theme theme)
{
    const ThemeColors &c = colorsFor(theme);

    QFile file(":/media/stylesheets/kbe.qss");
    QString qss;
    if (file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        QTextStream stream(&file);
        stream.setCodec("UTF-8");
        qss = stream.readAll();
    }

    qss.replace("@BG@", colorHex(c.background));
    qss.replace("@PANEL@", colorHex(c.panel));
    qss.replace("@TEXT@", colorHex(c.text));
    qss.replace("@MUTED@", colorHex(c.muted));
    qss.replace("@BORDER@", colorHex(c.border));
    qss.replace("@HOVER@", colorHex(c.hover));
    qss.replace("@ACCENT@", colorHex(c.accent));
    qss.replace("@ACCENT_SOFT@", colorHex(c.accentSoft));
    qss.replace("@GRID@", colorHex(c.grid));
    qss.replace("@NODE_FILL@", colorHex(c.nodeFill));

    return qss;
}

QPalette buildPalette(AppTheme::Theme theme)
{
    const ThemeColors &c = colorsFor(theme);
    QPalette p;

    p.setColor(QPalette::Window, c.background);
    p.setColor(QPalette::WindowText, c.text);
    p.setColor(QPalette::Base, c.panel);
    p.setColor(QPalette::AlternateBase, c.hover);
    p.setColor(QPalette::ToolTipBase, c.panel);
    p.setColor(QPalette::ToolTipText, c.text);
    p.setColor(QPalette::Text, c.text);
    p.setColor(QPalette::Button, c.panel);
    p.setColor(QPalette::ButtonText, c.text);
    p.setColor(QPalette::BrightText, QColor("#ffffff"));
    p.setColor(QPalette::Link, c.accent);
    p.setColor(QPalette::Highlight, c.accent);
    p.setColor(QPalette::HighlightedText, QColor("#ffffff"));
    // "Mid" is used by the UI as secondary/muted text (palette(mid) in
    // stylesheets); keep it readable.  "Midlight" is the grid color.
    p.setColor(QPalette::Mid, c.muted);
    p.setColor(QPalette::Midlight, c.border);
    p.setColor(QPalette::Dark, c.text);
    p.setColor(QPalette::Light, c.panel.lighter(120));
    p.setColor(QPalette::Disabled, QPalette::Text, c.muted);
    p.setColor(QPalette::Disabled, QPalette::ButtonText, c.muted);
    p.setColor(QPalette::Disabled, QPalette::WindowText, c.muted);
    return p;
}

} // namespace

AppTheme::Theme AppTheme::currentTheme()
{
    QSettings settings;
    return settings.value(Config::settingsTheme, int(Light)).toInt() == int(Dark)
            ? Dark : Light;
}

bool AppTheme::isDark()
{
    return currentTheme() == Dark;
}

void AppTheme::setTheme(Theme theme)
{
    QSettings settings;
    settings.setValue(Config::settingsTheme, int(theme));
    apply(theme);
}

void AppTheme::applySavedTheme()
{
    apply(currentTheme());
}

void AppTheme::apply(Theme theme)
{
    if (!qApp)
        return;

    qApp->setStyle(QStyleFactory::create("Fusion"));
    qApp->setPalette(buildPalette(theme));
    qApp->setStyleSheet(buildStyleSheet(theme));

    // Make sure plugin widgets also receive the new palette immediately.
    QEvent event(QEvent::PaletteChange);
    QApplication::sendEvent(qApp, &event);
}

QColor AppTheme::accent()
{
    return colorsFor(currentTheme()).accent;
}

QColor AppTheme::background()
{
    return colorsFor(currentTheme()).background;
}

QColor AppTheme::panel()
{
    return colorsFor(currentTheme()).panel;
}

QColor AppTheme::text()
{
    return colorsFor(currentTheme()).text;
}

QColor AppTheme::mutedText()
{
    return colorsFor(currentTheme()).muted;
}

QColor AppTheme::border()
{
    return colorsFor(currentTheme()).border;
}

QColor AppTheme::grid()
{
    return colorsFor(currentTheme()).grid;
}

QColor AppTheme::nodeFill()
{
    return colorsFor(currentTheme()).nodeFill;
}

QString AppTheme::name(Theme theme)
{
    return theme == Dark ? QObject::tr("Dark") : QObject::tr("Light");
}
