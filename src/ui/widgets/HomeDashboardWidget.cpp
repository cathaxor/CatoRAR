#include "ui/widgets/HomeDashboardWidget.h"
#include "core/FormatDetector.h"
#include "ui/themes/ThemeManager.h"

#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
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
    outer->addWidget(scroll);

    auto* content = new QWidget(scroll);
    scroll->setWidget(content);

    auto* root = new QVBoxLayout(content);
    root->setContentsMargins(2, 10, 2, 12);
    root->setSpacing(12);

    auto* heroCard = new QFrame(content);
    heroCard->setObjectName("HomeHero");
    auto* hero = new QHBoxLayout(heroCard);
    hero->setContentsMargins(24, 22, 20, 22);
    hero->setSpacing(10);

    auto* titleBox = new QVBoxLayout();
    titleBox->setSpacing(6);
    auto* title = new QLabel(tr("Your archives"), heroCard);
    title->setProperty("typeRole", "hero");
    title->setWordWrap(true);
    auto* subtitle = new QLabel(tr("Browse, compress, and extract files."), heroCard);
    subtitle->setProperty("secondary", true);
    subtitle->setWordWrap(true);
    titleBox->addWidget(title);
    titleBox->addWidget(subtitle);
    titleBox->addSpacing(10);

    auto* actionGrid = new QGridLayout();
    actionGrid->setSpacing(7);
    auto* openBtn = new QPushButton(tr("Open Archive"), heroCard);
    openBtn->setProperty("accent", true);
    auto* createBtn = new QPushButton(tr("Create Archive"), heroCard);
    auto* extractBtn = new QPushButton(tr("Quick Extract"), heroCard);
    auto* settingsBtn = new QPushButton(tr("Settings"), heroCard);
    actionGrid->addWidget(openBtn, 0, 0);
    actionGrid->addWidget(createBtn, 0, 1);
    actionGrid->addWidget(extractBtn, 1, 0);
    actionGrid->addWidget(settingsBtn, 1, 1);
    titleBox->addLayout(actionGrid);
    titleBox->setAlignment(Qt::AlignVCenter);
    hero->addLayout(titleBox, 1);

    auto* logo = new QLabel(heroCard);
    logo->setPixmap(ThemeManager::logoIcon().pixmap(QSize(132, 132), devicePixelRatioF()));
    logo->setAlignment(Qt::AlignCenter);
    logo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    hero->addWidget(logo, 1);
    root->addWidget(heroCard);

    connect(openBtn, &QPushButton::clicked, this, &HomeDashboardWidget::openArchiveRequested);
    connect(createBtn, &QPushButton::clicked, this, &HomeDashboardWidget::createArchiveRequested);
    connect(extractBtn, &QPushButton::clicked, this, &HomeDashboardWidget::quickExtractRequested);
    connect(settingsBtn, &QPushButton::clicked, this, &HomeDashboardWidget::openSettingsRequested);

    dropCard_ = new QFrame(content);
    dropCard_->setObjectName("DropZoneCard");
    dropCard_->setMinimumHeight(62);
    auto* dl = new QVBoxLayout(dropCard_);
    dl->setContentsMargins(14, 9, 14, 9);
    dl->setSpacing(3);
    auto* dropLabel = new QLabel(tr("Drop an archive to open it"), dropCard_);
    dropLabel->setAlignment(Qt::AlignCenter);
    dropLabel->setProperty("typeRole", "section");
    auto* dropHint = new QLabel(tr("Drop files or folders to create an archive."), dropCard_);
    dropHint->setProperty("secondary", true);
    dropHint->setAlignment(Qt::AlignCenter);
    dropHint->setWordWrap(true);
    dl->addWidget(dropLabel);
    dl->addWidget(dropHint);
    root->addWidget(dropCard_);

    auto* listsRow = new QHBoxLayout();
    listsRow->setSpacing(10);

    auto makeListCard = [&](const QString& heading, const QString& emptyText, QListWidget*& listOut, QLabel*& emptyOut) {
        auto* card = new QFrame(content);
        card->setObjectName("DashCard");
        auto* vl = new QVBoxLayout(card);
        vl->setContentsMargins(16, 14, 16, 14);
        vl->setSpacing(8);
        auto* h = new QLabel(heading, card);
        h->setProperty("typeRole", "section");
        h->setWordWrap(true);
        vl->addWidget(h);
        listOut = new QListWidget(card);
        listOut->setProperty("quietList", true);
        listOut->setMinimumHeight(88);
        listOut->setMaximumHeight(170);
        listOut->setAccessibleName(heading);
        connect(listOut, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) {
            const QString p = item->data(Qt::UserRole).toString();
            if (!p.isEmpty()) emit openPathRequested(p);
        });
        vl->addWidget(listOut);
        emptyOut = new QLabel(emptyText, card);
        emptyOut->setMinimumHeight(88);
        emptyOut->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
        emptyOut->setProperty("secondary", true);
        emptyOut->setWordWrap(true);
        vl->addWidget(emptyOut, 1);
        listsRow->addWidget(card, 1);
    };

    makeListCard(tr("Recent Archives"), tr("Archives you open will appear here."), recentList_, recentEmpty_);
    makeListCard(tr("Favorites"), tr("Pin a location from the Favorites menu."), favoritesList_, favoritesEmpty_);
    root->addLayout(listsRow);

    auto* fmtCard = new QFrame(content);
    fmtCard->setObjectName("DashCard");
    auto* fl = new QVBoxLayout(fmtCard);
    fl->setContentsMargins(16, 14, 16, 14);
    fl->setSpacing(6);
    auto* fh = new QLabel(tr("Supported formats"), fmtCard);
    fh->setProperty("typeRole", "section");
    formatsSummaryLabel_ = new QLabel(fmtCard);
    formatsSummaryLabel_->setProperty("secondary", true);
    formatsSummaryLabel_->setWordWrap(true);
    fl->addWidget(fh);
    fl->addWidget(formatsSummaryLabel_);
    root->addWidget(fmtCard);
    root->addStretch(1);
}

void HomeDashboardWidget::refresh(const AppSettings& settings, const std::vector<FormatCapability>& capabilities) {
    recentList_->clear();
    favoritesList_->clear();
    const auto& palette = ThemeManager::currentPalette();
    auto fillList = [&](QListWidget* list, QLabel* empty, const auto& paths, const QString& iconName) {
        const QIcon icon = ThemeManager::icon(iconName, palette.textSecondary, 16);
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

    QStringList createFmts, readFmts;
    for (const auto& c : capabilities) {
        if (c.canCreate) createFmts << QString::fromStdString(c.id).toUpper();
        if (c.canOpen) readFmts << QString::fromStdString(c.id).toUpper();
    }
    formatsSummaryLabel_->setText(
        tr("<b>Create:</b> %1<br><b>Open:</b> %2").arg(createFmts.join(", "), readFmts.join(", ")));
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
