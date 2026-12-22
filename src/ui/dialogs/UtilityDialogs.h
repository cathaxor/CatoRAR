#pragma once

#include "archive/ArchiveEngine.h"
#include "core/Types.h"
#include "settings/AppSettings.h"

#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QStackedWidget>
#include <QTableWidget>
#include <vector>

namespace catorar::ui {

class PasswordDialog : public QDialog {
    Q_OBJECT
public:
    PasswordDialog(const QString& archiveName, bool isRetry, QWidget* parent = nullptr);
    QString password() const;

private:
    QLineEdit* passEdit_ = nullptr;
};

class ArchiveInfoDialog : public QDialog {
    Q_OBJECT
public:
    ArchiveInfoDialog(const ArchiveInfo& info,
                      const std::vector<ArchiveEntry>& entries,
                      const ArchiveEngine& engine,
                      QWidget* parent = nullptr);
};

class SearchArchiveDialog : public QDialog {
    Q_OBJECT
public:
    SearchArchiveDialog(const std::vector<ArchiveEntry>& entries, QWidget* parent = nullptr);
    QStringList selectedMatchedPaths() const;

private slots:
    void runSearch();

private:
    const std::vector<ArchiveEntry>& entries_;
    QLineEdit* queryEdit_ = nullptr;
    QTableWidget* table_ = nullptr;
    QLabel* countLabel_ = nullptr;
};

class BenchmarkDialog : public QDialog {
    Q_OBJECT
public:
    explicit BenchmarkDialog(QWidget* parent = nullptr);

private slots:
    void runBench();

private:
    QTableWidget* table_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QPushButton* runBtn_ = nullptr;
};

class ConvertArchiveDialog : public QDialog {
    Q_OBJECT
public:
    ConvertArchiveDialog(const QString& sourceArchive, bool sevenZipAvailable, QWidget* parent = nullptr);
    CreateOptions targetOptions() const;

private:
    QLineEdit* outEdit_ = nullptr;
    class QComboBox* fmtCombo_ = nullptr;
    class QComboBox* lvlCombo_ = nullptr;
};

class ChecksumDialog : public QDialog {
    Q_OBJECT
public:
    explicit ChecksumDialog(const QString& filePath, QWidget* parent = nullptr);
};

class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    SettingsDialog(const AppSettings& current,
                   const ArchiveEngine& engine,
                   const QString& guiExePath,
                   QWidget* parent = nullptr);

    AppSettings resultSettings() const { return working_; }

signals:
    void settingsApplied(const catorar::AppSettings& updated);

private:
    AppSettings working_;
    const ArchiveEngine& engine_;
    QString guiExePath_;
    QListWidget* navList_ = nullptr;
    QStackedWidget* pages_ = nullptr;
};

} // namespace catorar::ui
