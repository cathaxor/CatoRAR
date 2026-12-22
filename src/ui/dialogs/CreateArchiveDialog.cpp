#include "ui/dialogs/CreateArchiveDialog.h"
#include "ui/themes/ThemeManager.h"

#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QTabWidget>
#include <QVBoxLayout>
#include <thread>

namespace catorar::ui {

CreateArchiveDialog::CreateArchiveDialog(const QStringList& inputPaths,
                                         bool sevenZipAvailable,
                                         AppSettings& settings,
                                         QWidget* parent)
    : QDialog(parent),
      sevenZipAvailable_(sevenZipAvailable),
      settings_(settings),
      inputPaths_(inputPaths) {
    setWindowTitle("Create Archive — CatoRAR");
    setMinimumWidth(620);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(24, 20, 24, 20);
    root->setSpacing(12);
    const QString count = inputPaths_.size() == 1 ? tr("1 item selected") : tr("%1 items selected").arg(inputPaths_.size());
    ThemeManager::addDialogHeading(root, tr("Create Archive"), count);

    // Profile row
    auto* profRow = new QHBoxLayout();
    profRow->addWidget(new QLabel("Profile:", this));
    profileCombo_ = new QComboBox(this);
    profileCombo_->addItem("(Custom)");
    for (const auto& p : settings_.profiles) {
        profileCombo_->addItem(QString::fromStdString(p.name));
    }
    auto* saveProfBtn = new QPushButton("Save Profile...", this);
    profRow->addWidget(profileCombo_, 1);
    profRow->addWidget(saveProfBtn);
    root->addLayout(profRow);

    // Output path row
    auto* outRow = new QHBoxLayout();
    outRow->addWidget(new QLabel("Archive:", this));
    QString defaultOut = "Archive.7z";
    if (!inputPaths_.isEmpty()) {
        QFileInfo fi(inputPaths_.first());
        const QString base = (inputPaths_.size() == 1) ? fi.completeBaseName() : fi.dir().dirName();
        defaultOut = fi.dir().filePath((base.isEmpty() ? "Archive" : base) + ".7z");
    }
    outputEdit_ = new QLineEdit(QDir::toNativeSeparators(defaultOut), this);
    auto* browseBtn = new QPushButton("Browse...", this);
    outRow->addWidget(outputEdit_, 1);
    outRow->addWidget(browseBtn);
    root->addLayout(outRow);

    auto* tabs = new QTabWidget(this);
    connect(tabs, &QTabWidget::currentChanged, this, [tabs] { ThemeManager::reveal(tabs->currentWidget()); });

    // === Basic Tab ===
    auto* basicTab = new QWidget(tabs);
    auto* basicForm = new QFormLayout(basicTab);
    basicForm->setSpacing(10);

    formatCombo_ = new QComboBox(basicTab);
    for (const auto& c : FormatCapabilities::all(sevenZipAvailable_)) {
        if (!c.canCreate) continue;
        formatCombo_->addItem(QString::fromStdString(c.displayName + " (." + c.id + ")"), static_cast<int>(c.format));
    }
    basicForm->addRow("Archive Format:", formatCombo_);

    formatNoteLabel_ = new QLabel(basicTab);
    formatNoteLabel_->setProperty("secondary", true);
    formatNoteLabel_->setWordWrap(true);
    basicForm->addRow("", formatNoteLabel_);

    levelCombo_ = new QComboBox(basicTab);
    levelCombo_->addItem("Store (0)", static_cast<int>(CompressionLevel::Store));
    levelCombo_->addItem("Fastest (1)", static_cast<int>(CompressionLevel::Fastest));
    levelCombo_->addItem("Fast (3)", static_cast<int>(CompressionLevel::Fast));
    levelCombo_->addItem("Normal (5)", static_cast<int>(CompressionLevel::Normal));
    levelCombo_->addItem("Maximum (7)", static_cast<int>(CompressionLevel::Maximum));
    levelCombo_->addItem("Ultra (9)", static_cast<int>(CompressionLevel::Ultra));
    levelCombo_->setCurrentIndex(3);
    basicForm->addRow("Compression Level:", levelCombo_);

    methodCombo_ = new QComboBox(basicTab);
    basicForm->addRow("Compression Method:", methodCombo_);

    splitCombo_ = new QComboBox(basicTab);
    splitCombo_->setEditable(true);
    splitCombo_->addItem("No Split (Single Volume)", 0ULL);
    splitCombo_->addItem("10 MB", 10ULL * 1024 * 1024);
    splitCombo_->addItem("100 MB", 100ULL * 1024 * 1024);
    splitCombo_->addItem("700 MB (CD)", 700ULL * 1024 * 1024);
    splitCombo_->addItem("4095 MB (FAT32)", 4095ULL * 1024 * 1024);
    basicForm->addRow("Split to Volumes:", splitCombo_);

    // Password & Encryption box
    auto* encGroup = new QGroupBox("Encryption & Password", basicTab);
    auto* encForm = new QFormLayout(encGroup);
    auto* passRow = new QHBoxLayout();
    passEdit_ = new QLineEdit(encGroup);
    passEdit_->setEchoMode(QLineEdit::Password);
    passEdit_->setPlaceholderText("Leave empty for unencrypted archive");
    auto* genBtn = new QPushButton("Generate", encGroup);
    passRow->addWidget(passEdit_, 1);
    passRow->addWidget(genBtn);
    encForm->addRow("Password:", passRow);

    passConfirmEdit_ = new QLineEdit(encGroup);
    passConfirmEdit_->setEchoMode(QLineEdit::Password);
    encForm->addRow("Confirm:", passConfirmEdit_);

    auto* strRow = new QHBoxLayout();
    showPassCheck_ = new QCheckBox("Show password", encGroup);
    strengthBar_ = new QProgressBar(encGroup);
    strengthBar_->setRange(0, 100);
    strengthBar_->setMaximumWidth(150);
    strengthBar_->setTextVisible(false);
    strengthLabel_ = new QLabel("None", encGroup);
    strengthLabel_->setProperty("secondary", true);
    strRow->addWidget(showPassCheck_);
    strRow->addStretch(1);
    strRow->addWidget(strengthBar_);
    strRow->addWidget(strengthLabel_);
    encForm->addRow("", strRow);

    encCombo_ = new QComboBox(encGroup);
    encForm->addRow("Encryption:", encCombo_);

    encHeadersCheck_ = new QCheckBox("Encrypt filenames / archive headers (7Z)", encGroup);
    encForm->addRow("", encHeadersCheck_);
    basicForm->addRow(encGroup);

    tabs->addTab(basicTab, "Basic");

    // === Advanced Tab ===
    auto* advTab = new QWidget(tabs);
    auto* advForm = new QFormLayout(advTab);
    advForm->setSpacing(10);

    dictCombo_ = new QComboBox(advTab);
    dictCombo_->addItem("Auto", 0ULL);
    dictCombo_->addItem("1 MB", 1ULL * 1024 * 1024);
    dictCombo_->addItem("4 MB", 4ULL * 1024 * 1024);
    dictCombo_->addItem("16 MB", 16ULL * 1024 * 1024);
    dictCombo_->addItem("32 MB", 32ULL * 1024 * 1024);
    dictCombo_->addItem("64 MB", 64ULL * 1024 * 1024);
    dictCombo_->addItem("128 MB", 128ULL * 1024 * 1024);
    advForm->addRow("Dictionary Size:", dictCombo_);

    wordCombo_ = new QComboBox(advTab);
    wordCombo_->addItem("Auto", 0);
    for (int w : {16, 32, 64, 128, 256}) wordCombo_->addItem(QString::number(w), w);
    advForm->addRow("Word Size:", wordCombo_);

    solidCombo_ = new QComboBox(advTab);
    solidCombo_->addItem("Auto (Default)", 0ULL);
    solidCombo_->addItem("Non-Solid", 1ULL);
    solidCombo_->addItem("64 MB", 64ULL * 1024 * 1024);
    solidCombo_->addItem("256 MB", 256ULL * 1024 * 1024);
    solidCombo_->addItem("1 GB", 1024ULL * 1024 * 1024);
    solidCombo_->addItem("Full Solid", UINT64_MAX);
    advForm->addRow("Solid Block Size:", solidCombo_);

    const int maxThreads = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
    threadsSpin_ = new QSpinBox(advTab);
    threadsSpin_->setRange(1, maxThreads);
    threadsSpin_->setValue(settings_.cpuThreadLimit > 0 ? static_cast<int>(settings_.cpuThreadLimit) : maxThreads);
    advForm->addRow("CPU Threads:", threadsSpin_);

    memEstimateLabel_ = new QLabel(advTab);
    memEstimateLabel_->setProperty("secondary", true);
    advForm->addRow("Estimated Memory:", memEstimateLabel_);

    testAfterCheck_ = new QCheckBox("Test archive integrity after creation", advTab);
    testAfterCheck_->setChecked(true);
    preserveTimeCheck_ = new QCheckBox("Preserve file timestamps", advTab);
    preserveTimeCheck_->setChecked(settings_.preserveTimestamps);
    preservePermCheck_ = new QCheckBox("Preserve file permissions where supported", advTab);
    preservePermCheck_->setChecked(true);
    deleteSourceCheck_ = new QCheckBox("Delete source files after verified successful compression", advTab);

    advForm->addRow(testAfterCheck_);
    advForm->addRow(preserveTimeCheck_);
    advForm->addRow(preservePermCheck_);
    advForm->addRow(deleteSourceCheck_);

    tabs->addTab(advTab, "Advanced");
    root->addWidget(tabs, 1);

    // Buttons
    auto* btnRow = new QHBoxLayout();
    auto* noteLbl = new QLabel("RAR/RAR5 creation is disabled (proprietary).", this);
    noteLbl->setProperty("secondary", true);
    auto* cancelBtn = new QPushButton("Cancel", this);
    auto* okBtn = new QPushButton("Create Archive", this);
    okBtn->setProperty("accent", true);
    btnRow->addWidget(noteLbl, 1);
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(okBtn);
    root->addLayout(btnRow);

    connect(formatCombo_, &QComboBox::currentIndexChanged, this, &CreateArchiveDialog::onFormatChanged);
    connect(dictCombo_, &QComboBox::currentIndexChanged, this, &CreateArchiveDialog::updateMemoryEstimate);
    connect(threadsSpin_, &QSpinBox::valueChanged, this, &CreateArchiveDialog::updateMemoryEstimate);
    connect(passEdit_, &QLineEdit::textChanged, this, &CreateArchiveDialog::onPasswordEdited);
    connect(showPassCheck_, &QCheckBox::toggled, this, [this](bool show) {
        auto m = show ? QLineEdit::Normal : QLineEdit::Password;
        passEdit_->setEchoMode(m);
        passConfirmEdit_->setEchoMode(m);
    });
    connect(genBtn, &QPushButton::clicked, this, &CreateArchiveDialog::onGeneratePassword);
    connect(browseBtn, &QPushButton::clicked, this, &CreateArchiveDialog::onBrowseOutput);
    connect(profileCombo_, &QComboBox::currentIndexChanged, this, &CreateArchiveDialog::onLoadProfile);
    connect(saveProfBtn, &QPushButton::clicked, this, &CreateArchiveDialog::onSaveProfile);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(okBtn, &QPushButton::clicked, this, [this] {
        if (outputEdit_->text().trimmed().isEmpty()) {
            QMessageBox::warning(this, "Missing Output", "Please specify an output archive path.");
            return;
        }
        if (!passEdit_->text().isEmpty() && passEdit_->text() != passConfirmEdit_->text()) {
            QMessageBox::warning(this, "Password Mismatch", "Password and confirmation do not match.");
            return;
        }
        if (deleteSourceCheck_->isChecked()) {
            if (QMessageBox::warning(this, "Confirm Source Deletion",
                                     "Source files will be permanently deleted after verified compression. Continue?",
                                     QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) {
                return;
            }
        }
        accept();
    });

    // Select default 7z or zip
    for (int i = 0; i < formatCombo_->count(); ++i) {
        if (static_cast<ArchiveFormat>(formatCombo_->itemData(i).toInt()) == settings_.defaultFormat) {
            formatCombo_->setCurrentIndex(i);
            break;
        }
    }
    onFormatChanged();
}

void CreateArchiveDialog::onFormatChanged() {
    const auto fmt = static_cast<ArchiveFormat>(formatCombo_->currentData().toInt());
    const auto* cap = FormatCapabilities::find(fmt, sevenZipAvailable_);
    if (!cap) return;

    formatNoteLabel_->setText(QString::fromStdString(cap->notes));

    // Update output extension cleanly
    if (!cap->extensions.empty()) {
        const QString desiredExt = QString::fromStdString(cap->extensions.front());
        QString cur = outputEdit_->text().trimmed();
        if (!cur.endsWith(desiredExt, Qt::CaseInsensitive)) {
            QFileInfo fi(cur);
            QString base = fi.completeBaseName();
            if (base.endsWith(".tar", Qt::CaseInsensitive)) base.chop(4);
            outputEdit_->setText(QDir::toNativeSeparators(fi.dir().filePath(base + desiredExt)));
        }
    }

    methodCombo_->clear();
    for (const auto m : cap->supportedMethods) {
        methodCombo_->addItem(QString::fromStdString(FormatCapabilities::methodDisplayName(m)), static_cast<int>(m));
    }
    if (methodCombo_->count() == 0) {
        methodCombo_->addItem("Default", static_cast<int>(CompressionMethod::Default));
    }

    encCombo_->clear();
    for (const auto e : cap->supportedEncryptions) {
        encCombo_->addItem(QString::fromStdString(FormatCapabilities::encryptionDisplayName(e)), static_cast<int>(e));
    }
    if (cap->canEncrypt && encCombo_->count() > 1) encCombo_->setCurrentIndex(1);

    passEdit_->setEnabled(cap->canEncrypt);
    passConfirmEdit_->setEnabled(cap->canEncrypt);
    encCombo_->setEnabled(cap->canEncrypt);
    encHeadersCheck_->setEnabled(cap->canEncryptHeaders);
    if (!cap->canEncryptHeaders) encHeadersCheck_->setChecked(false);

    dictCombo_->setEnabled(fmt == ArchiveFormat::SevenZip);
    wordCombo_->setEnabled(fmt == ArchiveFormat::SevenZip);
    solidCombo_->setEnabled(cap->supportsSolid && fmt == ArchiveFormat::SevenZip);
    splitCombo_->setEnabled(cap->supportsMultiVolumeWrite);
    updateMemoryEstimate();
}

void CreateArchiveDialog::updateMemoryEstimate() {
    const uint64_t dict = dictCombo_->currentData().toULongLong();
    const uint64_t effectiveDict = dict > 0 ? dict : (16ULL * 1024 * 1024);
    const int threads = threadsSpin_->value();
    const auto fmt = static_cast<ArchiveFormat>(formatCombo_->currentData().toInt());
    uint64_t estMiB = 32;
    if (fmt == ArchiveFormat::SevenZip) {
        estMiB = (effectiveDict * 11 / (1024 * 1024)) * std::max(1, threads / 2);
    } else if (fmt == ArchiveFormat::TarXz || fmt == ArchiveFormat::Xz) {
        estMiB = 96ULL * std::max(1, threads);
    } else {
        estMiB = 16ULL * std::max(1, threads);
    }
    memEstimateLabel_->setText(QString("~%1 MB RAM").arg(estMiB));
}

void CreateArchiveDialog::onPasswordEdited() {
    const auto [score, label] = SettingsStore::evaluatePasswordStrength(passEdit_->text().toStdString());
    strengthBar_->setValue(score);
    strengthLabel_->setText(QString::fromStdString(label));
}

void CreateArchiveDialog::onGeneratePassword() {
    const QString pw = QString::fromStdString(SettingsStore::generateSecurePassword(20, true));
    passEdit_->setText(pw);
    passConfirmEdit_->setText(pw);
    showPassCheck_->setChecked(true);
}

void CreateArchiveDialog::onLoadProfile(int idx) {
    if (idx <= 0 || static_cast<size_t>(idx - 1) >= settings_.profiles.size()) return;
    const auto& p = settings_.profiles[static_cast<size_t>(idx - 1)];
    for (int i = 0; i < formatCombo_->count(); ++i) {
        if (static_cast<ArchiveFormat>(formatCombo_->itemData(i).toInt()) == p.format) {
            formatCombo_->setCurrentIndex(i);
            break;
        }
    }
    for (int i = 0; i < levelCombo_->count(); ++i) {
        if (static_cast<CompressionLevel>(levelCombo_->itemData(i).toInt()) == p.level) {
            levelCombo_->setCurrentIndex(i);
            break;
        }
    }
    for (int i = 0; i < methodCombo_->count(); ++i) {
        if (static_cast<CompressionMethod>(methodCombo_->itemData(i).toInt()) == p.method) {
            methodCombo_->setCurrentIndex(i);
            break;
        }
    }
    encHeadersCheck_->setChecked(p.encryptHeaders);
}

void CreateArchiveDialog::onSaveProfile() {
    bool ok = false;
    const QString name = QInputDialog::getText(this, "Save Compression Profile", "Profile name:", QLineEdit::Normal, "", &ok);
    if (!ok || name.trimmed().isEmpty()) return;
    const auto opts = buildOptions();
    CompressionProfile p;
    p.name = name.trimmed().toStdString();
    p.format = opts.format;
    p.level = opts.level;
    p.method = opts.method;
    p.dictionarySizeBytes = opts.dictionarySizeBytes;
    p.wordSize = opts.wordSize;
    p.solidBlockSizeBytes = opts.solidBlockSizeBytes;
    p.threadCount = opts.threadCount;
    p.encryption = opts.encryption;
    p.encryptHeaders = opts.encryptHeaders;
    settings_.profiles.push_back(p);
    profileCombo_->addItem(name.trimmed());
    profileCombo_->setCurrentIndex(profileCombo_->count() - 1);
    SettingsStore::save(settings_);
}

void CreateArchiveDialog::onBrowseOutput() {
    const QString p = QFileDialog::getSaveFileName(
        this, "Select Output Archive", outputEdit_->text(),
        "All Writable Archives (*.7z *.zip *.tar.zst *.tar.xz *.tar.gz *.tar.bz2 *.tar *.gz *.bz2 *.xz *.zst *.lz4)");
    if (!p.isEmpty()) outputEdit_->setText(QDir::toNativeSeparators(p));
}

CreateOptions CreateArchiveDialog::buildOptions() const {
    CreateOptions opts;
    opts.outputPath = std::filesystem::path(outputEdit_->text().trimmed().toStdWString());
    opts.format = static_cast<ArchiveFormat>(formatCombo_->currentData().toInt());
    opts.level = static_cast<CompressionLevel>(levelCombo_->currentData().toInt());
    opts.method = static_cast<CompressionMethod>(methodCombo_->currentData().toInt());
    opts.dictionarySizeBytes = dictCombo_->currentData().toULongLong();
    opts.wordSize = static_cast<uint32_t>(wordCombo_->currentData().toInt());
    opts.solidBlockSizeBytes = solidCombo_->currentData().toULongLong();
    opts.threadCount = static_cast<uint32_t>(threadsSpin_->value());
    opts.splitVolumeBytes = splitCombo_->isEnabled() ? splitCombo_->currentData().toULongLong() : 0;
    if (passEdit_->isEnabled() && !passEdit_->text().isEmpty()) {
        opts.password = passEdit_->text().toStdString();
        opts.encryption = static_cast<EncryptionMethod>(encCombo_->currentData().toInt());
        if (opts.encryption == EncryptionMethod::None) opts.encryption = EncryptionMethod::Aes256;
        opts.encryptHeaders = encHeadersCheck_->isEnabled() && encHeadersCheck_->isChecked();
    }
    opts.deleteSourceAfterSuccess = deleteSourceCheck_->isChecked();
    opts.testAfterCreation = testAfterCheck_->isChecked();
    opts.preserveTimestamps = preserveTimeCheck_->isChecked();
    opts.preservePermissions = preservePermCheck_->isChecked();
    return opts;
}

} // namespace catorar::ui
