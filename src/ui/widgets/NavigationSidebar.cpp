#include "ui/widgets/NavigationSidebar.h"
#include "ui/themes/ThemeManager.h"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTimer>
#include <QVBoxLayout>

namespace catorar::ui {

namespace {
constexpr int kRoleKind = Qt::UserRole + 1;
constexpr int kRolePath = Qt::UserRole + 2;
} // namespace

NavigationSidebar::NavigationSidebar(QWidget* parent) : QWidget(parent) {
    setObjectName("SidebarContainer");
    setAttribute(Qt::WA_StyledBackground);
    setMinimumWidth(148);
    setMaximumWidth(240);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 10, 8, 8);
    layout->setSpacing(2);

    tree_ = new QTreeWidget(this);
    tree_->setHeaderHidden(true);
    tree_->setIndentation(10);
    tree_->setIconSize(QSize(14, 14));
    tree_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    tree_->setAccessibleName(tr("Places"));
    tree_->setUniformRowHeights(true);
    tree_->setRootIsDecorated(true);
    tree_->setStyleSheet("QTreeWidget { background: transparent; border: none; }");
    ThemeManager::enableSmoothScrolling(tree_);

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

    auto addGroup = [&](const QString& label) {
        auto* grp = new QTreeWidgetItem(tree_, {label});
        grp->setForeground(0, pal.textSecondary);
        QFont f = grp->font(0);
        f.setWeight(QFont::DemiBold);
        f.setPointSize(std::max(8, f.pointSize() - 1));
        grp->setFont(0, f);
        grp->setExpanded(true);
        return grp;
    };

    auto addLeaf = [&](QTreeWidgetItem* parent, const QString& label, const QString& iconName,
                       const QString& kind, const QString& path) {
        auto* it = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree_);
        it->setText(0, label);
        it->setIcon(0, ThemeManager::icon(iconName, kind == "home" ? pal.accent : pal.textSecondary, 14));
        it->setData(0, kRoleKind, kind);
        it->setData(0, kRolePath, path);
        if (!path.isEmpty()) it->setToolTip(0, path);
        return it;
    };

    addLeaf(nullptr, tr("Home"), "home", "home", {});

    auto* quick = addGroup(tr("Quick Access"));
    addLeaf(quick, "Desktop", "folder", "folder", QStandardPaths::writableLocation(QStandardPaths::DesktopLocation));
    addLeaf(quick, "Downloads", "folder", "folder", QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
    addLeaf(quick, "Documents", "folder", "folder", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
    addLeaf(quick, "Pictures", "folder", "folder", QStandardPaths::writableLocation(QStandardPaths::PicturesLocation));

    if (!settings.recentArchives.empty()) {
        auto* recent = addGroup(tr("Recent"));
        int rCount = 0;
        for (const auto& r : settings.recentArchives) {
            const QString qp = QString::fromStdString(r);
            QFileInfo fi(qp);
            if (!fi.exists()) continue;
            addLeaf(recent, fi.fileName(), "clock", "archive", qp);
            if (++rCount >= 6) break;
        }
    }

    if (!settings.favoritePaths.empty()) {
        auto* favs = addGroup(tr("Favorites"));
        for (const auto& f : settings.favoritePaths) {
            const QString qp = QString::fromStdString(f);
            QFileInfo fi(qp);
            const QString kind = fi.isDir() ? "folder" : "archive";
            addLeaf(favs, fi.fileName().isEmpty() ? qp : fi.fileName(), "star", kind, qp);
        }
    }

    auto* pc = addGroup(tr("Drives"));
    const uint64_t gen = ++refreshGen_;
    QTimer::singleShot(0, this, [this, pc, gen] {
        if (gen != refreshGen_ || !tree_) return;
        const auto& pal = ThemeManager::currentPalette();
        const QIcon driveIcon = ThemeManager::icon("drive", pal.textSecondary, 14);
        for (const QStorageInfo& vol : QStorageInfo::mountedVolumes()) {
            if (!vol.isValid() || !vol.isReady()) continue;
            QString label = vol.rootPath();
            if (!vol.name().isEmpty()) label += " (" + vol.name() + ")";
            auto* it = new QTreeWidgetItem(pc);
            it->setText(0, label);
            it->setIcon(0, driveIcon);
            it->setData(0, kRoleKind, "folder");
            it->setData(0, kRolePath, vol.rootPath());
            it->setToolTip(0, vol.rootPath());
        }
    });
}

} // namespace catorar::ui
