#pragma once

#include "settings/AppSettings.h"

#include <QColor>
#include <QIcon>
#include <QString>

class QAbstractScrollArea;
class QApplication;
class QProgressBar;
class QWidget;
class QVBoxLayout;

namespace catorar::ui {

struct ThemePalette {
    bool isDark = true;
    QColor bgMain;
    QColor bgSidebar;
    QColor bgSurface;
    QColor bgElevated;
    QColor border;
    QColor borderSubtle;
    QColor accent;
    QColor accentHover;
    QColor accentPressed;
    QColor textPrimary;
    QColor textSecondary;
    QColor success;
    QColor warning;
    QColor error;
};

class ThemeManager {
public:
    static ThemePalette resolvePalette(const AppSettings& settings);
    static QString buildStylesheet(const ThemePalette& p, const AppSettings& settings);
    static void apply(QApplication* app, QWidget* mainWindow, const AppSettings& settings);
    static bool animationsEnabled();
    static void reveal(QWidget* widget);
    static void animateWindowOpen(QWidget* window);
    static void animatePanelVisible(QWidget* panel, bool show, int minW, int maxW, int targetW);
    static void animateProgressBar(QProgressBar* bar, int targetValue);
    static void enableSmoothScrolling(QAbstractScrollArea* area);
    static void addDialogHeading(QVBoxLayout* layout, const QString& title, const QString& subtitle = {});

    // Render crisp HiDPI tinted SVG icon from embedded :/icons/<name>.svg
    static QIcon icon(const QString& name, const QColor& tint, int sizePx = 20);
    static QIcon logoIcon();

    static const ThemePalette& currentPalette();

private:
    static ThemePalette current_;
};

} // namespace catorar::ui
