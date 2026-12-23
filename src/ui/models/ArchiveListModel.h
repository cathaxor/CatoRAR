#pragma once

#include "core/Types.h"

#include <QAbstractTableModel>
#include <QFileIconProvider>
#include <QHash>
#include <QIcon>
#include <QString>
#include <vector>

namespace catorar::ui {

struct DisplayEntry {
    QString name;
    QString fullPath; // Internal archive path
    uint64_t size = 0;
    uint64_t packedSize = 0;
    uint32_t crc32 = 0;
    bool hasCrc = false;
    bool isDirectory = false;
    bool isParentLink = false;
    bool isEncrypted = false;
    int64_t modifiedUnix = 0;
    QString method;
    QString typeLabel;
};

class ArchiveListModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column {
        ColName = 0,
        ColSize,
        ColPacked,
        ColRatio,
        ColType,
        ColModified,
        ColCrc,
        ColMethod,
        ColCount
    };

    explicit ArchiveListModel(QObject* parent = nullptr);

    void setArchiveEntries(const std::vector<ArchiveEntry>& allEntries);
    void setCurrentFolder(const QString& folderPrefix);
    void setFilterText(const QString& filter);

    QString currentFolder() const { return currentFolder_; }
    const DisplayEntry* entryAt(int row) const;
    const std::vector<ArchiveEntry>& allRawEntries() const { return allEntries_; }

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
    void sort(int column, Qt::SortOrder order = Qt::AscendingOrder) override;

    static QString formatSize(uint64_t bytes);

private:
    void rebuildVisibleRows();

    std::vector<ArchiveEntry> allEntries_;
    std::vector<DisplayEntry> visible_;
    QString currentFolder_;
    QString filterText_;
    int sortColumn_ = ColName;
    Qt::SortOrder sortOrder_ = Qt::AscendingOrder;
    mutable QFileIconProvider iconProvider_;
    mutable QHash<QString, QIcon> extIconCache_;
};

} // namespace catorar::ui
