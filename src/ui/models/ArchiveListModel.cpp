#include "ui/models/ArchiveListModel.h"
#include "core/Hasher.h"
#include "ui/themes/ThemeManager.h"

#include <QCollator>
#include <QDateTime>
#include <QFileInfo>
#include <QSet>
#include <algorithm>
#include <map>

namespace catorar::ui {

ArchiveListModel::ArchiveListModel(QObject* parent) : QAbstractTableModel(parent) {}

QString ArchiveListModel::formatSize(uint64_t bytes) {
    constexpr const char* kUnits[] = {"B", "KB", "MB", "GB", "TB"};
    double v = static_cast<double>(bytes);
    int u = 0;
    while (v >= 1024.0 && u < 4) {
        v /= 1024.0;
        ++u;
    }
    if (u == 0) return QString("%1 B").arg(bytes);
    return QString("%1 %2").arg(QString::number(v, 'f', v >= 100.0 ? 0 : 1), kUnits[u]);
}

void ArchiveListModel::setArchiveEntries(const std::vector<ArchiveEntry>& allEntries) {
    allEntries_ = allEntries;
    currentFolder_.clear();
    rebuildVisibleRows();
}

void ArchiveListModel::setCurrentFolder(const QString& folderPrefix) {
    QString norm = folderPrefix;
    norm.replace('\\', '/');
    while (norm.startsWith('/')) norm.remove(0, 1);
    while (norm.endsWith('/')) norm.chop(1);
    currentFolder_ = norm;
    rebuildVisibleRows();
}

void ArchiveListModel::setFilterText(const QString& filter) {
    filterText_ = filter.trimmed();
    rebuildVisibleRows();
}

const DisplayEntry* ArchiveListModel::entryAt(int row) const {
    if (row < 0 || static_cast<size_t>(row) >= visible_.size()) return nullptr;
    return &visible_[static_cast<size_t>(row)];
}

void ArchiveListModel::rebuildVisibleRows() {
    beginResetModel();
    visible_.clear();
    visible_.reserve(std::min<size_t>(allEntries_.size() + 1, 2048));

    if (!currentFolder_.isEmpty()) {
        DisplayEntry up;
        up.name = "..";
        const int slash = currentFolder_.lastIndexOf('/');
        up.fullPath = (slash >= 0) ? currentFolder_.left(slash) : QString();
        up.isDirectory = true;
        up.isParentLink = true;
        up.typeLabel = "Parent Folder";
        visible_.push_back(std::move(up));
    }

    const QString prefix = currentFolder_.isEmpty() ? QString() : (currentFolder_ + "/");
    std::map<QString, DisplayEntry> childDirs;
    std::vector<DisplayEntry> childFiles;

    for (const auto& e : allEntries_) {
        const QString full = QString::fromUtf8(e.path.data(), static_cast<qsizetype>(e.path.size()));
        if (!prefix.isEmpty() && !full.startsWith(prefix)) continue;

        const QString rel = prefix.isEmpty() ? full : full.mid(prefix.size());
        if (rel.isEmpty()) continue;

        const int slash = rel.indexOf('/');
        if (slash >= 0 || e.isDirectory) {
            const QString dirName = (slash >= 0) ? rel.left(slash) : rel;
            if (!filterText_.isEmpty() && !dirName.contains(filterText_, Qt::CaseInsensitive)) continue;
            auto& d = childDirs[dirName];
            if (d.name.isEmpty()) {
                d.name = dirName;
                d.fullPath = prefix + dirName;
                d.isDirectory = true;
                d.typeLabel = "Folder";
                d.modifiedUnix = e.modifiedTimeUnix;
            }
            if (!e.isDirectory) {
                d.size += e.uncompressedSize;
                d.packedSize += e.compressedSize;
            }
            if (e.isEncrypted) d.isEncrypted = true;
        } else {
            if (!filterText_.isEmpty() && !rel.contains(filterText_, Qt::CaseInsensitive)) continue;
            DisplayEntry f;
            f.name = rel;
            f.fullPath = full;
            f.size = e.uncompressedSize;
            f.packedSize = e.compressedSize;
            f.crc32 = e.crc32;
            f.hasCrc = e.hasCrc;
            f.isDirectory = false;
            f.isEncrypted = e.isEncrypted;
            f.modifiedUnix = e.modifiedTimeUnix;
            f.method = QString::fromStdString(e.method);
            const QString ext = QFileInfo(rel).suffix().toUpper();
            f.typeLabel = ext.isEmpty() ? "File" : (ext + " File");
            childFiles.push_back(std::move(f));
        }
    }

    for (auto& [k, d] : childDirs) visible_.push_back(std::move(d));
    for (auto& f : childFiles) visible_.push_back(std::move(f));

    // Apply current sort order (keep ".." pinned at top, folders before files)
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);

    const auto startIt = (!visible_.empty() && visible_.front().isParentLink) ? (visible_.begin() + 1) : visible_.begin();
    std::stable_sort(startIt, visible_.end(), [&](const DisplayEntry& a, const DisplayEntry& b) {
        if (a.isDirectory != b.isDirectory) return a.isDirectory;
        int cmp = 0;
        switch (sortColumn_) {
            case ColName: cmp = collator.compare(a.name, b.name); break;
            case ColSize: cmp = (a.size < b.size) ? -1 : (a.size > b.size ? 1 : 0); break;
            case ColPacked: cmp = (a.packedSize < b.packedSize) ? -1 : (a.packedSize > b.packedSize ? 1 : 0); break;
            case ColRatio: {
                double ra = a.size > 0 ? static_cast<double>(a.packedSize) / static_cast<double>(a.size) : 0.0;
                double rb = b.size > 0 ? static_cast<double>(b.packedSize) / static_cast<double>(b.size) : 0.0;
                cmp = (ra < rb) ? -1 : (ra > rb ? 1 : 0);
                break;
            }
            case ColType: cmp = collator.compare(a.typeLabel, b.typeLabel); break;
            case ColModified: cmp = (a.modifiedUnix < b.modifiedUnix) ? -1 : (a.modifiedUnix > b.modifiedUnix ? 1 : 0); break;
            case ColCrc: cmp = (a.crc32 < b.crc32) ? -1 : (a.crc32 > b.crc32 ? 1 : 0); break;
            case ColMethod: cmp = collator.compare(a.method, b.method); break;
            default: break;
        }
        return (sortOrder_ == Qt::AscendingOrder) ? (cmp < 0) : (cmp > 0);
    });

    endResetModel();
}

int ArchiveListModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) return 0;
    return static_cast<int>(visible_.size());
}

int ArchiveListModel::columnCount(const QModelIndex& parent) const {
    if (parent.isValid()) return 0;
    return ColCount;
}

QVariant ArchiveListModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || static_cast<size_t>(index.row()) >= visible_.size()) return {};
    const auto& e = visible_[static_cast<size_t>(index.row())];

    if (role == Qt::DisplayRole) {
        switch (index.column()) {
            case ColName: return e.isEncrypted ? (e.name + "  [Encrypted]") : e.name;
            case ColSize: return e.isParentLink ? QString() : formatSize(e.size);
            case ColPacked: return (e.isParentLink || e.packedSize == 0) ? QString() : formatSize(e.packedSize);
            case ColRatio:
                if (e.isParentLink || e.size == 0 || e.packedSize == 0) return QString();
                return QString("%1%").arg(QString::number(100.0 * static_cast<double>(e.packedSize) / static_cast<double>(e.size), 'f', 0));
            case ColType: return e.typeLabel;
            case ColModified:
                if (e.isParentLink || e.modifiedUnix <= 0) return QString();
                return QDateTime::fromSecsSinceEpoch(e.modifiedUnix).toString("yyyy-MM-dd HH:mm");
            case ColCrc:
                return e.hasCrc ? QString::fromStdString(Hasher::toHex(e.crc32)) : QString();
            case ColMethod:
                return e.method;
            default:
                return {};
        }
    }

    if (role == Qt::DecorationRole && index.column() == ColName) {
        const auto& pal = ThemeManager::currentPalette();
        if (e.isParentLink) return ThemeManager::icon("up", pal.textSecondary, 15);
        if (e.isDirectory) return ThemeManager::icon("folder", pal.accent, 15);
        if (e.isEncrypted) return ThemeManager::icon("lock", pal.warning, 15);
        const int dot = e.name.lastIndexOf('.');
        const QString extKey = (dot > 0) ? e.name.mid(dot + 1).toLower() : QStringLiteral("__none__");
        auto it = extIconCache_.constFind(extKey);
        if (it != extIconCache_.constEnd()) return *it;
        const QIcon ic = iconProvider_.icon(QFileInfo(dot > 0 ? (QStringLiteral("f.") + extKey) : QStringLiteral("file")));
        extIconCache_.insert(extKey, ic);
        return ic;
    }

    if (role == Qt::TextAlignmentRole) {
        if (index.column() == ColSize || index.column() == ColPacked || index.column() == ColRatio) {
            return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
        }
    }
    return {};
}

QVariant ArchiveListModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) return {};
    switch (section) {
        case ColName: return "Name";
        case ColSize: return "Size";
        case ColPacked: return "Packed";
        case ColRatio: return "Ratio";
        case ColType: return "Type";
        case ColModified: return "Modified";
        case ColCrc: return "CRC32";
        case ColMethod: return "Method";
        default: return {};
    }
}

void ArchiveListModel::sort(int column, Qt::SortOrder order) {
    sortColumn_ = column;
    sortOrder_ = order;
    rebuildVisibleRows();
}

} // namespace catorar::ui
