#include "ui/widgets/HomeDashboardWidget.h"
#include "core/FormatDetector.h"
#include "ui/themes/ThemeManager.h"

#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QMimeData>
#include <QPushButton>
#include <QScrollArea>
#include <QStyle>
#include <QUrl>
#include <QVBoxLayout>

namespace catorar::ui {

HomeDashboardWidget::HomeDashboardWidget(QWidget* parent) : QWidget(parent) {
    setAcceptDrops(true);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);

    auto* scroll = new QScrollArea(this);
    scroll->setProperty("workspaceScroll", true);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    ThemeManager::enableSmoothScrolling(scroll);
    outer->addWidget(scroll);

    auto* canvas = new QWidget(scroll);
    scroll->setWidget(canvas);

    auto* centerRow = new QHBoxLayout(canvas);
    centerRow->setContentsMargins(24, 24, 24, 18);
    centerRow->addStretch(1);

    auto* content = new QWidget(canvas);
    content->setMaximumWidth(640);
    content->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    centerRow->addWidget(content, 10);
    centerRow->addStretch(1);

    auto* root = new QVBoxLayout(content);
    root->setContentsMargins(0, 4, 0, 0);
    root->setSpacing(18);

    // 1. Minimal Zen Brand Header
    auto* heroCard = new QFrame(content);
    heroCard->setObjectName("HomeHero");
    auto* hero = new QHBoxLayout(heroCard);
    hero->setContentsMargins(0, 0, 0, 0);
    hero->setSpacing(16);

    auto* logo = new QLabel(heroCard);
    const QPixmap logoPm = QPixmap(QStringLiteral(":/branding/catorar-128.png"))
                               .scaled(68 * devicePixelRatioF(), 68 * devicePixelRatioF(),
                                       Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QPixmap hidpiLogo = logoPm;
    hidpiLogo.setDevicePixelRatio(devicePixelRatioF());
    logo->setPixmap(hidpiLogo);
    logo->setFixedSize(70, 70);
    logo->setAlignment(Qt::AlignCenter);
    hero->addWidget(logo, 0, Qt::AlignVCenter);

    auto* titleBox = new QVBoxLayout();
    titleBox->setSpacing(2);
    auto* title = new QLabel(tr("CatoRAR"), heroCard);
    title->setProperty("typeRole", "hero");
    auto* subtitle = new QLabel(tr("Minimal, memory-safe Rust archive manager for Windows"), heroCard);
    subtitle->setProperty("secondary", true);
    subtitle->setWordWrap(true);
    titleBox->addWidget(title);
    titleBox->addWidget(subtitle);
    hero->addLayout(titleBox, 1);
    root->addWidget(heroCard);

    // 2. Single Compact Action Pill Row
    auto* actionRow = new QHBoxLayout();
    actionRow->setSpacing(8);
    auto* openBtn = new QPushButton(tr("Open Archive"), content);
    openBtn->setProperty("accent", true);
    openBtn->setProperty("pill", true);
    auto* createBtn = new QPushButton(tr("Create"), content);
    createBtn->setProperty("pill", true);
    auto* extractBtn = new QPushButton(tr("Quick Extract"), content);
    extractBtn->setProperty("pill", true);
    auto* settingsBtn = new QPushButton(tr("Settings"), content);
    settingsBtn->setProperty("pill", true);
    actionRow->addWidget(openBtn);
    actionRow->addWidget(createBtn);
    actionRow->addWidget(extractBtn);
    actionRow->addWidget(settingsBtn);
    actionRow->addStretch(1);
    root->addLayout(actionRow);

    connect(openBtn, &QPushButton::clicked, this, &HomeDashboardWidget::openArchiveRequested);
    connect(createBtn, &QPushButton::clicked, this, &HomeDashboardWidget::createArchiveRequested);
    connect(extractBtn, &QPushButton::clicked, this, &HomeDashboardWidget::quickExtractRequested);
    connect(settingsBtn, &QPushButton::clicked, this, &HomeDashboardWidget::openSettingsRequested);

    // 3. Minimal Dashed Drop Strip
    dropCard_ = new QFrame(content);
    dropCard_->setObjectName("DropZoneCard");
    dropCard_->setMinimumHeight(54);
    auto* dl = new QVBoxLayout(dropCard_);
    dl->setContentsMargins(14, 10, 14, 10);
    dl->setSpacing(2);
    auto* dropLabel = new QLabel(tr("Drop an archive to open, or drop files to compress"), dropCard_);
    dropLabel->setAlignment(Qt::AlignCenter);
    auto* dropHint = new QLabel(tr("Signature detection  •  Zip Slip & bomb protection"), dropCard_);
    dropHint->setProperty("secondary", true);
    dropHint->setAlignment(Qt::AlignCenter);
    dl->addWidget(dropLabel);
    dl->addWidget(dropHint);
    root->addWidget(dropCard_);

    // 4. Clean Borderless 2-Column Recent & Favorites Lists
    auto* listsRow = new QHBoxLayout();
    listsRow->setSpacing(24);

    auto makeSection = [&](const QString& heading, const QString& emptyText, QListWidget*& listOut, QLabel*& emptyOut) {
        auto* card = new QFrame(content);
        card->setObjectName("DashCard");
        auto* vl = new QVBoxLayout(card);
        vl->setContentsMargins(0, 2, 0, 0);
        vl->setSpacing(6);
        auto* h = new QLabel(heading.toUpper(), card);
        h->setProperty("typeRole", "eyebrow");
        vl->addWidget(h);
        listOut = new QListWidget(card);
        listOut->setProperty("quietList", true);
        listOut->setMinimumHeight(64);
        listOut->setMaximumHeight(136);
        listOut->setAccessibleName(heading);
        ThemeManager::enableSmoothScrolling(listOut);
        connect(listOut, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) {
            const QString p = item->data(Qt::UserRole).toString();
            if (!p.isEmpty()) emit openPathRequested(p);
        });
        vl->addWidget(listOut);
        emptyOut = new QLabel(emptyText, card);
        emptyOut->setMinimumHeight(42);
        emptyOut->setAlignment(Qt::AlignTop | Qt::AlignLeft);
        emptyOut->setProperty("secondary", true);
        emptyOut->setWordWrap(true);
        vl->addWidget(emptyOut);
        listsRow->addWidget(card, 1);
    };

    makeSection(tr("Recent"), tr("Opened archives will appear here."), recentList_, recentEmpty_);
    makeSection(tr("Favorites"), tr("Pin folders or archives from Favorites."), favoritesList_, favoritesEmpty_);
    root->addLayout(listsRow);

    root->addStretch(1);

    // 5. Quiet Single-Line Format Caption Footer
    formatsSummaryLabel_ = new QLabel(content);
    formatsSummaryLabel_->setProperty("secondary", true);
    formatsSummaryLabel_->setWordWrap(true);
    root->addWidget(formatsSummaryLabel_);
}

void HomeDashboardWidget::refresh(const AppSettings& settings, const std::vector<FormatCapability>& capabilities) {
    recentList_->clear();
    favoritesList_->clear();
    const auto& palette = ThemeManager::currentPalette();
    auto fillList = [&](QListWidget* list, QLabel* empty, const auto& paths, const QString& iconName) {
        const QIcon icon = ThemeManager::icon(iconName, palette.textSecondary, 14);
        for (const auto& path : paths) {
            const QString text = QString::fromStdString(path);
            const QString name = QFileInfo(text).fileName();
            auto* item = new QListWidgetItem(icon, name.isEmpty() ? text : name, list);
            item->setData(Qt::UserRole, text);
            item->setToolTip(text);
        }
        list->setVisible(list->count() > 0);
        empty->setVisible(list->count() == 0);
    };
    fillList(recentList_, recentEmpty_, settings.recentArchives, "archive");
    fillList(favoritesList_, favoritesEmpty_, settings.favoritePaths, "star");

    QStringList createFmts;
    int openCount = 0;
    for (const auto& c : capabilities) {
        if (c.canCreate) createFmts << QString::fromStdString(c.id).toUpper();
        if (c.canOpen) ++openCount;
    }
    formatsSummaryLabel_->setText(
        tr("Create: %1   •   Open & Extract: %2 formats (incl. RAR/RAR5, ISO, CAB, WIM, DMG)")
            .arg(createFmts.join(" · "))
            .arg(openCount));
}

void HomeDashboardWidget::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
        setDragActive(true);
    }
}

void HomeDashboardWidget::dragLeaveEvent(QDragLeaveEvent* event) {
    setDragActive(false);
    QWidget::dragLeaveEvent(event);
}

void HomeDashboardWidget::setDragActive(bool active) {
    dropCard_->setProperty("dragActive", active);
    dropCard_->style()->unpolish(dropCard_);
    dropCard_->style()->polish(dropCard_);
    dropCard_->update();
}

void HomeDashboardWidget::dropEvent(QDropEvent* event) {
    setDragActive(false);
    QStringList paths;
    for (const QUrl& u : event->mimeData()->urls()) {
        if (u.isLocalFile()) paths << u.toLocalFile();
    }
    if (paths.isEmpty()) return;
    event->acceptProposedAction();
    if (paths.size() == 1) {
        const auto p = std::filesystem::path(paths.first().toStdWString());
        if (FormatDetector::isLikelyArchive(p)) {
            emit openPathRequested(paths.first());
            return;
        }
    }
    emit filesDroppedForArchive(paths);
}

} // namespace catorar::ui
