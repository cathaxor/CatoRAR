#pragma once

#include "archive/ArchiveEngine.h"
#include "operations/OperationWorker.h"
#include "settings/AppSettings.h"
#include "ui/widgets/BrowserTabWidget.h"
#include "ui/widgets/HomeDashboardWidget.h"
#include "ui/widgets/NavigationSidebar.h"
#include "ui/widgets/PreviewPanel.h"

#include <QAction>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QSplitter>
#include <QTabWidget>
#include <QToolBar>
#include <QTranslator>
#include <deque>
#include <memory>

namespace catorar::ui {

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(const QStringList& startupArgs = {}, QWidget* parent = nullptr);
    ~MainWindow() override;

    void handleStartupArguments(const QStringList& args);

public slots:
    void openHomeTab();
    void openArchiveInTab(const QString& archivePath, const QString& knownPassword = {});
    void openFolderInTab(const QString& dirPath);
    void actionOpenArchiveDialog();
    void actionCreateArchive(const QStringList& preselected = {});
    void actionExtract(bool selectedOnly = false);
    void actionQuickExtractDialog();
    void actionTestArchive();
    void actionViewPreview();
    void actionDeleteEntries();
    void actionRenameEntry();
    void actionFindInArchive();
    void actionRepairArchive();
    void actionArchiveInfo();
    void actionConvertArchive();
    void actionBenchmark();
    void actionCalculateChecksum(const QString& explicitPath = {});
    void actionOpenSettings();
    void actionToggleTheme();

private slots:
    void onCurrentTabChanged(int idx);
    void onTabCloseRequested(int idx);
    void onAddressEntered();
    void onFilterEdited(const QString& text);
    void onPreviewRequested(const QString& path, bool isArchiveMode, uint64_t sizeHint);
    void onNestedArchiveRequested(const QString& internalArchivePath);
    void onFilesDroppedInTab(const QStringList& paths);
    void onContextAction(const QString& action);
    void updateToolbarAndStatus();

protected:
    void closeEvent(QCloseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void setupMenus();
    void setupToolbar();
    void setupWorkspace();
    void setupStatusBar();
    void applyThemeAndIcons();
    void applyLanguage(const QString& langCode);
    void recordRecentArchive(const QString& path);
    void runBackgroundOperation(const QString& title,
                                OperationTask::WorkFn work,
                                std::function<void(const Error&)> onDone = nullptr);

    BrowserTabWidget* currentBrowserTab() const;
    BrowserTabWidget* createBrowserTab();

    ArchiveEngine engine_;
    AppSettings settings_;
    QTranslator translator_;

    QToolBar* mainToolBar_ = nullptr;
    QAction* actOpen_ = nullptr;
    QAction* actAdd_ = nullptr;
    QAction* actExtract_ = nullptr;
    QAction* actTest_ = nullptr;
    QAction* actView_ = nullptr;
    QAction* actDelete_ = nullptr;
    QAction* actFind_ = nullptr;
    QAction* actRepair_ = nullptr;
    QAction* actInfo_ = nullptr;
    QAction* actThemeToggle_ = nullptr;
    QAction* actSidebar_ = nullptr;
    QAction* actPreviewPanel_ = nullptr;

    QWidget* navBar_ = nullptr;
    QPushButton* backBtn_ = nullptr;
    QPushButton* forwardBtn_ = nullptr;
    QPushButton* upBtn_ = nullptr;
    QPushButton* refreshBtn_ = nullptr;
    QPushButton* newTabBtn_ = nullptr;
    QLineEdit* addressEdit_ = nullptr;
    QLineEdit* searchEdit_ = nullptr;

    QSplitter* mainSplitter_ = nullptr;
    NavigationSidebar* sidebar_ = nullptr;
    QTabWidget* tabs_ = nullptr;
    HomeDashboardWidget* homeWidget_ = nullptr;
    PreviewPanel* previewPanel_ = nullptr;

    QLabel* statusSelected_ = nullptr;
    QLabel* statusSize_ = nullptr;
    QLabel* statusRatio_ = nullptr;
    QLabel* statusBgOps_ = nullptr;
    QLabel* statusMsg_ = nullptr;

    QString lastPreviewPath_;
    bool lastPreviewIsArchive_ = false;
    int activeBackgroundOps_ = 0;
    std::deque<QString> closedTabHistory_;
    std::vector<std::filesystem::path> sessionTempDirs_;
};

} // namespace catorar::ui
