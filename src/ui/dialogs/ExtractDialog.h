#pragma once

#include "core/Types.h"
#include "settings/AppSettings.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLineEdit>
#include <QRadioButton>

namespace catorar::ui {

class ExtractDialog : public QDialog {
    Q_OBJECT
public:
    ExtractDialog(const QString& archivePath,
                  const QStringList& selectedEntries,
                  const AppSettings& settings,
                  QWidget* parent = nullptr);

    ExtractOptions buildOptions() const;
    bool openDestinationAfter() const;

private:
    QString archivePath_;
    QStringList selectedEntries_;

    QComboBox* destCombo_ = nullptr;
    QRadioButton* allRadio_ = nullptr;
    QRadioButton* selectedRadio_ = nullptr;
    QCheckBox* preservePathsCheck_ = nullptr;
    QComboBox* overwriteCombo_ = nullptr;
    QLineEdit* passEdit_ = nullptr;
    QCheckBox* openAfterCheck_ = nullptr;
    QCheckBox* deleteArchiveCheck_ = nullptr;
};

} // namespace catorar::ui
