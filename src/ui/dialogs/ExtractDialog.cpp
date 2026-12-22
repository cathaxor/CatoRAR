#include "ui/dialogs/ExtractDialog.h"
#include "ui/themes/ThemeManager.h"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace catorar::ui {

ExtractDialog::ExtractDialog(const QString& archivePath,
                             const QStringList& selectedEntries,
                             const AppSettings& settings,
                             QWidget* parent)
    : QDialog(parent), archivePath_(archivePath), selectedEntries_(selectedEntries) {
    setWindowTitle("Extract Archive — CatoRAR");
    setMinimumWidth(540);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(24, 20, 24, 20);
    root->setSpacing(12);

    QFileInfo fi(archivePath);
    ThemeManager::addDialogHeading(root, tr("Extract Archive"), fi.fileName());
    const QString namedFolder = QDir::toNativeSeparators(fi.dir().filePath(fi.completeBaseName()));
    const QString hereFolder = QDir::toNativeSeparators(fi.absolutePath());

    // Destination row
    auto* destRow = new QHBoxLayout();
    destCombo_ = new QComboBox(this);
    destCombo_->setEditable(true);
    destCombo_->addItem(namedFolder);
    destCombo_->addItem(hereFolder);
    if (!settings.defaultExtractPath.empty()) {
        destCombo_->addItem(QString::fromStdString(settings.defaultExtractPath));
    }
    for (const auto& r : settings.recentExtractDestinations) {
        const QString qr = QString::fromStdString(r);
        if (destCombo_->findText(qr) < 0) destCombo_->addItem(qr);
    }
    auto* browseBtn = new QPushButton("Browse...", this);
    destRow->addWidget(new QLabel("Destination:", this));
    destRow->addWidget(destCombo_, 1);
    destRow->addWidget(browseBtn);
    root->addLayout(destRow);

    // Quick folder buttons
    auto* quickRow = new QHBoxLayout();
    auto* hereBtn = new QPushButton("Extract Here", this);
    auto* folderBtn = new QPushButton(tr("Use archive folder"), this);
    folderBtn->setToolTip(namedFolder);
    quickRow->addWidget(hereBtn);
    quickRow->addWidget(folderBtn);
    quickRow->addStretch(1);
    root->addLayout(quickRow);

    // Scope & Overwrite options
    auto* scopeGroup = new QGroupBox("Extraction Options", this);
    auto* form = new QFormLayout(scopeGroup);

    auto* scopeRow = new QHBoxLayout();
    allRadio_ = new QRadioButton("Extract all files", scopeGroup);
    selectedRadio_ = new QRadioButton(QString("Extract selected (%1)").arg(selectedEntries_.size()), scopeGroup);
    selectedRadio_->setEnabled(!selectedEntries_.isEmpty());
    if (!selectedEntries_.isEmpty()) selectedRadio_->setChecked(true);
    else allRadio_->setChecked(true);
    scopeRow->addWidget(allRadio_);
    scopeRow->addWidget(selectedRadio_);
    scopeRow->addStretch(1);
    form->addRow("Scope:", scopeRow);

    overwriteCombo_ = new QComboBox(scopeGroup);
    overwriteCombo_->addItem("Ask before overwrite", static_cast<int>(OverwritePolicy::Ask));
    overwriteCombo_->addItem("Overwrite all existing files", static_cast<int>(OverwritePolicy::OverwriteAll));
    overwriteCombo_->addItem("Skip existing files", static_cast<int>(OverwritePolicy::SkipExisting));
    overwriteCombo_->addItem("Rename automatically", static_cast<int>(OverwritePolicy::AutoRename));
    overwriteCombo_->addItem("Replace only older files", static_cast<int>(OverwritePolicy::ReplaceOlder));
    overwriteCombo_->setCurrentIndex(static_cast<int>(settings.defaultOverwritePolicy));
    form->addRow("Overwrite Policy:", overwriteCombo_);

    passEdit_ = new QLineEdit(scopeGroup);
    passEdit_->setEchoMode(QLineEdit::Password);
    passEdit_->setPlaceholderText("Optional password (prompted automatically if needed)");
    form->addRow("Password:", passEdit_);

    preservePathsCheck_ = new QCheckBox("Preserve directory structure", scopeGroup);
    preservePathsCheck_->setChecked(true);
    openAfterCheck_ = new QCheckBox("Open destination folder after extraction", scopeGroup);
    openAfterCheck_->setChecked(settings.openFolderAfterExtract);
    deleteArchiveCheck_ = new QCheckBox("Delete original archive after verified successful extraction", scopeGroup);
    deleteArchiveCheck_->setChecked(false);

    form->addRow(preservePathsCheck_);
    form->addRow(openAfterCheck_);
    form->addRow(deleteArchiveCheck_);
    root->addWidget(scopeGroup);

    auto* secNote = new QLabel("Protected against Zip Slip, absolute paths, NTFS ADS, symlinks, and archive bombs.", this);
    secNote->setWordWrap(true);
    secNote->setProperty("secondary", true);
    root->addWidget(secNote);

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch(1);
    auto* cancelBtn = new QPushButton("Cancel", this);
    auto* okBtn = new QPushButton("Extract", this);
    okBtn->setProperty("accent", true);
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(okBtn);
    root->addLayout(btnRow);

    connect(hereBtn, &QPushButton::clicked, this, [this, hereFolder] { destCombo_->setCurrentText(hereFolder); });
    connect(folderBtn, &QPushButton::clicked, this, [this, namedFolder] { destCombo_->setCurrentText(namedFolder); });
    connect(browseBtn, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, "Choose Extraction Folder", destCombo_->currentText());
        if (!dir.isEmpty()) destCombo_->setCurrentText(QDir::toNativeSeparators(dir));
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(okBtn, &QPushButton::clicked, this, [this] {
        if (destCombo_->currentText().trimmed().isEmpty()) {
            QMessageBox::warning(this, "Missing Destination", "Please select a destination folder.");
            return;
        }
        if (deleteArchiveCheck_->isChecked()) {
            if (QMessageBox::warning(this, "Confirm Archive Deletion",
                                     "The original archive will be permanently deleted after verified extraction. Continue?",
                                     QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) {
                return;
            }
        }
        accept();
    });
}

ExtractOptions ExtractDialog::buildOptions() const {
    ExtractOptions opts;
    opts.destinationDir = std::filesystem::path(destCombo_->currentText().trimmed().toStdWString());
    opts.preserveDirectoryStructure = preservePathsCheck_->isChecked();
    opts.overwritePolicy = static_cast<OverwritePolicy>(overwriteCombo_->currentData().toInt());
    opts.password = passEdit_->text().toStdString();
    opts.deleteArchiveAfterSuccess = deleteArchiveCheck_->isChecked();
    if (selectedRadio_->isChecked()) {
        for (const QString& s : selectedEntries_) opts.selectedPaths.push_back(s.toStdString());
    }
    return opts;
}

bool ExtractDialog::openDestinationAfter() const {
    return openAfterCheck_->isChecked();
}

} // namespace catorar::ui
