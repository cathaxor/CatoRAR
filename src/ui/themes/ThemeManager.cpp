#include "ui/themes/ThemeManager.h"
#include "platform/windows/WindowsPlatform.h"

#include <QAbstractScrollArea>
#include <QApplication>
#include <QDialog>
#include <QEvent>
#include <QFont>
#include <QHash>
#include <QLabel>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QPointer>
#include <QProgressBar>
#include <QPropertyAnimation>
#include <QScrollBar>
#include <QSvgRenderer>
#include <QTabWidget>
#include <QVariantAnimation>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QWidget>
#include <algorithm>

namespace catorar::ui {

ThemePalette ThemeManager::current_{};

namespace {
bool useAnimations = true;
QHash<QString, QIcon> g_iconCache;
QIcon g_logoIcon;

// GPU-composited DWM windowOpacity fade-in for dialogs & windows (zero offscreen widget stutter)
class WindowMotionFilter final : public QObject {
public:
    using QObject::QObject;

    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::Show && ThemeManager::animationsEnabled()) {
            if (auto* w = qobject_cast<QWidget*>(watched); w && w->isWindow()) {
                const QByteArrayView cls(w->metaObject()->className());
                if (cls.startsWith("catorar::ui::")) {
                    ThemeManager::animateWindowOpen(w);
                }
            }
        }
        return false;
    }
};

// Lightweight 60 FPS interpolated mouse-wheel scrolling for scroll areas & item views
class SmoothScrollFilter final : public QObject {
public:
    explicit SmoothScrollFilter(QAbstractScrollArea* area)
        : QObject(area), area_(area) {
        anim_ = new QVariantAnimation(this);
        anim_->setDuration(155);
        anim_->setEasingCurve(QEasingCurve::OutCubic);
        connect(anim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
            if (area_ && area_->verticalScrollBar()) {
                area_->verticalScrollBar()->setValue(v.toInt());
            }
        });
    }

    bool eventFilter(QObject* /*watched*/, QEvent* event) override {
        if (!area_ || !ThemeManager::animationsEnabled()) return false;
        if (event->type() == QEvent::Wheel) {
            auto* we = static_cast<QWheelEvent*>(event);
            if (we->modifiers() != Qt::NoModifier) return false;
            auto* sb = area_->verticalScrollBar();
            if (!sb || sb->maximum() <= sb->minimum()) return false;

            const int dy = we->angleDelta().y();
            if (dy == 0) return false;

            const int step = std::max(36, sb->singleStep() * 3);
            const int deltaPx = -(dy * step) / 120;
            const int base = (anim_->state() == QAbstractAnimation::Running)
                                 ? anim_->endValue().toInt()
                                 : sb->value();
            const int target = std::clamp(base + deltaPx, sb->minimum(), sb->maximum());
            if (target == sb->value() && anim_->state() != QAbstractAnimation::Running) {
                return false;
            }
            anim_->stop();
            anim_->setStartValue(sb->value());
            anim_->setEndValue(target);
            anim_->start();
            we->accept();
            return true;
        }
        if (event->type() == QEvent::MouseButtonPress) {
            anim_->stop();
        }
        return false;
    }

private:
    QPointer<QAbstractScrollArea> area_;
    QVariantAnimation* anim_ = nullptr;
};
}

bool ThemeManager::animationsEnabled() {
    return useAnimations && WindowsPlatform::allowsClientAnimations();
}

void ThemeManager::reveal(QWidget* /*widget*/) {
    // Avoid software QGraphicsOpacityEffect on child widgets; use GPU windowOpacity & slide animations instead.
}

void ThemeManager::animateWindowOpen(QWidget* window) {
    if (!window || !animationsEnabled()) return;
    if (window->property("catorarWinAnimRunning").toBool()) return;
    window->setProperty("catorarWinAnimRunning", true);
    window->setWindowOpacity(0.0);
    auto* anim = new QPropertyAnimation(window, "windowOpacity", window);
    anim->setStartValue(0.0);
    anim->setEndValue(1.0);
    anim->setDuration(145);
    anim->setEasingCurve(QEasingCurve::OutCubic);
    QPointer<QWidget> guard(window);
    QObject::connect(anim, &QPropertyAnimation::finished, window, [guard] {
        if (guard) {
            guard->setWindowOpacity(1.0);
            guard->setProperty("catorarWinAnimRunning", false);
        }
    });
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}

void ThemeManager::animatePanelVisible(QWidget* panel, bool show, int minW, int maxW, int targetW) {
    if (!panel) return;
    if (!animationsEnabled()) {
        panel->setMinimumWidth(minW);
        panel->setMaximumWidth(maxW);
        panel->setVisible(show);
        return;
    }

    if (auto* prev = panel->findChild<QVariantAnimation*>(QStringLiteral("catorarPanelAnim"))) {
        prev->stop();
        prev->deleteLater();
    }

    const int startW = show ? (panel->isVisible() ? panel->width() : 0) : panel->width();
    const int endW = show ? std::clamp(targetW, minW, maxW) : 0;

    if (show && !panel->isVisible()) {
        panel->setMinimumWidth(0);
        panel->setMaximumWidth(0);
        panel->show();
    } else if (!show && !panel->isVisible()) {
        return;
    }

    panel->setMinimumWidth(0);
    auto* anim = new QVariantAnimation(panel);
    anim->setObjectName(QStringLiteral("catorarPanelAnim"));
    anim->setStartValue(startW);
    anim->setEndValue(endW);
    anim->setDuration(165);
    anim->setEasingCurve(QEasingCurve::OutCubic);

    QPointer<QWidget> guard(panel);
    QObject::connect(anim, &QVariantAnimation::valueChanged, panel, [guard](const QVariant& v) {
        if (guard) guard->setMaximumWidth(std::max(0, v.toInt()));
    });
    QObject::connect(anim, &QVariantAnimation::finished, panel, [guard, show, minW, maxW] {
        if (!guard) return;
        if (show) {
            guard->setMinimumWidth(minW);
            guard->setMaximumWidth(maxW);
        } else {
            guard->hide();
            guard->setMinimumWidth(minW);
            guard->setMaximumWidth(maxW);
        }
    });
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}

void ThemeManager::animateProgressBar(QProgressBar* bar, int targetValue) {
    if (!bar) return;
    const int clamped = std::clamp(targetValue, bar->minimum(), bar->maximum());
    if (!animationsEnabled() || bar->maximum() <= bar->minimum() || std::abs(clamped - bar->value()) <= 1) {
        bar->setValue(clamped);
        return;
    }
    auto* anim = bar->findChild<QVariantAnimation*>(QStringLiteral("catorarBarAnim"));
    if (!anim) {
        anim = new QVariantAnimation(bar);
        anim->setObjectName(QStringLiteral("catorarBarAnim"));
        anim->setDuration(120);
        anim->setEasingCurve(QEasingCurve::OutCubic);
        QPointer<QProgressBar> guard(bar);
        QObject::connect(anim, &QVariantAnimation::valueChanged, bar, [guard](const QVariant& v) {
            if (guard) guard->setValue(v.toInt());
        });
    }
    anim->stop();
    anim->setStartValue(bar->value());
    anim->setEndValue(clamped);
    anim->start();
}

void ThemeManager::enableSmoothScrolling(QAbstractScrollArea* area) {
    if (!area || !area->viewport() || area->property("catorarSmoothScroll").toBool()) return;
    area->setProperty("catorarSmoothScroll", true);
    auto* filter = new SmoothScrollFilter(area);
    area->viewport()->installEventFilter(filter);
}

void ThemeManager::addDialogHeading(QVBoxLayout* layout, const QString& title, const QString& subtitle) {
    auto* heading = new QLabel(title, layout->parentWidget());
    heading->setProperty("typeRole", "dialogTitle");
    heading->setWordWrap(true);
    layout->addWidget(heading);
    if (subtitle.isEmpty()) return;
    auto* detail = new QLabel(subtitle, layout->parentWidget());
    detail->setTextFormat(Qt::PlainText);
    detail->setProperty("secondary", true);
    detail->setWordWrap(true);
    layout->addWidget(detail);
}

ThemePalette ThemeManager::resolvePalette(const AppSettings& settings) {
    bool dark = true;
    if (settings.themeMode == ThemeMode::Light) dark = false;
    else if (settings.themeMode == ThemeMode::System) dark = WindowsPlatform::isSystemDarkTheme();

    QColor accent(QString::fromStdString(
        settings.useSystemAccentColor ? WindowsPlatform::systemAccentColorHex() : settings.accentColorHex));
    if (!accent.isValid()) accent = QColor("#3B82F6");

    ThemePalette p;
    p.isDark = dark;
    p.accent = accent;
    p.accentHover = dark ? accent.lighter(115) : accent.darker(108);
    p.accentPressed = dark ? accent.darker(115) : accent.darker(120);
    p.success = QColor("#22C55E");
    p.warning = QColor("#F59E0B");
    p.error = QColor("#EF4444");

    if (dark) {
        p.bgMain = QColor("#0B1120");
        p.bgSidebar = QColor("#0F172A");
        p.bgSurface = QColor("#152036");
        p.bgElevated = QColor("#1E2E4C");
        p.border = QColor("#2C436B");
        p.borderSubtle = QColor("#1E3050");
        p.textPrimary = QColor("#F0F6FF");
        p.textSecondary = QColor("#93AACB");
    } else {
        p.bgMain = QColor("#F0F6FE");
        p.bgSidebar = QColor("#E4EEFC");
        p.bgSurface = QColor("#FFFFFF");
        p.bgElevated = QColor("#D8E8FC");
        p.border = QColor("#B8D2F4");
        p.borderSubtle = QColor("#CFE1F8");
        p.textPrimary = QColor("#0E1B33");
        p.textSecondary = QColor("#4B6384");
    }
    return p;
}

QString ThemeManager::buildStylesheet(const ThemePalette& p, const AppSettings& settings) {
    const int padV = (settings.density == UiDensity::Compact) ? 3
                   : (settings.density == UiDensity::Comfortable ? 7 : 5);
    const int padH = (settings.density == UiDensity::Compact) ? 7
                   : (settings.density == UiDensity::Comfortable ? 12 : 9);
    const int rowH = (settings.density == UiDensity::Compact) ? 21
                   : (settings.density == UiDensity::Comfortable ? 30 : 25);

    const QString accentRgba18 = QString("rgba(%1,%2,%3,0.18)")
                                     .arg(p.accent.red()).arg(p.accent.green()).arg(p.accent.blue());
    const QString accentRgba32 = QString("rgba(%1,%2,%3,0.32)")
                                     .arg(p.accent.red()).arg(p.accent.green()).arg(p.accent.blue());

    QString qss = QString(R"(
* {
    font-family: "Segoe UI Variable Text", "Segoe UI", "Nirmala UI", sans-serif;
    font-size: %1pt;
    color: %2;
}
QMainWindow, QDialog {
    background-color: %3;
}
QWidget#SidebarContainer, QWidget#NavBarCard, QWidget#PreviewCard, QFrame#DashCard {
    background-color: %6;
    border: 1px solid %5;
    border-radius: 9px;
}
QLabel[typeRole="hero"] {
    font-size: %21pt;
    font-weight: 700;
}
QLabel[typeRole="dialogTitle"] {
    font-size: %18pt;
    font-weight: 700;
}
QLabel[typeRole="section"] {
    font-size: %20pt;
    font-weight: 600;
}
QLabel#BrandTitle {
    font-size: %19pt;
    font-weight: 700;
    padding-right: 6px;
}
QFrame#HomeHero {
    background: qlineargradient(x1:0, y1:1, x2:1, y2:0, stop:0 %6, stop:1 %17);
    border: 1px solid %9;
    border-radius: 12px;
}
QListWidget[quietList="true"] {
    background: transparent;
    border: none;
}
QScrollArea[workspaceScroll="true"] {
    background: transparent;
}
QFrame#DropZoneCard {
    background-color: %4;
    border: 1px dashed %9;
    border-radius: 9px;
}
QFrame#DropZoneCard:hover, QFrame#DropZoneCard[dragActive="true"] {
    background-color: %15;
    border-color: %7;
}
QMenuBar {
    background-color: %4;
    border-bottom: 1px solid %5;
    padding: 1px 4px;
}
QMenuBar::item {
    background: transparent;
    padding: 3px 8px;
    border-radius: 5px;
}
QMenuBar::item:selected {
    background-color: %8;
}
QMenu {
    background-color: %6;
    border: 1px solid %9;
    border-radius: 7px;
    padding: 4px;
}
QMenu::item {
    padding: 4px 18px 4px 10px;
    border-radius: 5px;
}
QMenu::item:selected {
    background-color: %15;
    color: %2;
}
QMenu::separator {
    height: 1px;
    background: %5;
    margin: 3px 6px;
}
QToolBar {
    background-color: %6;
    border: none;
    border-bottom: 1px solid %5;
    spacing: 2px;
    padding: 4px 8px;
}
QToolBar::separator {
    background-color: %5;
    width: 1px;
    margin: 3px 4px;
}
QToolButton {
    background: transparent;
    border: 1px solid transparent;
    border-radius: 6px;
    padding: %10px %11px;
    font-weight: 500;
}
QToolButton:hover {
    background-color: %8;
    border: 1px solid %9;
}
QToolButton:pressed, QToolButton:checked {
    background-color: %15;
    border: 1px solid %7;
}
QToolButton:disabled {
    color: %12;
}
QPushButton {
    background-color: %8;
    border: 1px solid %9;
    border-radius: 6px;
    padding: %10px %13px;
    font-weight: 500;
}
QPushButton:hover {
    background-color: %6;
    border-color: %7;
}
QPushButton:pressed {
    background-color: %15;
}
QPushButton:focus, QToolButton:focus {
    border-color: %7;
}
QPushButton:disabled {
    color: %12;
    background-color: %4;
    border-color: %5;
}
QPushButton[navControl="true"] {
    padding: 0;
}
QPushButton[accent="true"] {
    background-color: %7;
    color: #FFFFFF;
    border: 1px solid %7;
    font-weight: 600;
}
QPushButton[accent="true"]:hover {
    background-color: %14;
    border-color: %14;
}
QPushButton[danger="true"] {
    background-color: #EF4444;
    color: #FFFFFF;
    border: 1px solid #EF4444;
}
QLineEdit, QComboBox, QSpinBox, QPlainTextEdit, QTextEdit {
    background-color: %6;
    border: 1px solid %9;
    border-radius: 6px;
    padding: 3px 8px;
    selection-background-color: %7;
    selection-color: #FFFFFF;
}
QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QPlainTextEdit:focus {
    border: 1px solid %7;
}
QPlainTextEdit[codeView="true"] {
    font-family: "Cascadia Mono", "Consolas", monospace;
}
QComboBox::drop-down {
    border: none;
    width: 20px;
}
QComboBox::down-arrow {
    image: url(:/icons/chevron-down.svg);
    width: 12px;
    height: 12px;
}
QTabWidget::pane {
    border: none;
    background: %3;
}
QTabBar::tab {
    background-color: transparent;
    color: %12;
    border: 1px solid transparent;
    border-radius: 6px;
    padding: 4px 10px;
    margin-right: 3px;
}
QTabBar::tab:selected {
    background-color: %15;
    color: %2;
    border-color: %7;
    font-weight: 600;
}
QTabBar::tab:hover:!selected {
    background-color: %8;
    color: %2;
}
QTabBar::close-button {
    image: url(:/icons/close.svg);
    background-color: transparent;
    border-radius: 4px;
    width: 12px;
    height: 12px;
    padding: 1px;
}
QTabBar::close-button:hover {
    background-color: %17;
}
QDialog#ArchiveInfoDialog QFrame[infoCard="true"] {
    background-color: %6;
    border: 1px solid %5;
    border-radius: 9px;
}
QDialog#ArchiveInfoDialog QLabel[infoIcon="true"] {
    background-color: %15;
    border: 1px solid %17;
    border-radius: 8px;
}
QDialog#ArchiveInfoDialog QLabel[infoRole="title"] {
    font-size: %18pt;
    font-weight: 700;
}
QDialog#ArchiveInfoDialog QLabel[infoRole="metric"] {
    font-size: %19pt;
    font-weight: 700;
}
QDialog#ArchiveInfoDialog QLabel[infoRole="heading"] {
    font-size: %20pt;
    font-weight: 600;
}
QDialog#ArchiveInfoDialog QFrame#ArchiveInfoDivider {
    border: none;
    background-color: %5;
}
QTreeView, QTableView, QListView, QListWidget {
    background-color: %6;
    border: 1px solid %5;
    border-radius: 7px;
    outline: none;
    alternate-background-color: %4;
    gridline-color: %5;
}
QTreeView::item, QTableView::item, QListWidget::item {
    min-height: %16px;
    padding: 1px 5px;
    border-radius: 4px;
}
QTreeView#FileDetails::item {
    border-radius: 0;
}
QTreeView::item:selected, QTableView::item:selected, QListWidget::item:selected {
    background-color: %17;
    color: %2;
}
QTreeView::item:hover:!selected, QTableView::item:hover:!selected, QListWidget::item:hover:!selected {
    background-color: %8;
}
QHeaderView::section {
    background-color: %4;
    color: %12;
    border: none;
    border-right: 1px solid %5;
    border-bottom: 1px solid %5;
    padding: 4px 8px;
    font-weight: 600;
}
QStatusBar {
    background-color: %6;
    border-top: 1px solid %5;
    color: %12;
}
QStatusBar::item {
    border: none;
}
QStatusBar QLabel {
    color: %12;
    padding: 1px 5px;
}
QProgressBar {
    background-color: %8;
    border: 1px solid %9;
    border-radius: 5px;
    text-align: center;
    height: 15px;
    color: %2;
}
QProgressBar::chunk {
    background-color: %7;
    border-radius: 4px;
}
QScrollBar:vertical {
    background: transparent;
    width: 8px;
    margin: 2px;
}
QScrollBar::handle:vertical {
    background: %9;
    border-radius: 4px;
    min-height: 24px;
}
QScrollBar::handle:vertical:hover {
    background: %12;
}
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical,
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {
    height: 0px;
    width: 0px;
}
QScrollBar::add-page, QScrollBar::sub-page {
    background: transparent;
}
QScrollBar:horizontal {
    background: transparent;
    height: 8px;
    margin: 2px;
}
QScrollBar::handle:horizontal {
    background: %9;
    border-radius: 4px;
    min-width: 24px;
}
QSplitter::handle {
    background: transparent;
}
QSplitter::handle:hover {
    background: %17;
}
QGroupBox {
    background-color: %4;
    border: 1px solid %5;
    border-radius: 8px;
    margin-top: 8px;
    padding-top: 8px;
    font-weight: 600;
}
QGroupBox::title {
    subcontrol-origin: margin;
    left: 10px;
    padding: 0 5px;
    color: %12;
}
QLabel[secondary="true"] {
    color: %12;
}
QLabel[badge="success"] {
    color: #22C55E;
    font-weight: 600;
}
QLabel[badge="warning"] {
    color: #F59E0B;
    font-weight: 600;
}
QLabel[badge="error"] {
    color: #EF4444;
    font-weight: 600;
}
)")
                      .arg(settings.fontSizePt)
                      .arg(p.textPrimary.name())
                      .arg(p.bgMain.name())
                      .arg(p.bgSidebar.name())
                      .arg(p.borderSubtle.name())
                      .arg(p.bgSurface.name())
                      .arg(p.accent.name())
                      .arg(p.bgElevated.name())
                      .arg(p.border.name())
                      .arg(padV)
                      .arg(padH)
                      .arg(p.textSecondary.name())
                      .arg(padH + 3)
                      .arg(p.accentHover.name())
                      .arg(accentRgba18)
                      .arg(rowH)
                      .arg(accentRgba32)
                      .arg(settings.fontSizePt + 5)
                      .arg(settings.fontSizePt + 2)
                      .arg(settings.fontSizePt + 1)
                      .arg(settings.fontSizePt + 8);
    return qss;
}

void ThemeManager::apply(QApplication* app, QWidget* mainWindow, const AppSettings& settings) {
    current_ = resolvePalette(settings);
    useAnimations = settings.enableAnimations;

    if (app) {
        if (!app->property("catorarWindowMotion").toBool()) {
            app->installEventFilter(new WindowMotionFilter(app));
            app->setProperty("catorarWindowMotion", true);
        }
        QPalette pal;
        pal.setColor(QPalette::Window, current_.bgMain);
        pal.setColor(QPalette::WindowText, current_.textPrimary);
        pal.setColor(QPalette::Base, current_.bgSurface);
        pal.setColor(QPalette::AlternateBase, current_.bgSidebar);
        pal.setColor(QPalette::Text, current_.textPrimary);
        pal.setColor(QPalette::Button, current_.bgElevated);
        pal.setColor(QPalette::ButtonText, current_.textPrimary);
        pal.setColor(QPalette::Highlight, current_.accent);
        pal.setColor(QPalette::HighlightedText, Qt::white);
        pal.setColor(QPalette::PlaceholderText, current_.textSecondary);
        app->setPalette(pal);
        app->setStyleSheet(buildStylesheet(current_, settings));
    }

    if (mainWindow) {
        WindowsPlatform::applyWindowBackdrop(
            reinterpret_cast<void*>(mainWindow->winId()),
            current_.isDark,
            settings.enableMicaBackdrop);
    }
}

QIcon ThemeManager::icon(const QString& name, const QColor& tint, int sizePx) {
    const QString key = QString("%1|%2|%3").arg(name).arg(tint.rgba(), 0, 16).arg(sizePx);
    if (auto it = g_iconCache.constFind(key); it != g_iconCache.constEnd()) {
        return *it;
    }

    const QString path = QString(":/icons/%1.svg").arg(name);
    QSvgRenderer renderer(path);
    if (!renderer.isValid()) return QIcon();

    const int renderPx = sizePx * 2; // 2x HiDPI crispness
    QPixmap pm(renderPx, renderPx);
    pm.fill(Qt::transparent);
    {
        QPainter painter(&pm);
        painter.setRenderHint(QPainter::Antialiasing, true);
        renderer.render(&painter);
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(pm.rect(), tint);
    }
    pm.setDevicePixelRatio(2.0);
    QIcon ic(pm);
    g_iconCache.insert(key, ic);
    return ic;
}

QIcon ThemeManager::logoIcon() {
    if (!g_logoIcon.isNull()) return g_logoIcon;
    QSvgRenderer renderer(QStringLiteral(":/branding/catorar-logo.svg"));
    if (renderer.isValid()) {
        for (int sz : {16, 24, 32, 48, 64, 128}) {
            const int px = sz * 2;
            QPixmap pm(px, px);
            pm.fill(Qt::transparent);
            QPainter painter(&pm);
            painter.setRenderHint(QPainter::Antialiasing, true);
            renderer.render(&painter);
            painter.end();
            pm.setDevicePixelRatio(2.0);
            g_logoIcon.addPixmap(pm);
        }
    }
    return g_logoIcon;
}

const ThemePalette& ThemeManager::currentPalette() {
    return current_;
}

} // namespace catorar::ui
