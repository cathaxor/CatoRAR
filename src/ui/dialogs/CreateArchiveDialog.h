#pragma once

#include "core/FormatCapabilities.h"
#include "core/Types.h"
#include "settings/AppSettings.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QSpinBox>

namespace catorar::ui {

class CreateArchiveDialog : public QDialog {
    Q_OBJECT
public:
    CreateArchiveDialog(const QStringList& inputPaths,
                        bool sevenZipAvailable,
                        AppSettings& settings,
                        QWidget* parent = nullptr);

    CreateOptions buildOptions() const;

private slots:
    void onFormatChanged();
    void updateMemoryEstimate();
    void onPasswordEdited();
    void onGeneratePassword();
    void onLoadProfile(int idx);
    void onSaveProfile();
    void onBrowseOutput();

private:
    bool sevenZipAvailable_ = false;
    AppSettings& settings_;
    QStringList inputPaths_;

    QComboBox* profileCombo_ = nullptr;
    QLineEdit* outputEdit_ = nullptr;
    QComboBox* formatCombo_ = nullptr;
    QComboBox* levelCombo_ = nullptr;
    QComboBox* methodCombo_ = nullptr;
    QComboBox* dictCombo_ = nullptr;
    QComboBox* wordCombo_ = nullptr;
    QComboBox* solidCombo_ = nullptr;
    QSpinBox* threadsSpin_ = nullptr;
    QComboBox* splitCombo_ = nullptr;
    QLabel* memEstimateLabel_ = nullptr;
    QLabel* formatNoteLabel_ = nullptr;

    QLineEdit* passEdit_ = nullptr;
    QLineEdit* passConfirmEdit_ = nullptr;
    QCheckBox* showPassCheck_ = nullptr;
    QProgressBar* strengthBar_ = nullptr;
    QLabel* strengthLabel_ = nullptr;
    QComboBox* encCombo_ = nullptr;
    QCheckBox* encHeadersCheck_ = nullptr;

    QCheckBox* deleteSourceCheck_ = nullptr;
    QCheckBox* testAfterCheck_ = nullptr;
    QCheckBox* preserveTimeCheck_ = nullptr;
    QCheckBox* preservePermCheck_ = nullptr;
};

} // namespace catorar::ui
