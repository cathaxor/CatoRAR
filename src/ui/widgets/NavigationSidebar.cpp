#include "ui/widgets/NavigationSidebar.h"
#include "ui/themes/ThemeManager.h"

#include <QDir>
#include <QFileInfo>
#include <QLabel>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QVBoxLayout>

namespace catorar::ui {

namespace {
constexpr int kRoleKind = Qt::UserRole + 1;
constexpr int kRolePath = Qt::UserRole + 2;
} // namespace

NavigationSidebar::NavigationSidebar(QWidget* parent) : QWidget(parent) {
    setObjectName("SidebarContainer");
    setAttribute(Qt::WA_StyledBackground);
    setMinimumWidth(176);
    setMaximumWidth(320);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 12, 10, 10);
    layout->setSpacing(7);

    auto* heading = new QLabel(tr("Places"), this);
    heading->setProperty("typeRole", "section");
    heading->setContentsMargins(5, 0, 0, 0);
    layout->addWidget(heading);

    tree_ = new QTreeWidget(this);
    tree_->setHeaderHidden(true);
    tree_->setIndentation(14);
    tree_->setAccessibleName(tr("Places"));
    tree_->setUniformRowHeights(true);
    tree_->setRootIsDecorated(true);
    tree_->setStyleSheet("QTreeWidget { background: transparent; border: none; }");

    connect(tree_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int) {
        const QString kind = item->data(0, kRoleKind).toString();
        const QString path = item->data(0, kRolePath).toString();
        if (kind == "home") emit homeRequested();
        else if (kind == "folder" && !path.isEmpty()) emit folderRequested(path);
        else if (kind == "archive" && !path.isEmpty()) emit archiveRequested(path);
    });

    layout->addWidget(tree_, 1);
}

void NavigationSidebar::refresh(const AppSettings& settings) {
    tree_->setAnimated(ThemeManager::animationsEnabled());
    tree_->clear();
    const auto& pal = ThemeManager::currentPalette();

    auto addLeaf = [&](QTreeWidgetItem* parent, const QString& label, const QString& iconName,
                       const QString& kind, const QString& path) {
        auto* it = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree_);
        it->setText(0, label);
        it->setIcon(0, ThemeManager::icon(iconName, kind == "home" ? pal.accent : pal.textSecondary, 16));
        it->setData(0, kRoleKind, kind);
        it->setData(0, kRolePath, path);
        if (!path.isEmpty()) it->setToolTip(0, path);
        return it;
    };

    addLeaf(nullptr, tr("Home"), "home", "home", {});

    auto* quick = new QTreeWidgetItem(tree_, {"Quick Access"});
    quick->setExpanded(true);
    addLeaf(quick, "Desktop", "folder", "folder", QStandardPaths::writableLocation(QStandardPaths::DesktopLocation));
    addLeaf(quick, "Downloads", "folder", "folder", QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
    addLeaf(quick, "Documents", "folder", "folder", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
    addLeaf(quick, "Pictures", "folder", "folder", QStandardPaths::writableLocation(QStandardPaths::PicturesLocation));

    auto* recent = new QTreeWidgetItem(tree_, {"Recent Archives"});
    recent->setExpanded(true);
    int rCount = 0;
    for (const auto& r : settings.recentArchives) {
        const QString qp = QString::fromStdString(r);
        QFileInfo fi(qp);
        if (!fi.exists()) continue;
        addLeaf(recent, fi.fileName(), "clock", "archive", qp);
        if (++rCount >= 8) break;
    }

    auto* favs = new QTreeWidgetItem(tree_, {"Favorites"});
    favs->setExpanded(true);
    for (const auto& f : settings.favoritePaths) {
        const QString qp = QString::fromStdString(f);
        QFileInfo fi(qp);
        const QString kind = fi.isDir() ? "folder" : "archive";
        addLeaf(favs, fi.fileName().isEmpty() ? qp : fi.fileName(), "star", kind, qp);
    }

    auto* pc = new QTreeWidgetItem(tree_, {"This PC"});
    pc->setExpanded(true);
    for (const QStorageInfo& vol : QStorageInfo::mountedVolumes()) {
        if (!vol.isValid() || !vol.isReady()) continue;
        QString label = vol.rootPath();
        if (!vol.name().isEmpty()) label += " (" + vol.name() + ")";
        addLeaf(pc, label, "drive", "folder", vol.rootPath());
    }
}

} // namespace catorar::ui
