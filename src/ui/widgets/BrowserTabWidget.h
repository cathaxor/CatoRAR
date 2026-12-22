#pragma once

#include "core/Types.h"
#include "settings/AppSettings.h"
#include "ui/models/ArchiveListModel.h"

#include <QFileSystemModel>
#include <QListView>
#include <QSortFilterProxyModel>
#include <QStackedWidget>
#include <QTreeView>
#include <QWidget>
#include <vector>

namespace catorar::ui {

class BrowserTabWidget : public QWidget {
    Q_OBJECT
public:
    enum class Mode {
        LocalFolder = 0,
        Archive
    };

    explicit BrowserTabWidget(QWidget* parent = nullptr);

    Mode mode() const { return mode_; }
    QString currentLocation() const;
    QString tabTitle() const;
    QString archiveFilePath() const { return archivePath_; }
    QString archivePassword() const { return archivePassword_; }
    const ArchiveInfo& archiveInfo() const { return archiveInfo_; }
    const std::vector<ArchiveEntry>& allArchiveEntries() const { return archiveModel_->allRawEntries(); }

    void openLocalFolder(const QString& dirPath, bool recordHistory = true);
    void openArchiveData(const QString& archivePath,
                         const ArchiveInfo& info,
                         const std::vector<ArchiveEntry>& entries,
                         const QString& password = {});

    void setViewMode(BrowserViewMode vm);
    void setFilterText(const QString& filter);
    void setShowHiddenFiles(bool show);

    bool canGoBack() const { return historyIdx_ > 0; }
    bool canGoForward() const { return historyIdx_ + 1 < static_cast<int>(history_.size()); }
    void goBack();
    void goForward();
    void goUp();
    void refresh();

    QStringList selectedPaths() const; // Absolute disk paths in LocalFolder mode, or internal paths in Archive mode
    QString currentFocusedPath() const;
    bool currentFocusedIsDir() const;
    uint64_t selectedTotalBytes() const;
    int selectedCount() const;

    // Local filesystem quick actions
    void createNewFolder();
    void renameSelectedLocal();
    void deleteSelectedLocal();
    void copyOrCutSelectedLocal(bool cut);
    void pasteLocal();

signals:
    void locationChanged(const QString& displayLocation);
    void selectionSummaryChanged();
    void archiveDoubleClicked(const QString& archivePath);
    void nestedArchiveRequested(const QString& internalArchivePath);
    void entryPreviewRequested(const QString& path, bool isArchiveMode, uint64_t sizeHint);
    void filesDropped(const QStringList& paths);
    void contextActionRequested(const QString& action);

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private slots:
    void onItemActivated(const QModelIndex& idx);
    void onSelectionChanged();
    void showHeaderContextMenu(const QPoint& pos);
    void showItemContextMenu(const QPoint& pos);

private:
    void pushHistory(const QString& loc);
    void applyModelToViews();

    Mode mode_ = Mode::LocalFolder;
    BrowserViewMode viewMode_ = BrowserViewMode::Details;
    bool showHidden_ = false;

    QString localDir_;
    QString archivePath_;
    QString archivePassword_;
    ArchiveInfo archiveInfo_;

    std::vector<QString> history_;
    int historyIdx_ = -1;

    QStackedWidget* stack_ = nullptr;
    QTreeView* treeView_ = nullptr;
    QListView* listView_ = nullptr;

    ArchiveListModel* archiveModel_ = nullptr;
    QFileSystemModel* fsModel_ = nullptr;
    QSortFilterProxyModel* fsFilter_ = nullptr;
};

} // namespace catorar::ui
