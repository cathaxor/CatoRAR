#include "ui/windows/MainWindow.h"

#include "core/FormatCapabilities.h"
#include "core/FormatDetector.h"
#include "core/Logger.h"
#include "platform/windows/WindowsPlatform.h"
#include "preview/SafePreviewEngine.h"
#include "security/ExtractionGuard.h"
#include "ui/dialogs/CreateArchiveDialog.h"
#include "ui/dialogs/ExtractDialog.h"
#include "ui/dialogs/ProgressDialog.h"
#include "ui/dialogs/UtilityDialogs.h"
#include "ui/themes/ThemeManager.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QMenuBar>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QResizeEvent>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabBar>
#include <QTimer>
#include <QVBoxLayout>
#include <fstream>

namespace catorar::ui {

MainWindow::MainWindow(const QStringList& startupArgs, QWidget* parent)
    : QMainWindow(parent) {
    settings_ = SettingsStore::load();
    Logger::instance().setEnabled(settings_.enableLogging);
    Logger::instance().setLogFile(SettingsStore::defaultSettingsPath().parent_path() / "catorar.log");

    setWindowTitle("CatoRAR");
    resize(920, 560);
    setMinimumSize(720, 440);

    applyLanguage(QString::fromStdString(settings_.language));
    setupMenus();
    setupToolbar();
    setupWorkspace();
    setupStatusBar();
    applyThemeAndIcons();

    openHomeTab();
    homeWidget_->refresh(settings_, engine_.formatCapabilities());
    updateToolbarAndStatus();

    // Shortcuts
    connect(new QShortcut(QKeySequence("Ctrl+W"), this), &QShortcut::activated, this, [this] {
        if (tabs_->count() > 0) onTabCloseRequested(tabs_->currentIndex());
    });
    connect(new QShortcut(QKeySequence("Ctrl+Shift+T"), this), &QShortcut::activated, this, [this] {
        if (!closedTabHistory_.empty()) {
            const QString loc = closedTabHistory_.back();
            closedTabHistory_.pop_back();
            QFileInfo fi(loc);
            if (fi.isDir()) openFolderInTab(loc);
            else if (fi.exists()) openArchiveInTab(loc);
        }
    });
    connect(new QShortcut(QKeySequence("F5"), this), &QShortcut::activated, this, [this] {
        if (auto* b = currentBrowserTab()) b->refresh();
    });

    if (!startupArgs.isEmpty()) {
        QTimer::singleShot(120, this, [this, startupArgs] { handleStartupArguments(startupArgs); });
    }
}

MainWindow::~MainWindow() = default;

void MainWindow::closeEvent(QCloseEvent* event) {
    if (activeBackgroundOps_ > 0) {
        statusMsg_->setText(tr("Wait for the active archive operations to finish or cancel them before closing."));
        event->ignore();
        return;
    }
    SettingsStore::save(settings_);
    if (settings_.autoCleanTempOnExit) {
        for (const auto& d : sessionTempDirs_) {
            ExtractionGuard::removeTempDir(d);
        }
    }
    event->accept();
}

void MainWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    if (mainToolBar_) {
        mainToolBar_->setToolButtonStyle(event->size().width() < 820 ? Qt::ToolButtonIconOnly
                                                                     : Qt::ToolButtonTextBesideIcon);
    }
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == tabs_->tabBar() && event->type() == QEvent::MouseButtonRelease) {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::MiddleButton) {
            const int idx = tabs_->tabBar()->tabAt(me->pos());
            if (idx >= 0) onTabCloseRequested(idx);
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::setupMenus() {
    // File
    auto* mFile = menuBar()->addMenu(tr("File"));
    mFile->addAction(tr("Open Archive") + "...", QKeySequence::Open, this, &MainWindow::actionOpenArchiveDialog);
    mFile->addAction(tr("Create Archive") + "...", QKeySequence("Ctrl+N"), this, [this] { actionCreateArchive(); });
    mFile->addAction("New Folder Tab", QKeySequence("Ctrl+T"), this, [this] {
        openFolderInTab(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation));
    });
    mFile->addAction("Duplicate Current Tab", this, [this] {
        if (auto* b = currentBrowserTab()) {
            if (b->mode() == BrowserTabWidget::Mode::Archive) openArchiveInTab(b->archiveFilePath(), b->archivePassword());
            else openFolderInTab(b->currentLocation());
        }
    });
    mFile->addSeparator();
    mFile->addAction(tr("Settings") + "...", QKeySequence("Ctrl+,"), this, &MainWindow::actionOpenSettings);
    mFile->addSeparator();
    mFile->addAction("Exit", QKeySequence::Quit, this, &QWidget::close);

    // Edit
    auto* mEdit = menuBar()->addMenu(tr("Edit"));
    mEdit->addAction("Add Files to Archive...", this, [this] { actionCreateArchive(); });
    mEdit->addAction("Rename Selected...", QKeySequence("F2"), this, &MainWindow::actionRenameEntry);
    mEdit->addAction("Delete Selected", QKeySequence::Delete, this, &MainWindow::actionDeleteEntries);
    mEdit->addSeparator();
    mEdit->addAction("Copy", QKeySequence::Copy, this, [this] {
        if (auto* b = currentBrowserTab()) b->copyOrCutSelectedLocal(false);
    });
    mEdit->addAction("Cut", QKeySequence::Cut, this, [this] {
        if (auto* b = currentBrowserTab()) b->copyOrCutSelectedLocal(true);
    });
    mEdit->addAction("Paste", QKeySequence::Paste, this, [this] {
        if (auto* b = currentBrowserTab()) b->pasteLocal();
    });
    mEdit->addAction("New Folder...", this, [this] {
        if (auto* b = currentBrowserTab()) b->createNewFolder();
    });

    // View
    auto* mView = menuBar()->addMenu(tr("View"));
    auto* vmMenu = mView->addMenu("View Mode");
    vmMenu->addAction("Details", [this] { if (auto* b = currentBrowserTab()) b->setViewMode(BrowserViewMode::Details); });
    vmMenu->addAction("List", [this] { if (auto* b = currentBrowserTab()) b->setViewMode(BrowserViewMode::List); });
    vmMenu->addAction("Large Icons", [this] { if (auto* b = currentBrowserTab()) b->setViewMode(BrowserViewMode::LargeIcons); });
    vmMenu->addAction("Small Icons", [this] { if (auto* b = currentBrowserTab()) b->setViewMode(BrowserViewMode::SmallIcons); });
    vmMenu->addAction("Grid", [this] { if (auto* b = currentBrowserTab()) b->setViewMode(BrowserViewMode::Grid); });

    mView->addSeparator();
    actSidebar_ = mView->addAction(tr("Show Sidebar"));
    actSidebar_->setCheckable(true);
    actSidebar_->setChecked(settings_.showSidebar);
    connect(actSidebar_, &QAction::toggled, this, [this](bool on) {
        settings_.showSidebar = on;
        ThemeManager::animatePanelVisible(sidebar_, on, 145, 250, 165);
    });

    actPreviewPanel_ = mView->addAction(tr("Show Preview Panel"));
    actPreviewPanel_->setCheckable(true);
    actPreviewPanel_->setChecked(settings_.showPreviewPanel);
    connect(actPreviewPanel_, &QAction::toggled, this, [this](bool on) {
        settings_.showPreviewPanel = on;
        const bool shouldShow = on && currentBrowserTab() != nullptr;
        ThemeManager::animatePanelVisible(previewPanel_, shouldShow, 205, 420, 235);
        if (shouldShow) actionViewPreview();
    });

    auto* actHidden = mView->addAction("Show Hidden Files");
    actHidden->setCheckable(true);
    connect(actHidden, &QAction::toggled, this, [this](bool on) {
        if (auto* b = currentBrowserTab()) b->setShowHiddenFiles(on);
    });

    mView->addSeparator();
    mView->addAction("Toggle Dark / Light Theme", this, &MainWindow::actionToggleTheme);

    // Tools
    auto* mTools = menuBar()->addMenu(tr("Tools"));
    mTools->addAction("Test Archive Integrity", this, &MainWindow::actionTestArchive);
    mTools->addAction("Convert Archive...", this, &MainWindow::actionConvertArchive);
    mTools->addAction("Search Inside Archive...", QKeySequence("Ctrl+F"), this, &MainWindow::actionFindInArchive);
    mTools->addAction("Archive Info & Duplicates...", this, &MainWindow::actionArchiveInfo);
    mTools->addSeparator();
    mTools->addAction("Calculate Checksum (CRC32 / SHA-256)...", this, [this] { actionCalculateChecksum(); });
    mTools->addAction("Compression Benchmark...", this, &MainWindow::actionBenchmark);
    mTools->addAction("Repair / Rebuild Archive...", this, &MainWindow::actionRepairArchive);

    // Favorites
    auto* mFav = menuBar()->addMenu(tr("Favorites"));
    mFav->addAction("Add Current Location to Favorites", this, [this] {
        if (auto* b = currentBrowserTab()) {
            const std::string loc = (b->mode() == BrowserTabWidget::Mode::Archive)
                                        ? b->archiveFilePath().toStdString()
                                        : b->currentLocation().toStdString();
            if (!loc.empty() && std::find(settings_.favoritePaths.begin(), settings_.favoritePaths.end(), loc) == settings_.favoritePaths.end()) {
                settings_.favoritePaths.push_back(loc);
                SettingsStore::save(settings_);
                sidebar_->refresh(settings_);
                homeWidget_->refresh(settings_, engine_.formatCapabilities());
                statusMsg_->setText("Pinned to Favorites.");
            }
        }
    });
    mFav->addAction("Open Home Dashboard", this, &MainWindow::openHomeTab);

    // Help
    auto* mHelp = menuBar()->addMenu(tr("Help"));
    mHelp->addAction("About CatoRAR & Licenses...", this, [this] {
        SettingsDialog dlg(settings_, engine_, QCoreApplication::applicationFilePath(), this);
        dlg.exec();
    });
}

void MainWindow::setupToolbar() {
    mainToolBar_ = addToolBar("Main Actions");
    mainToolBar_->setMovable(false);
    mainToolBar_->setFloatable(false);
    mainToolBar_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    mainToolBar_->setIconSize(QSize(settings_.toolbarIconSize, settings_.toolbarIconSize));

    auto* brand = new QLabel(mainToolBar_);
    QPixmap brandPm = QPixmap(QStringLiteral(":/branding/catorar-64.png"))
                          .scaled(22 * devicePixelRatioF(), 22 * devicePixelRatioF(),
                                  Qt::KeepAspectRatio, Qt::SmoothTransformation);
    brandPm.setDevicePixelRatio(devicePixelRatioF());
    brand->setPixmap(brandPm);
    brand->setFixedSize(24, 24);
    brand->setAlignment(Qt::AlignCenter);
    mainToolBar_->addWidget(brand);
    auto* brandTitle = new QLabel("CatoRAR", mainToolBar_);
    brandTitle->setObjectName("BrandTitle");
    mainToolBar_->addWidget(brandTitle);
    mainToolBar_->addSeparator();

    actOpen_ = mainToolBar_->addAction(tr("Open"), this, &MainWindow::actionOpenArchiveDialog);
    actAdd_ = mainToolBar_->addAction(tr("Add"), this, [this] { actionCreateArchive(); });
    actExtract_ = mainToolBar_->addAction(tr("Extract"), this, [this] { actionExtract(false); });
    mainToolBar_->addSeparator();
    actTest_ = mainToolBar_->addAction(tr("Test"), this, &MainWindow::actionTestArchive);
    actView_ = mainToolBar_->addAction(tr("View"), this, &MainWindow::actionViewPreview);
    actDelete_ = mainToolBar_->addAction(tr("Delete"), this, &MainWindow::actionDeleteEntries);
    actFind_ = mainToolBar_->addAction(tr("Find"), this, &MainWindow::actionFindInArchive);
    actRepair_ = mainToolBar_->addAction(tr("Repair"), this, &MainWindow::actionRepairArchive);
    actInfo_ = mainToolBar_->addAction(tr("Info"), this, &MainWindow::actionArchiveInfo);

    auto* spacer = new QWidget(mainToolBar_);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    mainToolBar_->addWidget(spacer);
    actThemeToggle_ = mainToolBar_->addAction(QString(), this, &MainWindow::actionToggleTheme);
    actThemeToggle_->setToolTip(tr("Toggle Dark / Light Theme"));
}

void MainWindow::setupWorkspace() {
    auto* central = new QWidget(this);
    auto* rootLayout = new QVBoxLayout(central);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    // Main horizontal splitter: Flush Sidebar | Right Workspace (NavBar + Tabs) | Preview
    mainSplitter_ = new QSplitter(Qt::Horizontal, central);
    mainSplitter_->setHandleWidth(1);
    mainSplitter_->setChildrenCollapsible(false);

    sidebar_ = new NavigationSidebar(mainSplitter_);
    sidebar_->setVisible(settings_.showSidebar);
    connect(sidebar_, &NavigationSidebar::homeRequested, this, &MainWindow::openHomeTab);
    connect(sidebar_, &NavigationSidebar::folderRequested, this, &MainWindow::openFolderInTab);
    connect(sidebar_, &NavigationSidebar::archiveRequested, this, [this](const QString& p) { openArchiveInTab(p); });

    auto* workspacePane = new QWidget(mainSplitter_);
    auto* workspaceLayout = new QVBoxLayout(workspacePane);
    workspaceLayout->setContentsMargins(0, 0, 0, 0);
    workspaceLayout->setSpacing(0);

    // Compact contextual Address / Breadcrumb / Filter bar (auto-hidden on Zen Home tab)
    navBar_ = new QWidget(workspacePane);
    navBar_->setObjectName("NavBarCard");
    auto* navLayout = new QHBoxLayout(navBar_);
    navLayout->setContentsMargins(10, 5, 10, 5);
    navLayout->setSpacing(4);

    backBtn_ = new QPushButton(navBar_);
    forwardBtn_ = new QPushButton(navBar_);
    upBtn_ = new QPushButton(navBar_);
    refreshBtn_ = new QPushButton(navBar_);
    for (auto* b : {backBtn_, forwardBtn_, upBtn_, refreshBtn_}) {
        b->setFixedSize(26, 26);
        b->setProperty("navControl", true);
    }
    backBtn_->setToolTip("Back");
    forwardBtn_->setToolTip("Forward");
    upBtn_->setToolTip("Up one level");
    refreshBtn_->setToolTip("Refresh (F5)");
    for (auto* b : {backBtn_, forwardBtn_, upBtn_, refreshBtn_}) b->setAccessibleName(b->toolTip());

    addressEdit_ = new QLineEdit(navBar_);
    addressEdit_->setPlaceholderText(tr("Enter a folder or archive path…"));
    addressEdit_->setAccessibleName(tr("Location"));

    searchEdit_ = new QLineEdit(navBar_);
    searchEdit_->setPlaceholderText(tr("Filter…"));
    searchEdit_->setAccessibleName(tr("Filter files"));
    searchEdit_->setMaximumWidth(175);
    searchEdit_->setClearButtonEnabled(true);

    navLayout->addWidget(backBtn_);
    navLayout->addWidget(forwardBtn_);
    navLayout->addWidget(upBtn_);
    navLayout->addWidget(refreshBtn_);
    navLayout->addWidget(addressEdit_, 1);
    navLayout->addWidget(searchEdit_);
    newTabBtn_ = new QPushButton(navBar_);
    newTabBtn_->setFixedSize(26, 26);
    newTabBtn_->setProperty("navControl", true);
    newTabBtn_->setAccessibleName(tr("New folder tab"));
    newTabBtn_->setToolTip(tr("Open new folder tab (Ctrl+T)"));
    connect(newTabBtn_, &QPushButton::clicked, this, [this] {
        openFolderInTab(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation));
    });
    navLayout->addWidget(newTabBtn_);
    workspaceLayout->addWidget(navBar_);

    connect(backBtn_, &QPushButton::clicked, this, [this] { if (auto* b = currentBrowserTab()) b->goBack(); });
    connect(forwardBtn_, &QPushButton::clicked, this, [this] { if (auto* b = currentBrowserTab()) b->goForward(); });
    connect(upBtn_, &QPushButton::clicked, this, [this] { if (auto* b = currentBrowserTab()) b->goUp(); });
    connect(refreshBtn_, &QPushButton::clicked, this, [this] { if (auto* b = currentBrowserTab()) b->refresh(); });
    connect(addressEdit_, &QLineEdit::returnPressed, this, &MainWindow::onAddressEntered);
    connect(searchEdit_, &QLineEdit::textChanged, this, &MainWindow::onFilterEdited);

    tabs_ = new QTabWidget(workspacePane);
    tabs_->setObjectName("WorkspaceTabs");
    tabs_->setTabsClosable(true);
    tabs_->setMovable(true);
    tabs_->setDocumentMode(true);
    tabs_->tabBar()->setExpanding(false);
    tabs_->tabBar()->setElideMode(Qt::ElideRight);
    tabs_->tabBar()->setDrawBase(false);
    tabs_->tabBar()->installEventFilter(this);
    workspaceLayout->addWidget(tabs_, 1);

    connect(tabs_, &QTabWidget::currentChanged, this, &MainWindow::onCurrentTabChanged);
    connect(tabs_, &QTabWidget::tabCloseRequested, this, &MainWindow::onTabCloseRequested);

    homeWidget_ = new HomeDashboardWidget(tabs_);
    connect(homeWidget_, &HomeDashboardWidget::openArchiveRequested, this, &MainWindow::actionOpenArchiveDialog);
    connect(homeWidget_, &HomeDashboardWidget::createArchiveRequested, this, [this] { actionCreateArchive(); });
    connect(homeWidget_, &HomeDashboardWidget::quickExtractRequested, this, &MainWindow::actionQuickExtractDialog);
    connect(homeWidget_, &HomeDashboardWidget::openSettingsRequested, this, &MainWindow::actionOpenSettings);
    connect(homeWidget_, &HomeDashboardWidget::openPathRequested, this, [this](const QString& p) {
        QFileInfo fi(p);
        if (fi.isDir()) openFolderInTab(p);
        else openArchiveInTab(p);
    });
    connect(homeWidget_, &HomeDashboardWidget::filesDroppedForArchive, this, &MainWindow::actionCreateArchive);

    previewPanel_ = new PreviewPanel(mainSplitter_);
    previewPanel_->setMinimumWidth(205);
    previewPanel_->hide();
    connect(previewPanel_, &PreviewPanel::openExternalRequested, this, [this] {
        if (lastPreviewPath_.isEmpty()) return;
        if (!lastPreviewIsArchive_) {
            WindowsPlatform::openWithDefaultApp(std::filesystem::path(lastPreviewPath_.toStdWString()));
        } else if (auto* b = currentBrowserTab()) {
            // Safely extract selected single file to a temp dir ONLY on explicit user click
            auto td = ExtractionGuard::createSecureTempDir("open");
            if (!td.ok()) return;
            sessionTempDirs_.push_back(*td.value);
            ExtractOptions eo;
            eo.destinationDir = *td.value;
            eo.selectedPaths = {lastPreviewPath_.toStdString()};
            eo.overwritePolicy = OverwritePolicy::OverwriteAll;
            eo.password = b->archivePassword().toStdString();
            if (engine_.extract(std::filesystem::path(b->archiveFilePath().toStdWString()), eo).ok()) {
                ExtractionGuard g(*td.value);
                auto chk = g.validateEntryPath(lastPreviewPath_.toStdString(), false, true);
                if (chk.isSafe() && std::filesystem::exists(chk.resolvedTargetPath)) {
                    WindowsPlatform::openWithDefaultApp(chk.resolvedTargetPath);
                }
            }
        }
    });

    mainSplitter_->addWidget(sidebar_);
    mainSplitter_->addWidget(workspacePane);
    mainSplitter_->addWidget(previewPanel_);
    mainSplitter_->setStretchFactor(0, 0);
    mainSplitter_->setStretchFactor(1, 1);
    mainSplitter_->setStretchFactor(2, 0);
    mainSplitter_->setSizes({158, 560, 220});

    rootLayout->addWidget(mainSplitter_, 1);
    setCentralWidget(central);
}

void MainWindow::setupStatusBar() {
    statusSelected_ = new QLabel("Selected: 0", this);
    statusSize_ = new QLabel("Total: 0 B", this);
    statusRatio_ = new QLabel("Ratio: --", this);
    statusBgOps_ = new QLabel("", this);
    statusMsg_ = new QLabel(tr("Ready"), this);

    statusBar()->addWidget(statusSelected_);
    statusBar()->addWidget(statusSize_);
    statusBar()->addWidget(statusRatio_);
    statusBar()->addWidget(statusBgOps_);
    statusBar()->addPermanentWidget(statusMsg_);
}

void MainWindow::applyThemeAndIcons() {
    ThemeManager::apply(qApp, this, settings_);
    const auto& p = ThemeManager::currentPalette();
    const int sz = settings_.toolbarIconSize;

    mainToolBar_->setIconSize(QSize(sz, sz));
    actOpen_->setIcon(ThemeManager::icon("folder", p.textPrimary, sz));
    actAdd_->setIcon(ThemeManager::icon("add", p.accent, sz));
    actExtract_->setIcon(ThemeManager::icon("extract", p.success, sz));
    actTest_->setIcon(ThemeManager::icon("test", p.textPrimary, sz));
    actView_->setIcon(ThemeManager::icon("view", p.textPrimary, sz));
    actDelete_->setIcon(ThemeManager::icon("delete", p.error, sz));
    actFind_->setIcon(ThemeManager::icon("find", p.textPrimary, sz));
    actRepair_->setIcon(ThemeManager::icon("repair", p.warning, sz));
    actInfo_->setIcon(ThemeManager::icon("info", p.textPrimary, sz));
    actThemeToggle_->setIcon(ThemeManager::icon(p.isDark ? "sun" : "moon", p.textPrimary, sz));

    backBtn_->setIcon(ThemeManager::icon("back", p.textPrimary, 14));
    forwardBtn_->setIcon(ThemeManager::icon("forward", p.textPrimary, 14));
    upBtn_->setIcon(ThemeManager::icon("up", p.textPrimary, 14));
    refreshBtn_->setIcon(ThemeManager::icon("refresh", p.textPrimary, 14));
    newTabBtn_->setIcon(ThemeManager::icon("plus", p.textPrimary, 14));

    {
        QSignalBlocker sidebarSignals(actSidebar_);
        QSignalBlocker previewSignals(actPreviewPanel_);
        actSidebar_->setChecked(settings_.showSidebar);
        actPreviewPanel_->setChecked(settings_.showPreviewPanel);
    }
    sidebar_->setVisible(settings_.showSidebar);
    previewPanel_->setVisible(settings_.showPreviewPanel && currentBrowserTab());
    sidebar_->refresh(settings_);
}

void MainWindow::applyLanguage(const QString& langCode) {
    qApp->removeTranslator(&translator_);
    const QString exeDir = QCoreApplication::applicationDirPath();
    const QString qmPath = exeDir + "/translations/catorar_" + langCode + ".qm";
    if (QFile::exists(qmPath) && translator_.load(qmPath)) {
        qApp->installTranslator(&translator_);
    }
}

BrowserTabWidget* MainWindow::currentBrowserTab() const {
    return qobject_cast<BrowserTabWidget*>(tabs_->currentWidget());
}

BrowserTabWidget* MainWindow::createBrowserTab() {
    auto* tab = new BrowserTabWidget(tabs_);
    tab->setViewMode(settings_.defaultViewMode);
    connect(tab, &BrowserTabWidget::locationChanged, this, [this, tab](const QString& loc) {
        const int idx = tabs_->indexOf(tab);
        if (idx >= 0) tabs_->setTabText(idx, tab->tabTitle());
        if (tab == currentBrowserTab()) {
            addressEdit_->setText(loc);
            previewPanel_->clearPreview();
            lastPreviewPath_.clear();
            updateToolbarAndStatus();
        }
    });
    connect(tab, &BrowserTabWidget::selectionSummaryChanged, this, [this, tab] {
        if (tab != currentBrowserTab()) return;
        if (tab->selectedCount() != 1 || tab->currentFocusedIsDir()) {
            previewPanel_->clearPreview();
            lastPreviewPath_.clear();
        }
        updateToolbarAndStatus();
    });
    connect(tab, &BrowserTabWidget::archiveDoubleClicked, this, [this](const QString& p) { openArchiveInTab(p); });
    connect(tab, &BrowserTabWidget::nestedArchiveRequested, this, &MainWindow::onNestedArchiveRequested);
    connect(tab, &BrowserTabWidget::entryPreviewRequested, this, &MainWindow::onPreviewRequested);
    connect(tab, &BrowserTabWidget::filesDropped, this, &MainWindow::onFilesDroppedInTab);
    connect(tab, &BrowserTabWidget::contextActionRequested, this, &MainWindow::onContextAction);
    return tab;
}

void MainWindow::openHomeTab() {
    const int existing = tabs_->indexOf(homeWidget_);
    if (existing >= 0) {
        tabs_->setCurrentIndex(existing);
    } else {
        const int idx = tabs_->insertTab(0, homeWidget_, ThemeManager::icon("home", ThemeManager::currentPalette().accent, 16), tr("Home"));
        tabs_->setCurrentIndex(idx);
    }
    homeWidget_->refresh(settings_, engine_.formatCapabilities());
    addressEdit_->setText("Home");
    updateToolbarAndStatus();
}

void MainWindow::openFolderInTab(const QString& dirPath) {
    if (dirPath.isEmpty()) return;
    auto* tab = createBrowserTab();
    tab->openLocalFolder(dirPath);
    const int idx = tabs_->addTab(tab, ThemeManager::icon("folder", ThemeManager::currentPalette().accent, 16), tab->tabTitle());
    tabs_->setCurrentIndex(idx);
}

void MainWindow::openArchiveInTab(const QString& archivePath, const QString& knownPassword) {
    if (archivePath.isEmpty()) return;
    QString usedPassword = knownPassword;

    PasswordCallback passCb = [this, &usedPassword](const std::string& arcName, bool retry) -> std::optional<std::string> {
        PasswordDialog dlg(QString::fromStdString(arcName), retry, this);
        if (dlg.exec() == QDialog::Accepted) {
            usedPassword = dlg.password();
            return usedPassword.toStdString();
        }
        return std::nullopt;
    };

    statusMsg_->setText("Opening archive...");
    QApplication::setOverrideCursor(Qt::WaitCursor);
    auto res = engine_.openAndList(std::filesystem::path(archivePath.toStdWString()), usedPassword.toStdString(), passCb);
    QApplication::restoreOverrideCursor();

    if (!res.ok()) {
        QMessageBox::warning(this, "Cannot Open Archive",
                             QString::fromStdString(res.error.message + (res.error.detail.empty() ? "" : ("\n\n" + res.error.detail))));
        statusMsg_->setText("Failed to open archive.");
        return;
    }

    auto* tab = createBrowserTab();
    tab->openArchiveData(archivePath, res.value->first, res.value->second, usedPassword);
    const int idx = tabs_->addTab(tab, ThemeManager::icon("archive", ThemeManager::currentPalette().accent, 16), tab->tabTitle());
    tabs_->setCurrentIndex(idx);

    recordRecentArchive(archivePath);
    setWindowTitle(tab->tabTitle() + " — CatoRAR");
    statusMsg_->setText(QString("Opened %1 (%2 files)").arg(tab->tabTitle()).arg(res.value->first.fileCount));
}

void MainWindow::recordRecentArchive(const QString& path) {
    const std::string s = QDir::toNativeSeparators(path).toStdString();
    auto& rec = settings_.recentArchives;
    rec.erase(std::remove(rec.begin(), rec.end(), s), rec.end());
    rec.insert(rec.begin(), s);
    if (rec.size() > 15) rec.resize(15);
    SettingsStore::save(settings_);
    sidebar_->refresh(settings_);
    homeWidget_->refresh(settings_, engine_.formatCapabilities());
}

void MainWindow::runBackgroundOperation(const QString& title,
                                        OperationTask::WorkFn work,
                                        std::function<void(const Error&)> onDone) {
    auto* task = new OperationTask(title, std::move(work), true);
    auto* dlg = new ProgressDialog(task, this);

    activeBackgroundOps_++;
    statusBgOps_->setText(QString("Active Ops: %1").arg(activeBackgroundOps_));

    connect(dlg, &ProgressDialog::minimizedToBackground, this, [this, title] {
        statusMsg_->setText(title + " running in background...");
    });
    connect(task, &OperationTask::finished, this, [this, task, dlg, onDone](const Error& err) {
        activeBackgroundOps_ = std::max(0, activeBackgroundOps_ - 1);
        statusBgOps_->setText(activeBackgroundOps_ > 0 ? QString("Active Ops: %1").arg(activeBackgroundOps_) : "");
        if (onDone) onDone(err);
        if (err.ok()) {
            statusMsg_->setText(task->title() + " completed.");
            dlg->deleteLater();
        }
        task->deleteLater();
    });

    dlg->show();
    task->startAsync();
}

void MainWindow::actionOpenArchiveDialog() {
    const QString path = QFileDialog::getOpenFileName(
        this, "Open Archive", "",
        "All Archives (*.zip *.zipx *.7z *.rar *.tar *.gz *.tgz *.bz2 *.tbz2 *.xz *.txz *.zst *.tzst *.lz4 *.iso *.cab *.arj *.lzh *.lha *.cpio *.rpm *.deb *.wim *.dmg *.vhd *.vhdx *.udf *.xar *.apk *.jar *.war *.ear *.001);;All Files (*.*)");
    if (!path.isEmpty()) openArchiveInTab(path);
}

void MainWindow::actionCreateArchive(const QStringList& preselected) {
    auto* b = currentBrowserTab();
    // If currently inside a writable archive and no external files preselected, prompt to add files into this archive
    if (preselected.isEmpty() && b && b->mode() == BrowserTabWidget::Mode::Archive) {
        const QStringList toAdd = QFileDialog::getOpenFileNames(this, "Select Files to Add to " + b->tabTitle());
        if (toAdd.isEmpty()) return;
        std::vector<std::filesystem::path> files;
        for (const auto& s : toAdd) files.emplace_back(s.toStdWString());
        const auto arcPath = std::filesystem::path(b->archiveFilePath().toStdWString());
        const std::string pass = b->archivePassword().toStdString();
        runBackgroundOperation(
            "Adding files to " + b->tabTitle(),
            [this, arcPath, files, pass](OperationControl& ctrl, ProgressCallback cb) {
                return engine_.addFilesToArchive(arcPath, files, {}, pass, std::move(cb), &ctrl);
            },
            [this, arcStr = b->archiveFilePath(), passStr = b->archivePassword()](const Error& err) {
                if (err.ok()) openArchiveInTab(arcStr, passStr);
            });
        return;
    }

    QStringList inputs = preselected;
    if (inputs.isEmpty() && b && b->mode() == BrowserTabWidget::Mode::LocalFolder) {
        inputs = b->selectedPaths();
    }
    if (inputs.isEmpty()) {
        inputs = QFileDialog::getOpenFileNames(this, "Select Files to Compress");
    }
    if (inputs.isEmpty()) return;

    CreateArchiveDialog dlg(inputs, engine_.isSevenZipAvailable(), settings_, this);
    if (dlg.exec() != QDialog::Accepted) return;

    const CreateOptions opts = dlg.buildOptions();
    std::vector<std::filesystem::path> stdInputs;
    for (const auto& p : inputs) stdInputs.emplace_back(p.toStdWString());

    runBackgroundOperation(
        "Creating " + QString::fromStdWString(opts.outputPath.filename().wstring()),
        [this, stdInputs, opts](OperationControl& ctrl, ProgressCallback cb) {
            return engine_.create(stdInputs, opts, std::move(cb), &ctrl);
        },
        [this, outPath = QString::fromStdWString(opts.outputPath.wstring()), pass = QString::fromStdString(opts.password), split = opts.splitVolumeBytes](const Error& err) {
            if (err.ok()) {
                const QString openTarget = (split > 0) ? (outPath + ".001") : outPath;
                if (QFile::exists(openTarget)) recordRecentArchive(openTarget);
                if (auto* cur = currentBrowserTab(); cur && cur->mode() == BrowserTabWidget::Mode::LocalFolder) {
                    cur->refresh();
                }
            }
        });
}

void MainWindow::actionExtract(bool selectedOnly) {
    QString arcPath;
    QStringList selEntries;
    QString knownPass;

    if (auto* b = currentBrowserTab()) {
        if (b->mode() == BrowserTabWidget::Mode::Archive) {
            arcPath = b->archiveFilePath();
            knownPass = b->archivePassword();
            if (selectedOnly || b->selectedCount() > 0) selEntries = b->selectedPaths();
        } else {
            const auto sp = b->selectedPaths();
            if (sp.size() == 1 && FormatDetector::isLikelyArchive(std::filesystem::path(sp.first().toStdWString()))) {
                arcPath = sp.first();
            }
        }
    }

    if (arcPath.isEmpty()) {
        actionQuickExtractDialog();
        return;
    }

    ExtractDialog dlg(arcPath, selEntries, settings_, this);
    if (dlg.exec() != QDialog::Accepted) return;

    ExtractOptions opts = dlg.buildOptions();
    if (opts.password.empty() && !knownPass.isEmpty()) opts.password = knownPass.toStdString();
    opts.securityLimits = settings_.securityLimits;

    const std::string destUtf8 = QString::fromStdWString(opts.destinationDir.wstring()).toStdString();
    auto& rd = settings_.recentExtractDestinations;
    rd.erase(std::remove(rd.begin(), rd.end(), destUtf8), rd.end());
    rd.insert(rd.begin(), destUtf8);
    if (rd.size() > 10) rd.resize(10);
    SettingsStore::save(settings_);

    const bool openAfter = dlg.openDestinationAfter();
    const auto arcFsPath = std::filesystem::path(arcPath.toStdWString());

    runBackgroundOperation(
        "Extracting " + QFileInfo(arcPath).fileName(),
        [this, arcFsPath, opts](OperationControl& ctrl, ProgressCallback cb) {
            return engine_.extract(arcFsPath, opts, std::move(cb), nullptr, nullptr, &ctrl);
        },
        [openAfter, dest = opts.destinationDir](const Error& err) {
            if (err.ok() && openAfter) {
                WindowsPlatform::openWithDefaultApp(dest);
            }
        });
}

void MainWindow::actionQuickExtractDialog() {
    const QString path = QFileDialog::getOpenFileName(this, "Select Archive to Extract");
    if (path.isEmpty()) return;
    ExtractDialog dlg(path, {}, settings_, this);
    if (dlg.exec() != QDialog::Accepted) return;
    ExtractOptions opts = dlg.buildOptions();
    opts.securityLimits = settings_.securityLimits;
    const bool openAfter = dlg.openDestinationAfter();
    runBackgroundOperation(
        "Extracting " + QFileInfo(path).fileName(),
        [this, arc = std::filesystem::path(path.toStdWString()), opts](OperationControl& ctrl, ProgressCallback cb) {
            return engine_.extract(arc, opts, std::move(cb), nullptr, nullptr, &ctrl);
        },
        [openAfter, dest = opts.destinationDir](const Error& err) {
            if (err.ok() && openAfter) WindowsPlatform::openWithDefaultApp(dest);
        });
}

void MainWindow::actionTestArchive() {
    auto* b = currentBrowserTab();
    QString arcPath;
    QString pass;
    if (b && b->mode() == BrowserTabWidget::Mode::Archive) {
        arcPath = b->archiveFilePath();
        pass = b->archivePassword();
    } else if (b && b->selectedCount() == 1) {
        arcPath = b->currentFocusedPath();
    } else {
        arcPath = QFileDialog::getOpenFileName(this, "Select Archive to Test");
    }
    if (arcPath.isEmpty()) return;

    auto reportPtr = std::make_shared<TestReport>();
    runBackgroundOperation(
        "Testing " + QFileInfo(arcPath).fileName(),
        [this, p = std::filesystem::path(arcPath.toStdWString()), pass = pass.toStdString(), reportPtr](OperationControl& ctrl, ProgressCallback cb) {
            auto r = engine_.test(p, pass, nullptr, std::move(cb), &ctrl);
            if (!r.ok()) return r.error;
            *reportPtr = *r.value;
            return reportPtr->passed ? Error::success() : Error::make(2205, "Integrity test detected errors");
        },
        [this, reportPtr, arcPath](const Error& err) {
            if (err.ok() && reportPtr->passed) {
                QMessageBox::information(
                    this, "Archive Integrity Verified",
                    QString("PASSED — No errors found in %1.\n\nEntries verified: %2\nBytes checked: %3\nBackend: %4")
                        .arg(QFileInfo(arcPath).fileName())
                        .arg(reportPtr->entriesTested)
                        .arg(ArchiveListModel::formatSize(reportPtr->bytesVerified))
                        .arg(QString::fromStdString(reportPtr->backendName)));
            } else {
                QString details;
                for (const auto& e : reportPtr->errors) details += "• " + QString::fromStdString(e) + "\n";
                if (details.isEmpty()) details = QString::fromStdString(err.message);
                QMessageBox::warning(this, "Integrity Test Failed", details);
            }
        });
}

void MainWindow::actionViewPreview() {
    if (auto* b = currentBrowserTab()) {
        if (!actPreviewPanel_->isChecked()) {
            actPreviewPanel_->setChecked(true);
            return;
        }
        previewPanel_->show();
        const QString p = b->currentFocusedPath();
        if (!p.isEmpty() && !b->currentFocusedIsDir()) {
            onPreviewRequested(p, b->mode() == BrowserTabWidget::Mode::Archive, 0);
        }
    }
}

void MainWindow::actionDeleteEntries() {
    auto* b = currentBrowserTab();
    if (!b) return;
    if (b->mode() == BrowserTabWidget::Mode::LocalFolder) {
        b->deleteSelectedLocal();
        return;
    }
    const auto sel = b->selectedPaths();
    if (sel.isEmpty()) return;
    if (QMessageBox::question(this, "Delete Archive Entries",
                              QString("Delete %1 selected entry(ies) from %2 via verified rebuild?")
                                  .arg(sel.size()).arg(b->tabTitle())) != QMessageBox::Yes) {
        return;
    }
    std::vector<std::string> paths;
    for (const auto& s : sel) paths.push_back(s.toStdString());
    const auto arcPath = std::filesystem::path(b->archiveFilePath().toStdWString());
    const std::string pass = b->archivePassword().toStdString();

    runBackgroundOperation(
        "Updating " + b->tabTitle(),
        [this, arcPath, paths, pass](OperationControl& ctrl, ProgressCallback cb) {
            return engine_.deleteEntriesFromArchive(arcPath, paths, pass, std::move(cb), &ctrl);
        },
        [this, arcStr = b->archiveFilePath(), passStr = b->archivePassword()](const Error& err) {
            if (err.ok()) openArchiveInTab(arcStr, passStr);
        });
}

void MainWindow::actionRenameEntry() {
    auto* b = currentBrowserTab();
    if (!b) return;
    if (b->mode() == BrowserTabWidget::Mode::LocalFolder) {
        b->renameSelectedLocal();
        return;
    }
    const auto sel = b->selectedPaths();
    if (sel.size() != 1) return;
    bool ok = false;
    const QString newPath = QInputDialog::getText(this, "Rename Archive Entry", "New internal path:", QLineEdit::Normal, sel.first(), &ok);
    if (!ok || newPath.trimmed().isEmpty() || newPath == sel.first()) return;

    const auto arcPath = std::filesystem::path(b->archiveFilePath().toStdWString());
    const std::string pass = b->archivePassword().toStdString();
    runBackgroundOperation(
        "Renaming entry in " + b->tabTitle(),
        [this, arcPath, oldP = sel.first().toStdString(), newP = newPath.trimmed().toStdString(), pass](OperationControl& ctrl, ProgressCallback cb) {
            return engine_.renameEntryInArchive(arcPath, oldP, newP, pass, std::move(cb), &ctrl);
        },
        [this, arcStr = b->archiveFilePath(), passStr = b->archivePassword()](const Error& err) {
            if (err.ok()) openArchiveInTab(arcStr, passStr);
        });
}

void MainWindow::actionFindInArchive() {
    auto* b = currentBrowserTab();
    if (!b || b->mode() != BrowserTabWidget::Mode::Archive) {
        searchEdit_->setFocus();
        return;
    }
    SearchArchiveDialog dlg(b->allArchiveEntries(), this);
    if (dlg.exec() == QDialog::Accepted) {
        const auto matched = dlg.selectedMatchedPaths();
        if (!matched.isEmpty()) {
            ExtractDialog exDlg(b->archiveFilePath(), matched, settings_, this);
            if (exDlg.exec() == QDialog::Accepted) {
                auto opts = exDlg.buildOptions();
                opts.securityLimits = settings_.securityLimits;
                if (opts.password.empty()) opts.password = b->archivePassword().toStdString();
                runBackgroundOperation(
                    "Extracting matched files",
                    [this, arc = std::filesystem::path(b->archiveFilePath().toStdWString()), opts](OperationControl& ctrl, ProgressCallback cb) {
                        return engine_.extract(arc, opts, std::move(cb), nullptr, nullptr, &ctrl);
                    });
            }
        }
    }
}

void MainWindow::actionRepairArchive() {
    auto* b = currentBrowserTab();
    QString arcPath = (b && b->mode() == BrowserTabWidget::Mode::Archive) ? b->archiveFilePath() : QString();
    if (arcPath.isEmpty()) arcPath = QFileDialog::getOpenFileName(this, "Select Archive to Salvage / Rebuild");
    if (arcPath.isEmpty()) return;

    const auto det = FormatDetector::detectFile(std::filesystem::path(arcPath.toStdWString()));
    const auto* cap = FormatCapabilities::find(det.format, engine_.isSevenZipAvailable());
    if (!cap || !cap->canCreate) {
        QMessageBox::information(
            this, "Archive Repair Capability",
            QString("Format '%1' does not support native in-place repair or recovery records in CatoRAR.\n\n"
                    "CatoRAR never simulates fake repair. You can use Tools → Convert Archive to extract intact readable entries into a clean new 7Z or ZIP archive.")
                .arg(cap ? QString::fromStdString(cap->displayName) : "Unknown"));
        return;
    }

    QFileInfo fi(arcPath);
    const QString outPath = QFileDialog::getSaveFileName(
        this, "Save Verified Rebuilt Archive",
        fi.dir().filePath(fi.completeBaseName() + "_rebuilt." + QString::fromStdString(cap->id)));
    if (outPath.isEmpty()) return;

    CreateOptions co;
    co.outputPath = std::filesystem::path(outPath.toStdWString());
    co.format = det.format;
    co.testAfterCreation = true;
    runBackgroundOperation(
        "Rebuilding & verifying " + fi.fileName(),
        [this, src = std::filesystem::path(arcPath.toStdWString()), co](OperationControl& ctrl, ProgressCallback cb) {
            return engine_.convertArchive(src, co, {}, std::move(cb), nullptr, &ctrl);
        },
        [this, outPath](const Error& err) {
            if (err.ok()) {
                QMessageBox::information(this, "Rebuild Verified", "Archive successfully rebuilt and verified:\n" + outPath);
                openArchiveInTab(outPath);
            }
        });
}

void MainWindow::actionArchiveInfo() {
    auto* b = currentBrowserTab();
    if (!b || b->mode() != BrowserTabWidget::Mode::Archive) {
        ArchiveInfoDialog dlg({}, {}, engine_, this);
        dlg.exec();
        return;
    }
    ArchiveInfoDialog dlg(b->archiveInfo(), b->allArchiveEntries(), engine_, this);
    dlg.exec();
}

void MainWindow::actionConvertArchive() {
    auto* b = currentBrowserTab();
    QString src = (b && b->mode() == BrowserTabWidget::Mode::Archive) ? b->archiveFilePath() : QString();
    if (src.isEmpty()) src = QFileDialog::getOpenFileName(this, "Select Archive to Convert");
    if (src.isEmpty()) return;

    ConvertArchiveDialog dlg(src, engine_.isSevenZipAvailable(), this);
    if (dlg.exec() != QDialog::Accepted) return;
    const auto opts = dlg.targetOptions();
    const std::string pass = (b && b->mode() == BrowserTabWidget::Mode::Archive) ? b->archivePassword().toStdString() : "";

    runBackgroundOperation(
        "Converting " + QFileInfo(src).fileName(),
        [this, srcP = std::filesystem::path(src.toStdWString()), opts, pass](OperationControl& ctrl, ProgressCallback cb) {
            return engine_.convertArchive(srcP, opts, pass, std::move(cb), nullptr, &ctrl);
        },
        [this, out = QString::fromStdWString(opts.outputPath.wstring())](const Error& err) {
            if (err.ok()) openArchiveInTab(out);
        });
}

void MainWindow::actionBenchmark() {
    BenchmarkDialog dlg(this);
    dlg.exec();
}

void MainWindow::actionCalculateChecksum(const QString& explicitPath) {
    QString target = explicitPath;
    if (target.isEmpty()) {
        if (auto* b = currentBrowserTab()) {
            if (b->mode() == BrowserTabWidget::Mode::Archive) target = b->archiveFilePath();
            else if (b->selectedCount() == 1 && !b->currentFocusedIsDir()) target = b->currentFocusedPath();
        }
    }
    if (target.isEmpty()) target = QFileDialog::getOpenFileName(this, "Select File for Checksum");
    if (target.isEmpty()) return;
    ChecksumDialog dlg(target, this);
    dlg.exec();
}

void MainWindow::actionOpenSettings() {
    SettingsDialog dlg(settings_, engine_, QCoreApplication::applicationFilePath(), this);
    connect(&dlg, &SettingsDialog::settingsApplied, this, [this](const AppSettings& updated) {
        const bool langChanged = (updated.language != settings_.language);
        settings_ = updated;
        SettingsStore::save(settings_);
        Logger::instance().setEnabled(settings_.enableLogging);
        if (langChanged) applyLanguage(QString::fromStdString(settings_.language));
        applyThemeAndIcons();
    });
    if (dlg.exec() == QDialog::Accepted) {
        settings_ = dlg.resultSettings();
        SettingsStore::save(settings_);
        applyLanguage(QString::fromStdString(settings_.language));
        applyThemeAndIcons();
    }
}

void MainWindow::actionToggleTheme() {
    settings_.themeMode = (ThemeManager::currentPalette().isDark) ? ThemeMode::Light : ThemeMode::Dark;
    SettingsStore::save(settings_);
    applyThemeAndIcons();
}

void MainWindow::onCurrentTabChanged(int) {
    auto* b = currentBrowserTab();
    previewPanel_->setVisible(settings_.showPreviewPanel && b);
    previewPanel_->clearPreview();
    lastPreviewPath_.clear();
    searchEdit_->setVisible(b != nullptr);
    {
        QSignalBlocker signalsBlocked(searchEdit_);
        searchEdit_->setText(b ? b->property("filterText").toString() : QString());
    }
    if (b) {
        addressEdit_->setText(b->currentLocation());
        setWindowTitle(b->tabTitle() + " — CatoRAR");
    } else {
        addressEdit_->setText("Home");
        setWindowTitle("CatoRAR — Advanced Windows Archive Manager");
    }
    updateToolbarAndStatus();
    ThemeManager::reveal(tabs_->currentWidget());
}

void MainWindow::onTabCloseRequested(int idx) {
    QWidget* w = tabs_->widget(idx);
    if (w == homeWidget_) {
        if (tabs_->count() > 1) tabs_->removeTab(idx);
        return;
    }
    if (auto* b = qobject_cast<BrowserTabWidget*>(w)) {
        const QString loc = (b->mode() == BrowserTabWidget::Mode::Archive) ? b->archiveFilePath() : b->currentLocation();
        if (!loc.isEmpty()) {
            closedTabHistory_.push_back(loc);
            if (closedTabHistory_.size() > 15) closedTabHistory_.pop_front();
        }
    }
    tabs_->removeTab(idx);
    w->deleteLater();
    if (tabs_->count() == 0) openHomeTab();
}

void MainWindow::onAddressEntered() {
    const QString txt = addressEdit_->text().trimmed();
    if (txt.compare("Home", Qt::CaseInsensitive) == 0) {
        openHomeTab();
        return;
    }
    QFileInfo fi(txt);
    if (fi.isDir()) {
        if (auto* b = currentBrowserTab()) b->openLocalFolder(txt);
        else openFolderInTab(txt);
    } else if (fi.isFile()) {
        openArchiveInTab(txt);
    } else {
        statusMsg_->setText("Path not found: " + txt);
    }
}

void MainWindow::onFilterEdited(const QString& text) {
    if (auto* b = currentBrowserTab()) {
        b->setProperty("filterText", text);
        b->setFilterText(text);
    }
}

void MainWindow::onPreviewRequested(const QString& path, bool isArchiveMode, uint64_t sizeHint) {
    lastPreviewPath_ = path;
    lastPreviewIsArchive_ = isArchiveMode;
    if (!previewPanel_->isVisible()) return;

    if (!isArchiveMode) {
        std::ifstream in(std::filesystem::path(path.toStdWString()), std::ios::binary);
        if (!in) {
            previewPanel_->showMessage(QFileInfo(path).fileName(), "Cannot open file for preview.");
            return;
        }
        std::vector<uint8_t> buf(static_cast<size_t>(std::min<uint64_t>(
            sizeHint > 0 ? sizeHint : SafePreviewEngine::kDefaultMaxPreviewBytes,
            SafePreviewEngine::kDefaultMaxPreviewBytes)));
        in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
        buf.resize(static_cast<size_t>(in.gcount()));
        auto payload = SafePreviewEngine::buildPreview(QFileInfo(path).fileName().toStdString(), buf, sizeHint);
        previewPanel_->showPreview(payload, true);
        return;
    }

    auto* b = currentBrowserTab();
    if (!b || b->mode() != BrowserTabWidget::Mode::Archive) return;
    auto res = engine_.extractEntryToMemory(
        std::filesystem::path(b->archiveFilePath().toStdWString()),
        path.toStdString(),
        SafePreviewEngine::kDefaultMaxPreviewBytes,
        b->archivePassword().toStdString());
    if (!res.ok()) {
        previewPanel_->showMessage(QFileInfo(path).fileName(),
                                   "Preview unavailable: " + QString::fromStdString(res.error.message));
        return;
    }
    auto payload = SafePreviewEngine::buildPreview(QFileInfo(path).fileName().toStdString(), *res.value, sizeHint);
    previewPanel_->showPreview(payload, true);
}

void MainWindow::onNestedArchiveRequested(const QString& internalArchivePath) {
    auto* b = currentBrowserTab();
    if (!b || b->mode() != BrowserTabWidget::Mode::Archive) return;
    auto td = ExtractionGuard::createSecureTempDir("nested");
    if (!td.ok()) return;
    sessionTempDirs_.push_back(*td.value);

    ExtractOptions eo;
    eo.destinationDir = *td.value;
    eo.selectedPaths = {internalArchivePath.toStdString()};
    eo.overwritePolicy = OverwritePolicy::OverwriteAll;
    eo.password = b->archivePassword().toStdString();

    if (engine_.extract(std::filesystem::path(b->archiveFilePath().toStdWString()), eo).ok()) {
        ExtractionGuard g(*td.value);
        auto chk = g.validateEntryPath(internalArchivePath.toStdString(), false, true);
        if (chk.isSafe() && std::filesystem::exists(chk.resolvedTargetPath)) {
            openArchiveInTab(QString::fromStdWString(chk.resolvedTargetPath.wstring()));
        }
    }
}

void MainWindow::onFilesDroppedInTab(const QStringList& paths) {
    auto* b = currentBrowserTab();
    if (paths.size() == 1 && FormatDetector::isLikelyArchive(std::filesystem::path(paths.first().toStdWString()))) {
        openArchiveInTab(paths.first());
        return;
    }
    if (b && b->mode() == BrowserTabWidget::Mode::Archive) {
        std::vector<std::filesystem::path> files;
        for (const auto& s : paths) files.emplace_back(s.toStdWString());
        const auto arcPath = std::filesystem::path(b->archiveFilePath().toStdWString());
        const std::string pass = b->archivePassword().toStdString();
        runBackgroundOperation(
            "Adding dropped files to " + b->tabTitle(),
            [this, arcPath, files, pass](OperationControl& ctrl, ProgressCallback cb) {
                return engine_.addFilesToArchive(arcPath, files, {}, pass, std::move(cb), &ctrl);
            },
            [this, arcStr = b->archiveFilePath(), passStr = b->archivePassword()](const Error& err) {
                if (err.ok()) openArchiveInTab(arcStr, passStr);
            });
    } else {
        actionCreateArchive(paths);
    }
}

void MainWindow::onContextAction(const QString& action) {
    if (action == "extract_selected") actionExtract(true);
    else if (action == "extract") actionExtract(false);
    else if (action == "view") actionViewPreview();
    else if (action == "open_external") emit previewPanel_->openExternalRequested();
    else if (action == "add") actionCreateArchive();
    else if (action == "rename") actionRenameEntry();
    else if (action == "delete") actionDeleteEntries();
    else if (action == "test") actionTestArchive();
    else if (action == "info") actionArchiveInfo();
    else if (action == "hash") actionCalculateChecksum();
}

void MainWindow::updateToolbarAndStatus() {
    auto* b = currentBrowserTab();
    const bool inArchive = (b && b->mode() == BrowserTabWidget::Mode::Archive);

    if (navBar_) navBar_->setVisible(b != nullptr);
    backBtn_->setEnabled(b && b->canGoBack());
    forwardBtn_->setEnabled(b && b->canGoForward());
    upBtn_->setEnabled(b != nullptr);
    refreshBtn_->setEnabled(b != nullptr);
    statusSelected_->setVisible(b != nullptr);
    statusSize_->setVisible(b != nullptr);
    statusRatio_->setVisible(inArchive);

    if (b) {
        statusSelected_->setText(QString("Selected: %1").arg(b->selectedCount()));
        statusSize_->setText("Total: " + ArchiveListModel::formatSize(
            b->selectedCount() > 0 ? b->selectedTotalBytes() : (inArchive ? b->archiveInfo().totalUncompressedSize : 0)));
        if (inArchive && b->archiveInfo().totalUncompressedSize > 0) {
            const double r = 100.0 * static_cast<double>(b->archiveInfo().physicalSize) /
                             static_cast<double>(b->archiveInfo().totalUncompressedSize);
            statusRatio_->setText(QString("Ratio: %1%").arg(QString::number(r, 'f', 1)));
        } else {
            statusRatio_->setText("Ratio: --");
        }
    } else {
        statusSelected_->setText("Selected: 0");
        statusSize_->setText("Total: 0 B");
        statusRatio_->setText("Ratio: --");
    }
}

void MainWindow::handleStartupArguments(const QStringList& args) {
    if (args.isEmpty()) return;
    if (args.first() == "--add" && args.size() >= 2) {
        actionCreateArchive(args.mid(1));
    } else if ((args.first() == "--quick-zip" || args.first() == "--quick-7z") && args.size() >= 2) {
        const bool is7z = (args.first() == "--quick-7z");
        QFileInfo fi(args[1]);
        CreateOptions co;
        co.outputPath = std::filesystem::path(fi.dir().filePath(fi.completeBaseName() + (is7z ? ".7z" : ".zip")).toStdWString());
        co.format = is7z ? ArchiveFormat::SevenZip : ArchiveFormat::Zip;
        co.testAfterCreation = true;
        std::vector<std::filesystem::path> ins;
        for (int i = 1; i < args.size(); ++i) ins.emplace_back(args[i].toStdWString());
        runBackgroundOperation("Quick Compress", [this, ins, co](OperationControl& ctrl, ProgressCallback cb) {
            return engine_.create(ins, co, std::move(cb), &ctrl);
        });
    } else if (args.first() == "--extract" && args.size() >= 2) {
        openArchiveInTab(args[1]);
        actionExtract(false);
    } else if ((args.first() == "--extract-here" || args.first() == "--extract-folder") && args.size() >= 2) {
        QFileInfo fi(args[1]);
        ExtractOptions eo;
        eo.destinationDir = (args.first() == "--extract-folder")
                                ? std::filesystem::path(fi.dir().filePath(fi.completeBaseName()).toStdWString())
                                : std::filesystem::path(fi.absolutePath().toStdWString());
        eo.overwritePolicy = settings_.defaultOverwritePolicy;
        eo.securityLimits = settings_.securityLimits;
        runBackgroundOperation("Extracting " + fi.fileName(), [this, arc = std::filesystem::path(args[1].toStdWString()), eo](OperationControl& ctrl, ProgressCallback cb) {
            return engine_.extract(arc, eo, std::move(cb), nullptr, nullptr, &ctrl);
        });
    } else if (args.first() == "--test" && args.size() >= 2) {
        openArchiveInTab(args[1]);
        actionTestArchive();
    } else if (args.first() == "--hash" && args.size() >= 2) {
        actionCalculateChecksum(args[1]);
    } else if (QFileInfo::exists(args.first())) {
        QFileInfo fi(args.first());
        if (fi.isDir()) openFolderInTab(args.first());
        else openArchiveInTab(args.first());
    }
}

} // namespace catorar::ui
