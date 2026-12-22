#pragma once

#include "core/FormatCapabilities.h"
#include "settings/AppSettings.h"

#include <QWidget>
#include <QListWidget>
#include <QLabel>
#include <QFrame>

namespace catorar::ui {

class HomeDashboardWidget : public QWidget {
    Q_OBJECT
public:
    explicit HomeDashboardWidget(QWidget* parent = nullptr);

    void refresh(const AppSettings& settings, const std::vector<FormatCapability>& capabilities);

signals:
    void openArchiveRequested();
    void createArchiveRequested();
    void quickExtractRequested();
    void openSettingsRequested();
    void openPathRequested(const QString& path);
    void filesDroppedForArchive(const QStringList& paths);

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragLeaveEvent(QDragLeaveEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    void setDragActive(bool active);

    QFrame* dropCard_ = nullptr;
    QListWidget* recentList_ = nullptr;
    QListWidget* favoritesList_ = nullptr;
    QLabel* recentEmpty_ = nullptr;
    QLabel* favoritesEmpty_ = nullptr;
    QLabel* formatsSummaryLabel_ = nullptr;
};

} // namespace catorar::ui
