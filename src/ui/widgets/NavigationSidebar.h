#pragma once

#include "settings/AppSettings.h"

#include <QTreeWidget>
#include <QWidget>

namespace catorar::ui {

class NavigationSidebar : public QWidget {
    Q_OBJECT
public:
    explicit NavigationSidebar(QWidget* parent = nullptr);

    void refresh(const AppSettings& settings);

signals:
    void homeRequested();
    void folderRequested(const QString& path);
    void archiveRequested(const QString& path);

private:
    QTreeWidget* tree_ = nullptr;
};

} // namespace catorar::ui
