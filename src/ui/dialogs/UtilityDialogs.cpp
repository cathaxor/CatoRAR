#include "ui/dialogs/UtilityDialogs.h"

#include "core/FormatCapabilities.h"
#include "core/FormatDetector.h"
#include "core/Hasher.h"
#include "platform/windows/WindowsPlatform.h"
#include "ui/models/ArchiveListModel.h"
#include "ui/themes/ThemeManager.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTabBar>
#include <QTabWidget>
#include <QThread>
#include <QVBoxLayout>
#include <thread>

namespace catorar::ui {

// ============================================================================
// PasswordDialog
// ============================================================================
PasswordDialog::PasswordDialog(const QString& archiveName, bool isRetry, QWidget* parent) : QDialog(parent) {
    setWindowTitle("Password Required — CatoRAR");
    setMinimumWidth(360);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(20, 18, 20, 18);
    root->setSpacing(10);
    ThemeManager::addDialogHeading(root, tr("Unlock Archive"));

    auto* lbl = new QLabel(
        isRetry ? tr("The password for %1 was incorrect. Try again.").arg(archiveName)
                : tr("Enter the password for %1.").arg(archiveName),
        this);
    lbl->setTextFormat(Qt::PlainText);
    lbl->setWordWrap(true);
    if (isRetry) lbl->setProperty("badge", "error");
    root->addWidget(lbl);

    passEdit_ = new QLineEdit(this);
    passEdit_->setEchoMode(QLineEdit::Password);
    passEdit_->setPlaceholderText("Archive password");
    root->addWidget(passEdit_);

    auto* showChk = new QCheckBox("Show password", this);
    connect(showChk, &QCheckBox::toggled, this, [this](bool on) {
        passEdit_->setEchoMode(on ? QLineEdit::Normal : QLineEdit::Password);
    });
    root->addWidget(showChk);

    auto* note = new QLabel("Passwords are kept in memory only and never written to logs.", this);
    note->setProperty("secondary", true);
    root->addWidget(note);

    auto* row = new QHBoxLayout();
    row->addStretch(1);
    auto* cancelBtn = new QPushButton("Cancel", this);
    auto* okBtn = new QPushButton("Unlock", this);
    okBtn->setProperty("accent", true);
    row->addWidget(cancelBtn);
    row->addWidget(okBtn);
    root->addLayout(row);

    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);
    passEdit_->setFocus();
}

QString PasswordDialog::password() const {
    return passEdit_->text();
}

// ============================================================================
// ArchiveInfoDialog
// ============================================================================
ArchiveInfoDialog::ArchiveInfoDialog(const ArchiveInfo& info,
                                     const std::vector<ArchiveEntry>& entries,
                                     const ArchiveEngine& engine,
                                     QWidget* parent)
    : QDialog(parent) {
    setObjectName("ArchiveInfoDialog");
    setWindowTitle(tr("Archive Information — CatoRAR"));
    setMinimumSize(560, 400);
    resize(640, 480);

    const bool hasArchive = !info.filePath.empty();
    const QString archivePath = QDir::toNativeSeparators(QString::fromStdWString(info.filePath.wstring()));
    const auto& colors = ThemeManager::currentPalette();
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(24, 20, 24, 18);
    root->setSpacing(16);

    auto* header = new QHBoxLayout();
    header->setSpacing(12);
    auto* icon = new QLabel(this);
    icon->setProperty("infoIcon", true);
    icon->setFixedSize(44, 44);
    icon->setPixmap(ThemeManager::logoIcon().pixmap(QSize(38, 38), devicePixelRatioF()));
    icon->setAlignment(Qt::AlignCenter);
    header->addWidget(icon);

    auto* title = new QLabel(tr("Archive Information"), this);
    title->setProperty("infoRole", "title");
    header->addWidget(title, 1);
    root->addLayout(header);

    auto* tabs = new QTabWidget(this);
    auto* capTab = new QWidget(tabs);
    auto* filter = new QLineEdit(capTab);
    auto* overview = new QWidget(tabs);
    auto* overviewLayout = new QVBoxLayout(overview);
    overviewLayout->setContentsMargins(0, 14, 0, 0);
    overviewLayout->setSpacing(0);

    if (!hasArchive) {
        auto* emptyCard = new QFrame(overview);
        emptyCard->setProperty("infoCard", true);
        auto* emptyLayout = new QVBoxLayout(emptyCard);
        emptyLayout->setContentsMargins(24, 24, 24, 24);
        emptyLayout->setSpacing(8);
        emptyLayout->addStretch();

        auto* emptyTitle = new QLabel(tr("No archive open"), emptyCard);
        emptyTitle->setProperty("infoRole", "heading");
        emptyTitle->setAlignment(Qt::AlignCenter);
        emptyLayout->addWidget(emptyTitle);

        auto* hint = new QLabel(tr("Open an archive to see its properties and check for duplicate files."), emptyCard);
        hint->setAlignment(Qt::AlignCenter);
        hint->setProperty("secondary", true);
        hint->setWordWrap(true);
        emptyLayout->addWidget(hint);
        emptyLayout->addSpacing(8);

        auto* viewFormats = new QPushButton(tr("View format matrix"), emptyCard);
        emptyLayout->addWidget(viewFormats, 0, Qt::AlignHCenter);
        emptyLayout->addStretch();
        overviewLayout->addWidget(emptyCard, 1);
        connect(viewFormats, &QPushButton::clicked, tabs, [tabs, capTab, filter] {
            tabs->setCurrentWidget(capTab);
            filter->setFocus(Qt::OtherFocusReason);
        });
    } else {
        auto* scroll = new QScrollArea(overview);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        auto* content = new QWidget(scroll);
        auto* details = new QVBoxLayout(content);
        details->setContentsMargins(0, 0, 0, 0);
        details->setSpacing(12);
        scroll->setWidget(content);
        overviewLayout->addWidget(scroll, 1);

        auto* metrics = new QHBoxLayout();
        metrics->setSpacing(10);
        auto addMetric = [&](const QString& label, const QString& value) {
            auto* card = new QFrame(content);
            card->setProperty("infoCard", true);
            auto* layout = new QVBoxLayout(card);
            layout->setContentsMargins(14, 10, 14, 10);
            layout->setSpacing(3);
            auto* caption = new QLabel(label, card);
            caption->setProperty("secondary", true);
            auto* reading = new QLabel(value, card);
            reading->setProperty("infoRole", "metric");
            layout->addWidget(caption);
            layout->addWidget(reading);
            metrics->addWidget(card, 1);
        };
        const QString ratio = info.totalUncompressedSize == 0
                                  ? tr("N/A")
                                  : tr("%1%").arg(100.0 * static_cast<double>(info.physicalSize)
                                                          / static_cast<double>(info.totalUncompressedSize), 0, 'f', 1);
        addMetric(tr("Archive size"), ArchiveListModel::formatSize(info.physicalSize));
        addMetric(tr("Uncompressed size"), ArchiveListModel::formatSize(info.totalUncompressedSize));
        addMetric(tr("Compression ratio"), ratio);
        details->addLayout(metrics);

        auto* card = new QFrame(content);
        card->setProperty("infoCard", true);
        auto* cardLayout = new QVBoxLayout(card);
        cardLayout->setContentsMargins(14, 12, 14, 14);
        cardLayout->setSpacing(10);
        auto* name = new QLabel(QFileInfo(archivePath).fileName(), card);
        name->setTextFormat(Qt::PlainText);
        name->setTextInteractionFlags(Qt::TextSelectableByMouse);
        name->setWordWrap(true);
        name->setProperty("infoRole", "heading");
        cardLayout->addWidget(name);

        auto* form = new QFormLayout();
        form->setHorizontalSpacing(18);
        form->setVerticalSpacing(6);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        cardLayout->addLayout(form);
        auto addField = [card, form](const QString& label, QWidget* field) {
            auto* caption = new QLabel(label, card);
            caption->setProperty("secondary", true);
            caption->setBuddy(field);
            form->addRow(caption, field);
        };
        auto addText = [card, &addField](const QString& label, const QString& value) {
            auto* field = new QLabel(value, card);
            field->setTextFormat(Qt::PlainText);
            field->setWordWrap(true);
            field->setTextInteractionFlags(Qt::TextSelectableByMouse);
            addField(label, field);
        };

        auto* path = new QLineEdit(archivePath, card);
        path->setReadOnly(true);
        path->setCursorPosition(0);
        path->setToolTip(QString("<qt>%1</qt>").arg(archivePath.toHtmlEscaped()));
        addField(tr("File path"), path);
        addText(tr("Format"), QString::fromStdString(info.formatName));
        const auto detection = FormatDetector::detectFile(info.filePath);
        if (!detection.signatureDescription.empty()) {
            addText(tr("File signature"), QString::fromStdString(detection.signatureDescription));
        }
        addText(tr("Active backend"), QString::fromStdString(info.backendName));
        addText(tr("Entries"), tr("%1 files, %2 folders").arg(info.fileCount).arg(info.directoryCount));
        addText(tr("Solid archive"), info.isSolid ? tr("Yes") : tr("No"));
        addText(tr("Multi-volume"), info.isMultiVolume ? tr("Yes (%1 volumes)").arg(info.volumeCount) : tr("No"));
        addText(tr("Encrypted"), (info.hasEncryptedEntries || info.hasEncryptedHeaders) ? tr("Yes") : tr("No"));
        if (!info.methodSummary.empty()) addText(tr("Method"), QString::fromStdString(info.methodSummary));
        if (!info.comment.empty()) {
            auto* comment = new QPlainTextEdit(QString::fromStdString(info.comment), card);
            comment->setReadOnly(true);
            comment->setMaximumHeight(90);
            addField(tr("Comment"), comment);
        }
        details->addWidget(card);
        details->addStretch();
    }
    tabs->addTab(overview, tr("Properties"));

    auto makeTable = [](QWidget* parent, const QStringList& headers) {
        auto* table = new QTableWidget(parent);
        table->setColumnCount(static_cast<int>(headers.size()));
        table->setHorizontalHeaderLabels(headers);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setAlternatingRowColors(true);
        table->setShowGrid(false);
        table->setWordWrap(false);
        table->verticalHeader()->hide();
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
        table->horizontalHeader()->setStretchLastSection(true);
        return table;
    };
    auto* dupTab = new QWidget(tabs);
    auto* dupLayout = new QVBoxLayout(dupTab);
    dupLayout->setContentsMargins(0, 14, 0, 0);
    const auto dups = ArchiveEngine::findDuplicates(entries);
    if (dups.empty()) {
        auto* empty = new QLabel(hasArchive ? tr("No matching files found by size and CRC32.")
                                            : tr("Open an archive to check for duplicate files."), dupTab);
        empty->setAlignment(Qt::AlignCenter);
        empty->setProperty("secondary", true);
        dupLayout->addWidget(empty, 1);
    } else {
        auto* description = new QLabel(tr("Files are grouped by matching size and CRC32."), dupTab);
        description->setProperty("secondary", true);
        dupLayout->addWidget(description);
        auto* table = makeTable(dupTab, {tr("CRC32"), tr("Size"), tr("Duplicate paths")});
        table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
        table->setRowCount(static_cast<int>(dups.size()));
        for (int row = 0; row < table->rowCount(); ++row) {
            const auto& group = dups[static_cast<size_t>(row)];
            QStringList paths;
            for (const auto& entry : group.entries) paths << QString::fromStdString(entry.path);
            table->setItem(row, 0, new QTableWidgetItem(QString::fromStdString(Hasher::toHex(group.crc32))));
            table->setItem(row, 1, new QTableWidgetItem(ArchiveListModel::formatSize(group.fileSize)));
            auto* pathItem = new QTableWidgetItem(paths.join("  |  "));
            pathItem->setToolTip(QString("<qt>%1</qt>").arg(paths.join("\n").toHtmlEscaped().replace("\n", "<br>")));
            table->setItem(row, 2, pathItem);
        }
        dupLayout->addWidget(table, 1);
    }
    tabs->addTab(dupTab, hasArchive ? tr("Duplicates (%1)").arg(dups.size()) : tr("Duplicates"));

    auto* capLayout = new QVBoxLayout(capTab);
    capLayout->setContentsMargins(0, 14, 0, 0);
    filter->setPlaceholderText(tr("Filter by format or backend…"));
    filter->setAccessibleName(tr("Filter formats"));
    filter->setClearButtonEnabled(true);
    capLayout->addWidget(filter);

    auto* capTable = makeTable(capTab, {tr("Format"), tr("Open"), tr("Extract"), tr("Create"),
                                        tr("Update"), tr("Encrypt"), tr("Backend")});
    const auto& caps = engine.formatCapabilities();
    capTable->setRowCount(static_cast<int>(caps.size()));
    for (int row = 0; row < capTable->rowCount(); ++row) {
        const auto& capability = caps[static_cast<size_t>(row)];
        capTable->setItem(row, 0, new QTableWidgetItem(
            QString::fromStdString(capability.displayName + " (." + capability.id + ")")));
        const bool supported[] = {capability.canOpen, capability.canExtract, capability.canCreate,
                                  capability.canUpdate, capability.canEncrypt};
        for (int col = 0; col < 5; ++col) {
            auto* item = new QTableWidgetItem(supported[col] ? tr("Yes") : tr("No"));
            item->setTextAlignment(Qt::AlignCenter);
            if (!supported[col]) item->setForeground(colors.textSecondary);
            capTable->setItem(row, col + 1, item);
        }
        capTable->setItem(row, 6, new QTableWidgetItem(QString::fromStdString(capability.preferredBackend)));
    }
    capLayout->addWidget(capTable, 1);
    auto* result = new QLabel(capTab);
    result->setProperty("secondary", true);
    capLayout->addWidget(result);
    auto filterFormats = [capTable, result](const QString& text) {
        const QString query = text.trimmed();
        int visible = 0;
        for (int row = 0; row < capTable->rowCount(); ++row) {
            const bool show = capTable->item(row, 0)->text().contains(query, Qt::CaseInsensitive)
                           || capTable->item(row, 6)->text().contains(query, Qt::CaseInsensitive);
            capTable->setRowHidden(row, !show);
            if (show) ++visible;
        }
        result->setText(visible == 0 ? tr("No matching formats")
                                     : tr("%1 of %2 formats").arg(visible).arg(capTable->rowCount()));
    };
    filterFormats({});
    connect(filter, &QLineEdit::textChanged, capTable, filterFormats);
    tabs->addTab(capTab, tr("Format Matrix"));
    tabs->tabBar()->setExpanding(false);
    connect(tabs, &QTabWidget::currentChanged, this, [tabs] { ThemeManager::reveal(tabs->currentWidget()); });

    root->addWidget(tabs, 1);

    auto* divider = new QFrame(this);
    divider->setObjectName("ArchiveInfoDivider");
    divider->setFixedHeight(1);
    root->addWidget(divider);

    auto* closeBtn = new QPushButton(tr("Close"), this);
    closeBtn->setProperty("accent", true);
    closeBtn->setMinimumWidth(88);
    closeBtn->setAutoDefault(false);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch(1);
    btnRow->addWidget(closeBtn);
    root->addLayout(btnRow);
}

// ============================================================================
// SearchArchiveDialog
// ============================================================================
SearchArchiveDialog::SearchArchiveDialog(const std::vector<ArchiveEntry>& entries, QWidget* parent)
    : QDialog(parent), entries_(entries) {
    setWindowTitle("Search Inside Archive — CatoRAR");
    setMinimumSize(520, 360);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(24, 20, 24, 20);
    root->setSpacing(10);
    ThemeManager::addDialogHeading(root, tr("Search Inside Archive"));

    auto* top = new QHBoxLayout();
    queryEdit_ = new QLineEdit(this);
    queryEdit_->setPlaceholderText("Type filename or path substring...");
    auto* findBtn = new QPushButton("Search", this);
    findBtn->setProperty("accent", true);
    top->addWidget(queryEdit_, 1);
    top->addWidget(findBtn);
    root->addLayout(top);

    countLabel_ = new QLabel(this);
    countLabel_->setProperty("secondary", true);
    root->addWidget(countLabel_);

    table_ = new QTableWidget(this);
    table_->setColumnCount(3);
    table_->setHorizontalHeaderLabels({"Path", "Size", "CRC32"});
    table_->horizontalHeader()->setStretchLastSection(false);
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->setAlternatingRowColors(true);
    table_->setShowGrid(false);
    table_->verticalHeader()->hide();
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    root->addWidget(table_, 1);

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch(1);
    auto* closeBtn = new QPushButton("Close", this);
    auto* extractSelBtn = new QPushButton("Extract Selected...", this);
    extractSelBtn->setProperty("accent", true);
    extractSelBtn->setEnabled(false);
    btnRow->addWidget(closeBtn);
    btnRow->addWidget(extractSelBtn);
    root->addLayout(btnRow);

    connect(findBtn, &QPushButton::clicked, this, &SearchArchiveDialog::runSearch);
    connect(queryEdit_, &QLineEdit::textChanged, this, &SearchArchiveDialog::runSearch);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(table_->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this, extractSelBtn] {
        extractSelBtn->setEnabled(!table_->selectionModel()->selectedRows().isEmpty());
    });
    connect(extractSelBtn, &QPushButton::clicked, this, &QDialog::accept);

    runSearch();
}

void SearchArchiveDialog::runSearch() {
    const auto matches = ArchiveEngine::searchEntries(entries_, queryEdit_->text().toStdString(), false);
    table_->clearSelection();
    countLabel_->setText(QString("%1 matching entries").arg(matches.size()));
    table_->setRowCount(static_cast<int>(matches.size()));
    for (int r = 0; r < static_cast<int>(matches.size()); ++r) {
        const auto& e = matches[static_cast<size_t>(r)];
        table_->setItem(r, 0, new QTableWidgetItem(QString::fromUtf8(e.path.data(), static_cast<qsizetype>(e.path.size()))));
        table_->setItem(r, 1, new QTableWidgetItem(ArchiveListModel::formatSize(e.uncompressedSize)));
        table_->setItem(r, 2, new QTableWidgetItem(e.hasCrc ? QString::fromStdString(Hasher::toHex(e.crc32)) : "-"));
    }
}

QStringList SearchArchiveDialog::selectedMatchedPaths() const {
    QStringList out;
    for (const auto& idx : table_->selectionModel()->selectedRows()) {
        out << table_->item(idx.row(), 0)->text();
    }
    return out;
}

// ============================================================================
// BenchmarkDialog
// ============================================================================
BenchmarkDialog::BenchmarkDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle("Compression Benchmark — CatoRAR");
    setMinimumSize(480, 280);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(24, 20, 24, 20);
    root->setSpacing(10);
    ThemeManager::addDialogHeading(root, tr("Compression Benchmark"));

    statusLabel_ = new QLabel("Measures real in-memory compression & decompression throughput on 16 MiB structured data.", this);
    statusLabel_->setProperty("secondary", true);
    statusLabel_->setWordWrap(true);
    root->addWidget(statusLabel_);

    table_ = new QTableWidget(this);
    table_->setColumnCount(5);
    table_->setHorizontalHeaderLabels({"Algorithm", "Threads", "Compress (MB/s)", "Decompress (MB/s)", "Ratio"});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setAlternatingRowColors(true);
    table_->setShowGrid(false);
    table_->verticalHeader()->hide();
    root->addWidget(table_, 1);

    auto* row = new QHBoxLayout();
    runBtn_ = new QPushButton("Run Benchmark", this);
    runBtn_->setProperty("accent", true);
    auto* closeBtn = new QPushButton("Close", this);
    row->addWidget(runBtn_);
    row->addStretch(1);
    row->addWidget(closeBtn);
    root->addLayout(row);

    connect(runBtn_, &QPushButton::clicked, this, &BenchmarkDialog::runBench);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
}

void BenchmarkDialog::runBench() {
    statusLabel_->setText("Running benchmark (Zstandard, Deflate, LZMA2)...");
    runBtn_->setEnabled(false);
    table_->setRowCount(0);
    auto result = std::make_shared<decltype(ArchiveEngine::runBenchmark(0, 0))>();
    auto* task = QThread::create([result] { *result = ArchiveEngine::runBenchmark(0, 16ULL * 1024 * 1024); });
    connect(task, &QThread::finished, this, [this, result] {
        runBtn_->setEnabled(true);
        if (!result->ok()) {
            statusLabel_->setText("Benchmark failed: " + QString::fromStdString(result->error.message));
            return;
        }
        table_->setRowCount(static_cast<int>(result->value->size()));
        for (int r = 0; r < table_->rowCount(); ++r) {
            const auto& b = (*result->value)[static_cast<size_t>(r)];
            table_->setItem(r, 0, new QTableWidgetItem(QString::fromStdString(b.methodName)));
            table_->setItem(r, 1, new QTableWidgetItem(QString::number(b.threadsUsed)));
            table_->setItem(r, 2, new QTableWidgetItem(QString::number(b.compressMBPerSec, 'f', 1)));
            table_->setItem(r, 3, new QTableWidgetItem(QString::number(b.decompressMBPerSec, 'f', 1)));
            table_->setItem(r, 4, new QTableWidgetItem(QString("%1%").arg(QString::number(b.compressionRatioPercent, 'f', 1))));
        }
        statusLabel_->setText("Benchmark complete.");
    }, Qt::QueuedConnection);
    connect(task, &QThread::finished, task, &QObject::deleteLater);
    task->start();
}

// ============================================================================
// ConvertArchiveDialog
// ============================================================================
ConvertArchiveDialog::ConvertArchiveDialog(const QString& sourceArchive, bool sevenZipAvailable, QWidget* parent)
    : QDialog(parent) {
    setWindowTitle("Convert Archive — CatoRAR");
    setMinimumWidth(430);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(24, 20, 24, 20);
    root->setSpacing(10);
    ThemeManager::addDialogHeading(root, tr("Convert Archive"), QFileInfo(sourceArchive).fileName());

    auto* form = new QFormLayout();
    auto* sourceEdit = new QLineEdit(sourceArchive, this);
    sourceEdit->setReadOnly(true);
    form->addRow("Source:", sourceEdit);

    fmtCombo_ = new QComboBox(this);
    for (const auto& c : FormatCapabilities::all(sevenZipAvailable)) {
        if (!c.canCreate) continue;
        fmtCombo_->addItem(QString::fromStdString(c.displayName + " (." + c.id + ")"), static_cast<int>(c.format));
    }
    form->addRow("Target Format:", fmtCombo_);

    lvlCombo_ = new QComboBox(this);
    lvlCombo_->addItem("Store", static_cast<int>(CompressionLevel::Store));
    lvlCombo_->addItem("Fast", static_cast<int>(CompressionLevel::Fast));
    lvlCombo_->addItem("Normal", static_cast<int>(CompressionLevel::Normal));
    lvlCombo_->addItem("Maximum", static_cast<int>(CompressionLevel::Maximum));
    lvlCombo_->addItem("Ultra", static_cast<int>(CompressionLevel::Ultra));
    lvlCombo_->setCurrentIndex(2);
    form->addRow("Level:", lvlCombo_);

    QFileInfo fi(sourceArchive);
    outEdit_ = new QLineEdit(QDir::toNativeSeparators(fi.dir().filePath(fi.completeBaseName() + "_converted.7z")), this);
    auto* outRow = new QHBoxLayout();
    auto* browseBtn = new QPushButton("Browse...", this);
    outRow->addWidget(outEdit_, 1);
    outRow->addWidget(browseBtn);
    form->addRow("Output Path:", outRow);
    root->addLayout(form);

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch(1);
    auto* cancelBtn = new QPushButton("Cancel", this);
    auto* okBtn = new QPushButton("Convert", this);
    okBtn->setProperty("accent", true);
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(okBtn);
    root->addLayout(btnRow);

    connect(browseBtn, &QPushButton::clicked, this, [this] {
        const QString p = QFileDialog::getSaveFileName(this, "Target Archive", outEdit_->text());
        if (!p.isEmpty()) outEdit_->setText(QDir::toNativeSeparators(p));
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);
}

CreateOptions ConvertArchiveDialog::targetOptions() const {
    CreateOptions opts;
    opts.outputPath = std::filesystem::path(outEdit_->text().trimmed().toStdWString());
    opts.format = static_cast<ArchiveFormat>(fmtCombo_->currentData().toInt());
    opts.level = static_cast<CompressionLevel>(lvlCombo_->currentData().toInt());
    opts.testAfterCreation = true;
    return opts;
}

// ============================================================================
// ChecksumDialog
// ============================================================================
ChecksumDialog::ChecksumDialog(const QString& filePath, QWidget* parent) : QDialog(parent) {
    setWindowTitle("Calculate Checksum — CatoRAR");
    setMinimumWidth(480);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(24, 20, 24, 20);
    root->setSpacing(10);
    ThemeManager::addDialogHeading(root, tr("Calculate Checksum"), QFileInfo(filePath).fileName());

    auto res = Hasher::hashFile(std::filesystem::path(filePath.toStdWString()));
    auto* form = new QFormLayout();
    auto* fileEdit = new QLineEdit(filePath, this);
    fileEdit->setReadOnly(true);
    form->addRow("File:", fileEdit);

    QString crcStr = "Error";
    QString shaStr = "Error";
    if (res.ok()) {
        form->addRow("Size:", new QLabel(QString("%1 (%2 bytes)").arg(ArchiveListModel::formatSize(res.value->bytesProcessed)).arg(res.value->bytesProcessed), this));
        crcStr = QString::fromStdString(res.value->crc32Hex);
        shaStr = QString::fromStdString(res.value->sha256Hex);
    } else {
        form->addRow("Error:", new QLabel(QString::fromStdString(res.error.message), this));
    }

    auto* crcEdit = new QLineEdit(crcStr, this);
    crcEdit->setReadOnly(true);
    auto* shaEdit = new QLineEdit(shaStr, this);
    shaEdit->setReadOnly(true);
    form->addRow("CRC32:", crcEdit);
    form->addRow("SHA-256:", shaEdit);

    auto* verifyEdit = new QLineEdit(this);
    verifyEdit->setEnabled(res.ok());
    verifyEdit->setPlaceholderText("Paste expected CRC32 or SHA-256 to verify...");
    auto* verifyBadge = new QLabel("", this);
    connect(verifyEdit, &QLineEdit::textChanged, this, [verifyBadge, crcStr, shaStr](const QString& txt) {
        const QString t = txt.trimmed();
        if (t.isEmpty()) { verifyBadge->clear(); return; }
        if (t.compare(crcStr, Qt::CaseInsensitive) == 0 || t.compare(shaStr, Qt::CaseInsensitive) == 0) {
            verifyBadge->setText("MATCH VERIFIED");
            verifyBadge->setProperty("badge", "success");
        } else {
            verifyBadge->setText("MISMATCH");
            verifyBadge->setProperty("badge", "error");
        }
        verifyBadge->style()->unpolish(verifyBadge);
        verifyBadge->style()->polish(verifyBadge);
    });
    form->addRow("Compare:", verifyEdit);
    form->addRow("", verifyBadge);
    root->addLayout(form);

    auto* row = new QHBoxLayout();
    auto* copyBtn = new QPushButton("Copy SHA-256", this);
    copyBtn->setEnabled(res.ok());
    connect(copyBtn, &QPushButton::clicked, this, [shaStr] { QApplication::clipboard()->setText(shaStr); });
    auto* closeBtn = new QPushButton("Close", this);
    closeBtn->setProperty("accent", true);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    row->addWidget(copyBtn);
    row->addStretch(1);
    row->addWidget(closeBtn);
    root->addLayout(row);
}

// ============================================================================
// SettingsDialog (6 Categories)
// ============================================================================
SettingsDialog::SettingsDialog(const AppSettings& current,
                               const ArchiveEngine& engine,
                               const QString& guiExePath,
                               QWidget* parent)
    : QDialog(parent), working_(current), engine_(engine), guiExePath_(guiExePath) {
    setWindowTitle("Settings — CatoRAR");
    setMinimumSize(640, 440);
    resize(700, 500);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(24, 20, 24, 20);
    outer->setSpacing(12);
    ThemeManager::addDialogHeading(outer, tr("Settings"));

    auto* body = new QHBoxLayout();
    navList_ = new QListWidget(this);
    navList_->setAccessibleName(tr("Settings categories"));
    navList_->setMinimumWidth(132);
    navList_->setMaximumWidth(220);
    navList_->addItems({"Appearance", "Compression", "Extraction", "Integration", "Advanced", "About"});
    body->addWidget(navList_);

    pages_ = new QStackedWidget(this);
    const auto addPage = [this](QWidget* page) {
        auto* scroll = new QScrollArea(pages_);
        scroll->setProperty("workspaceScroll", true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        scroll->setWidget(page);
        pages_->addWidget(scroll);
    };
    body->addWidget(pages_, 1);
    outer->addLayout(body, 1);

    // --- Page 0: Appearance ---
    auto* appPage = new QWidget(pages_);
    auto* appForm = new QFormLayout(appPage);
    auto* themeCombo = new QComboBox(appPage);
    themeCombo->addItems({"Dark", "Light", "Follow Windows System"});
    themeCombo->setCurrentIndex(static_cast<int>(working_.themeMode));
    appForm->addRow("Theme:", themeCombo);

    auto* accentRow = new QHBoxLayout();
    auto* accentEdit = new QLineEdit(QString::fromStdString(working_.accentColorHex), appPage);
    auto* pickColorBtn = new QPushButton("Pick Color...", appPage);
    connect(pickColorBtn, &QPushButton::clicked, this, [this, accentEdit] {
        QColor c = QColorDialog::getColor(QColor(accentEdit->text()), this, "Choose Accent Color");
        if (c.isValid()) accentEdit->setText(c.name());
    });
    accentRow->addWidget(accentEdit, 1);
    accentRow->addWidget(pickColorBtn);
    appForm->addRow("Accent Color:", accentRow);

    auto* sysAccentChk = new QCheckBox("Use Windows system accent color", appPage);
    sysAccentChk->setChecked(working_.useSystemAccentColor);
    appForm->addRow("", sysAccentChk);

    auto* micaChk = new QCheckBox("Enable Windows 11 Mica backdrop (fallback on Windows 10)", appPage);
    micaChk->setChecked(working_.enableMicaBackdrop);
    appForm->addRow("", micaChk);

    auto* fontSpin = new QSpinBox(appPage);
    fontSpin->setRange(8, 16);
    fontSpin->setValue(working_.fontSizePt);
    appForm->addRow("Font Size (pt):", fontSpin);

    auto* densCombo = new QComboBox(appPage);
    densCombo->addItems({"Compact", "Normal", "Comfortable"});
    densCombo->setCurrentIndex(static_cast<int>(working_.density));
    appForm->addRow("UI Density:", densCombo);

    auto* viewCombo = new QComboBox(appPage);
    viewCombo->addItems({"Details", "List", "Large Icons", "Small Icons", "Grid"});
    viewCombo->setCurrentIndex(static_cast<int>(working_.defaultViewMode));
    appForm->addRow("Default View Mode:", viewCombo);

    auto* langCombo = new QComboBox(appPage);
    langCombo->addItem("English (en)", "en");
    langCombo->addItem("বাংলা — Bangla (bn)", "bn");
    langCombo->setCurrentIndex(working_.language == "bn" ? 1 : 0);
    appForm->addRow("Language:", langCombo);

    auto* animChk = new QCheckBox("Enable subtle UI animations", appPage);
    animChk->setChecked(working_.enableAnimations);
    appForm->addRow("", animChk);
    addPage(appPage);

    // --- Page 1: Compression ---
    auto* compPage = new QWidget(pages_);
    auto* compForm = new QFormLayout(compPage);
    auto* defFmtCombo = new QComboBox(compPage);
    for (const auto& c : engine_.formatCapabilities()) {
        if (c.canCreate) defFmtCombo->addItem(QString::fromStdString(c.displayName), static_cast<int>(c.format));
    }
    for (int i = 0; i < defFmtCombo->count(); ++i) {
        if (static_cast<ArchiveFormat>(defFmtCombo->itemData(i).toInt()) == working_.defaultFormat) {
            defFmtCombo->setCurrentIndex(i);
            break;
        }
    }
    compForm->addRow("Default Format:", defFmtCombo);

    auto* defLvlCombo = new QComboBox(compPage);
    defLvlCombo->addItem("Store", static_cast<int>(CompressionLevel::Store));
    defLvlCombo->addItem("Fastest", static_cast<int>(CompressionLevel::Fastest));
    defLvlCombo->addItem("Fast", static_cast<int>(CompressionLevel::Fast));
    defLvlCombo->addItem("Normal", static_cast<int>(CompressionLevel::Normal));
    defLvlCombo->addItem("Maximum", static_cast<int>(CompressionLevel::Maximum));
    defLvlCombo->addItem("Ultra", static_cast<int>(CompressionLevel::Ultra));
    defLvlCombo->setCurrentIndex(3);
    compForm->addRow("Default Level:", defLvlCombo);

    auto* threadSpin = new QSpinBox(compPage);
    threadSpin->setRange(0, static_cast<int>(std::max(1u, std::thread::hardware_concurrency())));
    threadSpin->setSpecialValueText("Auto (All CPU Cores)");
    threadSpin->setValue(static_cast<int>(working_.cpuThreadLimit));
    compForm->addRow("CPU Thread Limit:", threadSpin);
    addPage(compPage);

    // --- Page 2: Extraction ---
    auto* extPage = new QWidget(pages_);
    auto* extForm = new QFormLayout(extPage);
    auto* defExtEdit = new QLineEdit(QString::fromStdString(working_.defaultExtractPath), extPage);
    extForm->addRow("Default Extract Path:", defExtEdit);

    auto* ovCombo = new QComboBox(extPage);
    ovCombo->addItems({"Ask before overwrite", "Overwrite all", "Skip existing", "Auto rename", "Replace older"});
    ovCombo->setCurrentIndex(static_cast<int>(working_.defaultOverwritePolicy));
    extForm->addRow("Default Overwrite:", ovCombo);

    auto* openAfterChk = new QCheckBox("Open destination folder after extraction", extPage);
    openAfterChk->setChecked(working_.openFolderAfterExtract);
    extForm->addRow("", openAfterChk);

    auto* presTimeChk = new QCheckBox("Preserve file timestamps", extPage);
    presTimeChk->setChecked(working_.preserveTimestamps);
    extForm->addRow("", presTimeChk);
    addPage(extPage);

    // --- Page 3: Windows Integration ---
    auto* intPage = new QWidget(pages_);
    auto* intLayout = new QVBoxLayout(intPage);
    auto* ctxEnableChk = new QCheckBox("Enable Windows Explorer Context Menu (Per-User HKCU, no UAC required)", intPage);
    ctxEnableChk->setChecked(working_.contextMenu.enabled);
    intLayout->addWidget(ctxEnableChk);

    auto* ctxBox = new QGroupBox("Context Menu Entries", intPage);
    auto* ctxGrid = new QVBoxLayout(ctxBox);
    auto* cOpen = new QCheckBox("Open with CatoRAR", ctxBox); cOpen->setChecked(working_.contextMenu.openWithCatoRAR);
    auto* cAdd = new QCheckBox("Add to archive...", ctxBox); cAdd->setChecked(working_.contextMenu.addToArchive);
    auto* cZip = new QCheckBox("Add to ZIP", ctxBox); cZip->setChecked(working_.contextMenu.addToZip);
    auto* c7z = new QCheckBox("Add to 7Z", ctxBox); c7z->setChecked(working_.contextMenu.addTo7z);
    auto* cExF = new QCheckBox("Extract files...", ctxBox); cExF->setChecked(working_.contextMenu.extractFiles);
    auto* cExH = new QCheckBox("Extract here", ctxBox); cExH->setChecked(working_.contextMenu.extractHere);
    auto* cExD = new QCheckBox("Extract to folder", ctxBox); cExD->setChecked(working_.contextMenu.extractToFolder);
    auto* cTst = new QCheckBox("Test archive", ctxBox); cTst->setChecked(working_.contextMenu.testArchive);
    auto* cHsh = new QCheckBox("Calculate checksum (CRC32 / SHA-256)", ctxBox); cHsh->setChecked(working_.contextMenu.calculateChecksum);
    for (auto* cb : {cOpen, cAdd, cZip, c7z, cExF, cExH, cExD, cTst, cHsh}) ctxGrid->addWidget(cb);
    intLayout->addWidget(ctxBox);

    auto* assocBtn = new QPushButton("Register Archive File Associations (OpenWith / Default Apps)", intPage);
    connect(assocBtn, &QPushButton::clicked, this, [this] {
        std::vector<std::string> exts = {".zip", ".7z", ".rar", ".tar", ".gz", ".bz2", ".xz", ".zst", ".lz4", ".iso", ".cab"};
        auto err = WindowsPlatform::registerUserFileAssociations(exts, std::filesystem::path(guiExePath_.toStdWString()));
        if (err.ok()) {
            QMessageBox::information(this, "File Associations",
                                     "Registered CatoRAR under Windows per-user OpenWith & Default Apps.\n"
                                     "Existing defaults were NOT forcibly changed.");
        }
    });
    intLayout->addWidget(assocBtn);
    if (SettingsStore::isPortableMode()) {
        auto* portNote = new QLabel("Portable Mode active: registry integration is opt-in only.", intPage);
        portNote->setProperty("badge", "warning");
        intLayout->addWidget(portNote);
    }
    intLayout->addStretch(1);
    addPage(intPage);

    // --- Page 4: Advanced & Security ---
    auto* advPage = new QWidget(pages_);
    auto* advForm = new QFormLayout(advPage);
    auto* motwChk = new QCheckBox("Preserve Windows Mark-of-the-Web (Zone.Identifier) on extracted files", advPage);
    motwChk->setChecked(working_.securityLimits.preserveMarkOfTheWeb);
    advForm->addRow("", motwChk);

    auto* cleanTmpChk = new QCheckBox("Clean temporary CatoRAR directories on exit", advPage);
    cleanTmpChk->setChecked(working_.autoCleanTempOnExit);
    advForm->addRow("", cleanTmpChk);

    auto* logChk = new QCheckBox("Enable diagnostic logging (passwords are never logged)", advPage);
    logChk->setChecked(working_.enableLogging);
    advForm->addRow("", logChk);

    auto* restoreTabsChk = new QCheckBox("Restore open tabs on startup", advPage);
    restoreTabsChk->setChecked(working_.restoreTabsOnStartup);
    advForm->addRow("", restoreTabsChk);

    auto* bombSpin = new QSpinBox(advPage);
    bombSpin->setRange(20, 2000);
    bombSpin->setValue(static_cast<int>(working_.securityLimits.maxCompressionRatio));
    bombSpin->setSuffix(" : 1 max decompression ratio");
    advForm->addRow("Archive Bomb Guard:", bombSpin);

    auto* ioRow = new QHBoxLayout();
    auto* expBtn = new QPushButton("Export Settings...", advPage);
    auto* impBtn = new QPushButton("Import Settings...", advPage);
    auto* rstBtn = new QPushButton("Reset Defaults", advPage);
    connect(expBtn, &QPushButton::clicked, this, [this] {
        const QString p = QFileDialog::getSaveFileName(this, "Export Settings", "catorar-settings.ini", "INI (*.ini)");
        if (!p.isEmpty()) SettingsStore::save(working_, std::filesystem::path(p.toStdWString()));
    });
    connect(impBtn, &QPushButton::clicked, this, [this] {
        const QString p = QFileDialog::getOpenFileName(this, "Import Settings", "", "INI (*.ini)");
        if (!p.isEmpty()) {
            working_ = SettingsStore::load(std::filesystem::path(p.toStdWString()));
            QMessageBox::information(this, "Imported", "Settings imported. Click Apply or OK to activate.");
        }
    });
    connect(rstBtn, &QPushButton::clicked, this, [this] {
        working_ = AppSettings::defaults();
        QMessageBox::information(this, "Reset", "Settings reset to defaults. Click OK to apply.");
    });
    ioRow->addWidget(expBtn);
    ioRow->addWidget(impBtn);
    ioRow->addWidget(rstBtn);
    advForm->addRow("Configuration:", ioRow);
    addPage(advPage);

    // --- Page 5: About ---
    auto* aboutPage = new QWidget(pages_);
    auto* abLayout = new QVBoxLayout(aboutPage);
    auto* abTop = new QHBoxLayout();
    auto* logo = new QLabel(aboutPage);
    QPixmap abLogo = QPixmap(QStringLiteral(":/branding/catorar-128.png"))
                         .scaled(64 * devicePixelRatioF(), 64 * devicePixelRatioF(),
                                 Qt::KeepAspectRatio, Qt::SmoothTransformation);
    abLogo.setDevicePixelRatio(devicePixelRatioF());
    logo->setPixmap(abLogo);
    logo->setFixedSize(66, 66);
    abTop->addWidget(logo);
    auto* abTxt = new QLabel(
        QString("<h2>CatoRAR %1</h2>"
                "Developer: <b>%2</b><br>"
                "Website: <a href=\"%3\">%3</a><br>"
                "OS: %4<br>"
                "Architecture: 100% Rust Backend & Shell Extension + Native Qt 6 GUI<br>"
                "License: MIT License (Qt 6 LGPL-3.0, 7-Zip LGPL-2.1)")
            .arg(kAppVersion, kAppDeveloper, kAppWebsite, QString::fromStdString(WindowsPlatform::osVersionSummary())),
        aboutPage);
    abTxt->setOpenExternalLinks(true);
    abTop->addWidget(abTxt, 1);
    abLayout->addLayout(abTop);

    QString backendText = "Active Rust Compression & Archive Backends:\n";
    for (const auto& b : engine_.backendStatuses()) {
        backendText += QString("  • %1: %2 (%3)\n")
                           .arg(QString::fromStdString(b.name),
                                QString::fromStdString(b.version),
                                QString::fromStdString(b.detail));
    }
    backendText += "\nThird-Party Open-Source Acknowledgements:\n"
                   "  • Rust Core Engine (catorar_engine.dll), CLI (catorar-cli.exe) & COM Shell Extension (CatoRARShellExt.dll)\n"
                   "  • Rust Crates: zip, tar, flate2, bzip2, xz2, zstd (zstdmt), lz4_flex, crc32fast, sha2, windows-sys\n"
                   "  • 7-Zip 7z.dll COM Runtime (LGPL-2.1 + unRAR decompression restriction, Igor Pavlov)\n"
                   "  • Qt 6 Widgets / SVG (LGPL-3.0, The Qt Company)\n"
                   "  • Windows CNG & DPAPI for cryptographic RNG and optional secret protection\n";
    auto* licEdit = new QPlainTextEdit(backendText, aboutPage);
    licEdit->setReadOnly(true);
    abLayout->addWidget(licEdit, 1);
    addPage(aboutPage);

    connect(navList_, &QListWidget::currentRowChanged, pages_, &QStackedWidget::setCurrentIndex);
    connect(pages_, &QStackedWidget::currentChanged, this, [this] { ThemeManager::reveal(pages_->currentWidget()); });
    navList_->setCurrentRow(0);

    auto collect = [=]() {
        working_.themeMode = static_cast<ThemeMode>(themeCombo->currentIndex());
        working_.accentColorHex = accentEdit->text().trimmed().toStdString();
        working_.useSystemAccentColor = sysAccentChk->isChecked();
        working_.enableMicaBackdrop = micaChk->isChecked();
        working_.fontSizePt = fontSpin->value();
        working_.density = static_cast<UiDensity>(densCombo->currentIndex());
        working_.defaultViewMode = static_cast<BrowserViewMode>(viewCombo->currentIndex());
        working_.language = langCombo->currentData().toString().toStdString();
        working_.enableAnimations = animChk->isChecked();

        working_.defaultFormat = static_cast<ArchiveFormat>(defFmtCombo->currentData().toInt());
        working_.defaultLevel = static_cast<CompressionLevel>(defLvlCombo->currentData().toInt());
        working_.cpuThreadLimit = static_cast<uint32_t>(threadSpin->value());

        working_.defaultExtractPath = defExtEdit->text().trimmed().toStdString();
        working_.defaultOverwritePolicy = static_cast<OverwritePolicy>(ovCombo->currentIndex());
        working_.openFolderAfterExtract = openAfterChk->isChecked();
        working_.preserveTimestamps = presTimeChk->isChecked();

        working_.contextMenu.enabled = ctxEnableChk->isChecked();
        working_.contextMenu.openWithCatoRAR = cOpen->isChecked();
        working_.contextMenu.addToArchive = cAdd->isChecked();
        working_.contextMenu.addToZip = cZip->isChecked();
        working_.contextMenu.addTo7z = c7z->isChecked();
        working_.contextMenu.extractFiles = cExF->isChecked();
        working_.contextMenu.extractHere = cExH->isChecked();
        working_.contextMenu.extractToFolder = cExD->isChecked();
        working_.contextMenu.testArchive = cTst->isChecked();
        working_.contextMenu.calculateChecksum = cHsh->isChecked();

        working_.securityLimits.preserveMarkOfTheWeb = motwChk->isChecked();
        working_.autoCleanTempOnExit = cleanTmpChk->isChecked();
        working_.enableLogging = logChk->isChecked();
        working_.restoreTabsOnStartup = restoreTabsChk->isChecked();
        working_.securityLimits.maxCompressionRatio = static_cast<double>(bombSpin->value());

        WindowsPlatform::applyExplorerContextMenu(working_.contextMenu, std::filesystem::path(guiExePath_.toStdWString()));
    };

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch(1);
    auto* applyBtn = new QPushButton("Apply", this);
    auto* cancelBtn = new QPushButton("Cancel", this);
    auto* okBtn = new QPushButton("OK", this);
    okBtn->setProperty("accent", true);
    btnRow->addWidget(applyBtn);
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(okBtn);
    outer->addLayout(btnRow);

    connect(applyBtn, &QPushButton::clicked, this, [this, collect] {
        collect();
        emit settingsApplied(working_);
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(okBtn, &QPushButton::clicked, this, [this, collect] {
        collect();
        emit settingsApplied(working_);
        accept();
    });
}

} // namespace catorar::ui
