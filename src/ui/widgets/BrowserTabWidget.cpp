#include "ui/widgets/BrowserTabWidget.h"
#include "core/FormatDetector.h"
#include "ui/themes/ThemeManager.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileInfo>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QUrl>
#include <QVBoxLayout>
#include <filesystem>

namespace catorar::ui {

namespace {
QStringList g_clipboardPaths;
bool g_clipboardCut = false;
} // namespace

BrowserTabWidget::BrowserTabWidget(QWidget* parent) : QWidget(parent) {
    setAcceptDrops(true);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    archiveModel_ = new ArchiveListModel(this);

    stack_ = new QStackedWidget(this);

    treeView_ = new QTreeView(stack_);
    treeView_->setObjectName("FileDetails");
    treeView_->setAccessibleName(tr("File details"));
    treeView_->setFrameShape(QFrame::NoFrame);
    treeView_->setRootIsDecorated(false);
    treeView_->setItemsExpandable(false);
    treeView_->setAlternatingRowColors(false);
    treeView_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    treeView_->setSelectionBehavior(QAbstractItemView::SelectRows);
    treeView_->setSortingEnabled(true);
    treeView_->setUniformRowHeights(true);
    treeView_->setIconSize(QSize(15, 15));
    treeView_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    treeView_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    treeView_->setContextMenuPolicy(Qt::CustomContextMenu);
    treeView_->header()->setContextMenuPolicy(Qt::CustomContextMenu);
    treeView_->header()->setToolTip(tr("Right-click to choose columns"));
    treeView_->header()->setStretchLastSection(true);

    listView_ = new QListView(stack_);
    listView_->setAccessibleName(tr("Files"));
    listView_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    listView_->setResizeMode(QListView::Adjust);
    listView_->setWrapping(true);
    listView_->setUniformItemSizes(true);
    listView_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    listView_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    listView_->setContextMenuPolicy(Qt::CustomContextMenu);

    stack_->addWidget(treeView_);
    stack_->addWidget(listView_);
    ThemeManager::enableSmoothScrolling(treeView_);
    ThemeManager::enableSmoothScrolling(listView_);
    layout->addWidget(stack_);

    connect(treeView_, &QTreeView::activated, this, &BrowserTabWidget::onItemActivated);
    connect(listView_, &QListView::activated, this, &BrowserTabWidget::onItemActivated);
    connect(treeView_->header(), &QHeaderView::customContextMenuRequested, this, &BrowserTabWidget::showHeaderContextMenu);
    connect(treeView_, &QTreeView::customContextMenuRequested, this, &BrowserTabWidget::showItemContextMenu);
    connect(listView_, &QListView::customContextMenuRequested, this, &BrowserTabWidget::showItemContextMenu);
}

QFileSystemModel* BrowserTabWidget::ensureFsModel() {
    if (!fsModel_) {
        fsModel_ = new QFileSystemModel(this);
        QDir::Filters f = QDir::AllEntries | QDir::NoDotAndDotDot;
        if (showHidden_) f |= QDir::Hidden | QDir::System;
        fsModel_->setFilter(f);
        fsModel_->setReadOnly(false);
    }
    return fsModel_;
}

void BrowserTabWidget::applyModelToViews() {
    if (mode_ == Mode::Archive) {
        const bool firstArchiveView = treeView_->model() != archiveModel_;
        treeView_->setModel(archiveModel_);
        listView_->setModel(archiveModel_);
        treeView_->setRootIndex(QModelIndex());
        listView_->setRootIndex(QModelIndex());
        if (firstArchiveView) {
            treeView_->setColumnWidth(ArchiveListModel::ColName, 200);
            treeView_->setColumnWidth(ArchiveListModel::ColSize, 68);
            treeView_->setColumnWidth(ArchiveListModel::ColPacked, 68);
            treeView_->setColumnWidth(ArchiveListModel::ColRatio, 50);
            treeView_->setColumnWidth(ArchiveListModel::ColType, 86);
            treeView_->setColumnWidth(ArchiveListModel::ColModified, 120);
            treeView_->setColumnHidden(ArchiveListModel::ColCrc, true);
            treeView_->setColumnHidden(ArchiveListModel::ColMethod, true);
        }
    } else {
        auto* fs = ensureFsModel();
        treeView_->setModel(fs);
        listView_->setModel(fs);
        const QModelIndex rootIdx = fs->setRootPath(localDir_);
        treeView_->setRootIndex(rootIdx);
        listView_->setRootIndex(rootIdx);
        treeView_->setColumnWidth(0, 260);
        treeView_->setColumnWidth(1, 86);
        treeView_->setColumnWidth(2, 100);
    }

    if (treeView_->selectionModel()) {
        connect(treeView_->selectionModel(), &QItemSelectionModel::selectionChanged,
                this, &BrowserTabWidget::onSelectionChanged, Qt::UniqueConnection);
    }
    if (listView_->selectionModel()) {
        connect(listView_->selectionModel(), &QItemSelectionModel::selectionChanged,
                this, &BrowserTabWidget::onSelectionChanged, Qt::UniqueConnection);
    }
}

void BrowserTabWidget::openLocalFolder(const QString& dirPath, bool recordHistory) {
    QDir d(dirPath);
    if (!d.exists()) return;
    mode_ = Mode::LocalFolder;
    localDir_ = QDir::toNativeSeparators(d.absolutePath());
    archivePath_.clear();
    applyModelToViews();
    if (recordHistory) pushHistory(localDir_);
    emit locationChanged(currentLocation());
    emit selectionSummaryChanged();
}

void BrowserTabWidget::openArchiveData(const QString& archivePath,
                                       const ArchiveInfo& info,
                                       const std::vector<ArchiveEntry>& entries,
                                       const QString& password) {
    mode_ = Mode::Archive;
    archivePath_ = QDir::toNativeSeparators(archivePath);
    archiveInfo_ = info;
    archivePassword_ = password;
    archiveModel_->setArchiveEntries(entries);
    applyModelToViews();
    pushHistory(archivePath_);
    emit locationChanged(currentLocation());
    emit selectionSummaryChanged();
}

QString BrowserTabWidget::currentLocation() const {
    if (mode_ == Mode::LocalFolder) return localDir_;
    const QString sub = archiveModel_->currentFolder();
    return sub.isEmpty() ? archivePath_ : (archivePath_ + " \\ " + sub);
}

QString BrowserTabWidget::tabTitle() const {
    if (mode_ == Mode::Archive) return QFileInfo(archivePath_).fileName();
    const QString name = QFileInfo(localDir_).fileName();
    return name.isEmpty() ? localDir_ : name;
}

void BrowserTabWidget::setViewMode(BrowserViewMode vm) {
    const bool changed = vm != viewMode_;
    viewMode_ = vm;
    if (vm == BrowserViewMode::Details) {
        stack_->setCurrentWidget(treeView_);
    } else {
        stack_->setCurrentWidget(listView_);
        if (vm == BrowserViewMode::List) {
            listView_->setViewMode(QListView::ListMode);
            listView_->setIconSize(QSize(16, 16));
            listView_->setGridSize(QSize());
        } else if (vm == BrowserViewMode::SmallIcons) {
            listView_->setViewMode(QListView::IconMode);
            listView_->setIconSize(QSize(24, 24));
            listView_->setGridSize(QSize(84, 56));
        } else if (vm == BrowserViewMode::LargeIcons) {
            listView_->setViewMode(QListView::IconMode);
            listView_->setIconSize(QSize(44, 44));
            listView_->setGridSize(QSize(98, 78));
        } else if (vm == BrowserViewMode::Grid) {
            listView_->setViewMode(QListView::IconMode);
            listView_->setIconSize(QSize(32, 32));
            listView_->setGridSize(QSize(118, 68));
        }
    }
    if (changed) ThemeManager::reveal(stack_->currentWidget());
}

void BrowserTabWidget::setFilterText(const QString& filter) {
    if (mode_ == Mode::Archive) {
        archiveModel_->setFilterText(filter);
    } else if (fsModel_) {
        if (filter.trimmed().isEmpty()) {
            fsModel_->setNameFilters({});
            fsModel_->setNameFilterDisables(true);
        } else {
            fsModel_->setNameFilters({"*" + filter.trimmed() + "*"});
            fsModel_->setNameFilterDisables(false);
        }
    }
}

void BrowserTabWidget::setShowHiddenFiles(bool show) {
    showHidden_ = show;
    if (!fsModel_) return;
    QDir::Filters f = QDir::AllEntries | QDir::NoDotAndDotDot;
    if (showHidden_) f |= QDir::Hidden | QDir::System;
    fsModel_->setFilter(f);
}

void BrowserTabWidget::pushHistory(const QString& loc) {
    if (historyIdx_ >= 0 && historyIdx_ < static_cast<int>(history_.size()) && history_[historyIdx_] == loc) {
        return;
    }
    if (historyIdx_ + 1 < static_cast<int>(history_.size())) {
        history_.erase(history_.begin() + historyIdx_ + 1, history_.end());
    }
    history_.push_back(loc);
    historyIdx_ = static_cast<int>(history_.size()) - 1;
}

void BrowserTabWidget::goBack() {
    if (!canGoBack()) return;
    --historyIdx_;
    const QString target = history_[historyIdx_];
    if (mode_ == Mode::Archive && target.startsWith(archivePath_)) {
        QString sub = target.mid(archivePath_.size());
        sub.remove(" \\ ");
        archiveModel_->setCurrentFolder(sub);
        emit locationChanged(currentLocation());
    } else {
        openLocalFolder(target, false);
    }
}

void BrowserTabWidget::goForward() {
    if (!canGoForward()) return;
    ++historyIdx_;
    const QString target = history_[historyIdx_];
    if (mode_ == Mode::Archive && target.startsWith(archivePath_)) {
        QString sub = target.mid(archivePath_.size());
        sub.remove(" \\ ");
        archiveModel_->setCurrentFolder(sub);
        emit locationChanged(currentLocation());
    } else {
        openLocalFolder(target, false);
    }
}

void BrowserTabWidget::goUp() {
    if (mode_ == Mode::Archive) {
        const QString cur = archiveModel_->currentFolder();
        if (!cur.isEmpty()) {
            const int slash = cur.lastIndexOf('/');
            archiveModel_->setCurrentFolder(slash >= 0 ? cur.left(slash) : QString());
            pushHistory(currentLocation());
            emit locationChanged(currentLocation());
            emit selectionSummaryChanged();
        } else {
            openLocalFolder(QFileInfo(archivePath_).absolutePath());
        }
    } else {
        QDir d(localDir_);
        if (d.cdUp()) openLocalFolder(d.absolutePath());
    }
}

void BrowserTabWidget::refresh() {
    if (mode_ == Mode::LocalFolder) {
        if (fsModel_) fsModel_->setRootPath(localDir_);
    } else {
        archiveModel_->setCurrentFolder(archiveModel_->currentFolder());
    }
    emit selectionSummaryChanged();
}

QStringList BrowserTabWidget::selectedPaths() const {
    QStringList out;
    auto* view = (stack_->currentWidget() == treeView_)
                     ? static_cast<QAbstractItemView*>(treeView_)
                     : static_cast<QAbstractItemView*>(listView_);
    if (!view || !view->selectionModel()) return out;

    const auto rows = view->selectionModel()->selectedRows();
    for (const QModelIndex& idx : rows) {
        if (mode_ == Mode::Archive) {
            if (const auto* e = archiveModel_->entryAt(idx.row()); e && !e->isParentLink) {
                out << e->fullPath;
            }
        } else {
            const QString p = fsModel_->filePath(idx);
            if (!p.isEmpty()) out << QDir::toNativeSeparators(p);
        }
    }
    return out;
}

QString BrowserTabWidget::currentFocusedPath() const {
    auto paths = selectedPaths();
    return paths.isEmpty() ? QString() : paths.first();
}

bool BrowserTabWidget::currentFocusedIsDir() const {
    auto* view = (stack_->currentWidget() == treeView_)
                     ? static_cast<QAbstractItemView*>(treeView_)
                     : static_cast<QAbstractItemView*>(listView_);
    if (!view || !view->selectionModel()) return false;
    const auto rows = view->selectionModel()->selectedRows();
    if (rows.isEmpty()) return false;
    if (mode_ == Mode::Archive) {
        const auto* e = archiveModel_->entryAt(rows.first().row());
        return e && e->isDirectory;
    }
    return fsModel_->isDir(rows.first());
}

uint64_t BrowserTabWidget::selectedTotalBytes() const {
    uint64_t total = 0;
    auto* view = (stack_->currentWidget() == treeView_)
                     ? static_cast<QAbstractItemView*>(treeView_)
                     : static_cast<QAbstractItemView*>(listView_);
    if (!view || !view->selectionModel()) return 0;
    for (const QModelIndex& idx : view->selectionModel()->selectedRows()) {
        if (mode_ == Mode::Archive) {
            if (const auto* e = archiveModel_->entryAt(idx.row()); e && !e->isParentLink) total += e->size;
        } else {
            if (!fsModel_->isDir(idx)) total += static_cast<uint64_t>(std::max<qint64>(0, fsModel_->size(idx)));
        }
    }
    return total;
}

int BrowserTabWidget::selectedCount() const {
    return selectedPaths().size();
}

void BrowserTabWidget::onItemActivated(const QModelIndex& idx) {
    if (!idx.isValid()) return;
    if (mode_ == Mode::Archive) {
        const auto* e = archiveModel_->entryAt(idx.row());
        if (!e) return;
        if (e->isDirectory) {
            archiveModel_->setCurrentFolder(e->fullPath);
            pushHistory(currentLocation());
            emit locationChanged(currentLocation());
            emit selectionSummaryChanged();
        } else {
            // Check if this is a nested archive by extension
            const auto extFmt = FormatDetector::inferCreationFormatFromPath(std::filesystem::path(e->name.toStdWString()));
            const QString lower = e->name.toLower();
            if (extFmt != ArchiveFormat::Unknown || lower.endsWith(".rar") || lower.endsWith(".iso") || lower.endsWith(".cab")) {
                emit nestedArchiveRequested(e->fullPath);
            } else {
                emit entryPreviewRequested(e->fullPath, true, e->size);
            }
        }
    } else {
        const QString p = fsModel_->filePath(idx);
        if (fsModel_->isDir(idx)) {
            openLocalFolder(p);
        } else if (FormatDetector::isLikelyArchive(std::filesystem::path(p.toStdWString()))) {
            emit archiveDoubleClicked(QDir::toNativeSeparators(p));
        } else {
            emit entryPreviewRequested(QDir::toNativeSeparators(p), false, static_cast<uint64_t>(std::max<qint64>(0, fsModel_->size(idx))));
        }
    }
}

void BrowserTabWidget::onSelectionChanged() {
    emit selectionSummaryChanged();
    auto* view = (stack_->currentWidget() == treeView_)
                     ? static_cast<QAbstractItemView*>(treeView_)
                     : static_cast<QAbstractItemView*>(listView_);
    if (!view || !view->selectionModel()) return;
    const auto rows = view->selectionModel()->selectedRows();
    if (rows.size() != 1) return;

    if (mode_ == Mode::Archive) {
        const auto* e = archiveModel_->entryAt(rows.first().row());
        if (e && !e->isDirectory && !e->isParentLink) {
            emit entryPreviewRequested(e->fullPath, true, e->size);
        }
    } else {
        if (!fsModel_->isDir(rows.first())) {
            emit entryPreviewRequested(QDir::toNativeSeparators(fsModel_->filePath(rows.first())),
                                       false,
                                       static_cast<uint64_t>(std::max<qint64>(0, fsModel_->size(rows.first()))));
        }
    }
}

void BrowserTabWidget::showHeaderContextMenu(const QPoint& pos) {
    QMenu menu(this);
    auto* hdr = treeView_->header();
    for (int col = 1; col < hdr->count(); ++col) {
        const QString title = treeView_->model()->headerData(col, Qt::Horizontal).toString();
        auto* act = menu.addAction(title);
        act->setCheckable(true);
        act->setChecked(!hdr->isSectionHidden(col));
        connect(act, &QAction::toggled, this, [hdr, col](bool visible) {
            hdr->setSectionHidden(col, !visible);
        });
    }
    menu.exec(hdr->mapToGlobal(pos));
}

void BrowserTabWidget::showItemContextMenu(const QPoint& pos) {
    QMenu menu(this);
    if (mode_ == Mode::Archive) {
        menu.addAction("Extract Selected...", [this] { emit contextActionRequested("extract_selected"); });
        menu.addAction("Preview / View", [this] { emit contextActionRequested("view"); });
        menu.addAction("Open with Default App", [this] { emit contextActionRequested("open_external"); });
        menu.addSeparator();
        menu.addAction("Add Files to Archive...", [this] { emit contextActionRequested("add"); });
        menu.addAction("Rename Entry...", [this] { emit contextActionRequested("rename"); });
        menu.addAction("Delete Selected Entries", [this] { emit contextActionRequested("delete"); });
        menu.addSeparator();
        menu.addAction("Test Archive Integrity", [this] { emit contextActionRequested("test"); });
        menu.addAction("Archive Info & Properties", [this] { emit contextActionRequested("info"); });
    } else {
        menu.addAction("Add to Archive...", [this] { emit contextActionRequested("add"); });
        menu.addAction("Extract Archive...", [this] { emit contextActionRequested("extract"); });
        menu.addAction("Calculate Checksum (CRC32 / SHA-256)", [this] { emit contextActionRequested("hash"); });
        menu.addSeparator();
        menu.addAction("New Folder...", this, &BrowserTabWidget::createNewFolder);
        menu.addAction("Copy", [this] { copyOrCutSelectedLocal(false); });
        menu.addAction("Cut", [this] { copyOrCutSelectedLocal(true); });
        auto* pasteAct = menu.addAction("Paste", this, &BrowserTabWidget::pasteLocal);
        pasteAct->setEnabled(!g_clipboardPaths.isEmpty());
        menu.addAction("Rename...", this, &BrowserTabWidget::renameSelectedLocal);
        menu.addAction("Delete", this, &BrowserTabWidget::deleteSelectedLocal);
    }
    auto* view = (stack_->currentWidget() == treeView_) ? static_cast<QWidget*>(treeView_) : static_cast<QWidget*>(listView_);
    menu.exec(view->mapToGlobal(pos));
}

void BrowserTabWidget::createNewFolder() {
    if (mode_ != Mode::LocalFolder) return;
    bool ok = false;
    const QString name = QInputDialog::getText(this, "New Folder", "Folder name:", QLineEdit::Normal, "New Folder", &ok);
    if (!ok || name.trimmed().isEmpty()) return;
    QDir(localDir_).mkdir(name.trimmed());
}

void BrowserTabWidget::renameSelectedLocal() {
    if (mode_ != Mode::LocalFolder) return;
    const auto paths = selectedPaths();
    if (paths.size() != 1) return;
    QFileInfo fi(paths.first());
    bool ok = false;
    const QString newName = QInputDialog::getText(this, "Rename", "New name:", QLineEdit::Normal, fi.fileName(), &ok);
    if (!ok || newName.trimmed().isEmpty() || newName == fi.fileName()) return;
    const QString dst = fi.dir().filePath(newName.trimmed());
    std::error_code ec;
    std::filesystem::rename(std::filesystem::path(paths.first().toStdWString()),
                            std::filesystem::path(dst.toStdWString()), ec);
    if (ec) QMessageBox::warning(this, "Rename Failed", QString::fromStdString(ec.message()));
}

void BrowserTabWidget::deleteSelectedLocal() {
    if (mode_ != Mode::LocalFolder) return;
    const auto paths = selectedPaths();
    if (paths.isEmpty()) return;
    if (QMessageBox::question(this, "Confirm Delete",
                              QString("Permanently delete %1 selected item(s) from disk?").arg(paths.size())) != QMessageBox::Yes) {
        return;
    }
    std::error_code ec;
    for (const QString& p : paths) {
        std::filesystem::remove_all(std::filesystem::path(p.toStdWString()), ec);
    }
}

void BrowserTabWidget::copyOrCutSelectedLocal(bool cut) {
    if (mode_ != Mode::LocalFolder) return;
    g_clipboardPaths = selectedPaths();
    g_clipboardCut = cut;
    auto* mime = new QMimeData();
    QList<QUrl> urls;
    for (const auto& p : g_clipboardPaths) urls << QUrl::fromLocalFile(p);
    mime->setUrls(urls);
    QApplication::clipboard()->setMimeData(mime);
}

void BrowserTabWidget::pasteLocal() {
    if (mode_ != Mode::LocalFolder || g_clipboardPaths.isEmpty()) return;
    std::error_code ec;
    const std::filesystem::path dstDir(localDir_.toStdWString());
    for (const auto& srcStr : g_clipboardPaths) {
        const std::filesystem::path src(srcStr.toStdWString());
        const auto dst = dstDir / src.filename();
        if (g_clipboardCut) {
            std::filesystem::rename(src, dst, ec);
        } else {
            std::filesystem::copy(src, dst, std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing, ec);
        }
    }
    if (g_clipboardCut) {
        g_clipboardPaths.clear();
        g_clipboardCut = false;
    }
}

void BrowserTabWidget::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) event->acceptProposedAction();
}

void BrowserTabWidget::dropEvent(QDropEvent* event) {
    QStringList paths;
    for (const QUrl& u : event->mimeData()->urls()) {
        if (u.isLocalFile()) paths << QDir::toNativeSeparators(u.toLocalFile());
    }
    if (!paths.isEmpty()) emit filesDropped(paths);
}

void BrowserTabWidget::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Backspace) {
        goUp();
        return;
    }
    if (event->key() == Qt::Key_Delete) {
        if (mode_ == Mode::LocalFolder) deleteSelectedLocal();
        else emit contextActionRequested("delete");
        return;
    }
    if (event->key() == Qt::Key_F2) {
        if (mode_ == Mode::LocalFolder) renameSelectedLocal();
        else emit contextActionRequested("rename");
        return;
    }
    QWidget::keyPressEvent(event);
}

} // namespace catorar::ui
