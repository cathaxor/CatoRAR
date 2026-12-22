#include "ui/themes/ThemeManager.h"
#include "platform/windows/WindowsPlatform.h"

#include <QApplication>
#include <QDialog>
#include <QEvent>
#include <QFont>
#include <QGraphicsOpacityEffect>
#include <QLabel>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QPropertyAnimation>
#include <QSvgRenderer>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QWidget>

namespace catorar::ui {

ThemePalette ThemeManager::current_{};

namespace {
bool useAnimations = true;

class DialogMotion final : public QObject {
public:
    using QObject::QObject;

    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::Show
            && QByteArrayView(watched->metaObject()->className()).startsWith("catorar::ui::")) {
            if (auto* dialog = qobject_cast<QDialog*>(watched)) ThemeManager::reveal(dialog);
        }
        return false;
    }
};
}

bool ThemeManager::animationsEnabled() {
    return useAnimations && WindowsPlatform::allowsClientAnimations();
}

void ThemeManager::reveal(QWidget* widget) {
    if (!widget || !widget->isVisible() || widget->graphicsEffect() || !animationsEnabled()) return;
    auto* fade = new QGraphicsOpacityEffect(widget);
    fade->setOpacity(0.68);
    widget->setGraphicsEffect(fade);
    auto* animation = new QPropertyAnimation(fade, "opacity", fade);
    animation->setStartValue(0.68);
    animation->setEndValue(1.0);
    animation->setDuration(155);
    animation->setEasingCurve(QEasingCurve::OutCubic);
    QObject::connect(animation, &QPropertyAnimation::finished, widget, [widget] {
        widget->setGraphicsEffect(nullptr);
    }, Qt::QueuedConnection);
    animation->start();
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
    if (!accent.isValid()) accent = QColor("#7C5CFC");

    ThemePalette p;
    p.isDark = dark;
    p.accent = accent;
    p.accentHover = dark ? accent.lighter(114) : accent.darker(108);
    p.accentPressed = dark ? accent.darker(115) : accent.darker(120);
    p.success = QColor("#22C55E");
    p.warning = QColor("#F59E0B");
    p.error = QColor("#EF4444");

    if (dark) {
        p.bgMain = QColor("#111019");
        p.bgSidebar = QColor("#171522");
        p.bgSurface = QColor("#1E1B2C");
        p.bgElevated = QColor("#2B2540");
        p.border = QColor("#3B344F");
        p.borderSubtle = QColor("#302943");
        p.textPrimary = QColor("#F7F4FF");
        p.textSecondary = QColor("#B8AECF");
    } else {
        p.bgMain = QColor("#F5F2FC");
        p.bgSidebar = QColor("#EDE8F8");
        p.bgSurface = QColor("#FFFFFF");
        p.bgElevated = QColor("#E8DFF8");
        p.border = QColor("#D1C6E6");
        p.borderSubtle = QColor("#DED5EE");
        p.textPrimary = QColor("#201731");
        p.textSecondary = QColor("#5C526D");
    }
    return p;
}

QString ThemeManager::buildStylesheet(const ThemePalette& p, const AppSettings& settings) {
    const int padV = (settings.density == UiDensity::Compact) ? 4
                   : (settings.density == UiDensity::Comfortable ? 9 : 6);
    const int padH = (settings.density == UiDensity::Compact) ? 8
                   : (settings.density == UiDensity::Comfortable ? 14 : 11);
    const int rowH = (settings.density == UiDensity::Compact) ? 24
                   : (settings.density == UiDensity::Comfortable ? 34 : 28);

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
    border-radius: 13px;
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
    padding-right: 10px;
}
QFrame#HomeHero {
    background: qlineargradient(x1:0, y1:1, x2:1, y2:0, stop:0 %6, stop:1 %17);
    border: 1px solid %9;
    border-radius: 18px;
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
    border-radius: 12px;
}
QFrame#DropZoneCard:hover, QFrame#DropZoneCard[dragActive="true"] {
    background-color: %15;
    border-color: %7;
}
QMenuBar {
    background-color: %4;
    border-bottom: 1px solid %5;
    padding: 2px 6px;
}
QMenuBar::item {
    background: transparent;
    padding: 5px 10px;
    border-radius: 6px;
}
QMenuBar::item:selected {
    background-color: %8;
}
QMenu {
    background-color: %6;
    border: 1px solid %9;
    border-radius: 8px;
    padding: 5px;
}
QMenu::item {
    padding: 6px 22px 6px 12px;
    border-radius: 6px;
}
QMenu::item:selected {
    background-color: %15;
    color: %2;
}
QMenu::separator {
    height: 1px;
    background: %5;
    margin: 4px 8px;
}
QToolBar {
    background-color: %6;
    border: none;
    border-bottom: 1px solid %5;
    spacing: 3px;
    padding: 8px 14px;
}
QToolBar::separator {
    background-color: %5;
    width: 1px;
    margin: 4px 5px;
}
QToolButton {
    background: transparent;
    border: 1px solid transparent;
    border-radius: 8px;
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
    border-radius: 8px;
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
    border-radius: 8px;
    padding: 5px 10px;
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
    width: 24px;
}
QComboBox::down-arrow {
    image: url(:/icons/chevron-down.svg);
    width: 14px;
    height: 14px;
}
QTabWidget::pane {
    border: none;
    background: %3;
}
QTabBar::tab {
    background-color: transparent;
    color: %12;
    border: 1px solid transparent;
    border-radius: 8px;
    padding: 7px 12px;
    margin-right: 4px;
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
    background-color: #514766;
    border-radius: 4px;
    width: 15px;
    height: 15px;
}
QTabBar::close-button:hover {
    background-color: %7;
}
QDialog#ArchiveInfoDialog QFrame[infoCard="true"] {
    background-color: %6;
    border: 1px solid %5;
    border-radius: 12px;
}
QDialog#ArchiveInfoDialog QLabel[infoIcon="true"] {
    background-color: %15;
    border: 1px solid %17;
    border-radius: 10px;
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
    border-radius: 8px;
    outline: none;
    alternate-background-color: %4;
    gridline-color: %5;
}
QTreeView::item, QTableView::item, QListWidget::item {
    min-height: %16px;
    padding: 2px 6px;
    border-radius: 5px;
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
    padding: 6px 10px;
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
    padding: 3px 6px;
}
QProgressBar {
    background-color: %8;
    border: 1px solid %9;
    border-radius: 6px;
    text-align: center;
    height: 18px;
    color: %2;
}
QProgressBar::chunk {
    background-color: %7;
    border-radius: 5px;
}
QScrollBar:vertical {
    background: transparent;
    width: 10px;
    margin: 2px;
}
QScrollBar::handle:vertical {
    background: %9;
    border-radius: 5px;
    min-height: 28px;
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
    height: 10px;
    margin: 2px;
}
QScrollBar::handle:horizontal {
    background: %9;
    border-radius: 5px;
    min-width: 28px;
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
    border-radius: 11px;
    margin-top: 10px;
    padding-top: 10px;
    font-weight: 600;
}
QGroupBox::title {
    subcontrol-origin: margin;
    left: 12px;
    padding: 0 6px;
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
                      .arg(padH + 4)
                      .arg(p.accentHover.name())
                      .arg(accentRgba18)
                      .arg(rowH)
                      .arg(accentRgba32)
                      .arg(settings.fontSizePt + 8)
                      .arg(settings.fontSizePt + 5)
                      .arg(settings.fontSizePt + 2)
                      .arg(settings.fontSizePt + 19);
    return qss;
}

void ThemeManager::apply(QApplication* app, QWidget* mainWindow, const AppSettings& settings) {
    current_ = resolvePalette(settings);
    useAnimations = settings.enableAnimations;

    if (app) {
        if (!app->property("catorarDialogMotion").toBool()) {
            app->installEventFilter(new DialogMotion(app));
            app->setProperty("catorarDialogMotion", true);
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
    return QIcon(pm);
}

QIcon ThemeManager::logoIcon() {
    return QIcon(":/branding/catorar-mark.png");
}

const ThemePalette& ThemeManager::currentPalette() {
    return current_;
}

} // namespace catorar::ui
