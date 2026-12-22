#pragma once

#include "operations/OperationWorker.h"

#include <QDialog>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>

namespace catorar::ui {

class ProgressDialog : public QDialog {
    Q_OBJECT
public:
    explicit ProgressDialog(OperationTask* task, QWidget* parent = nullptr);

    bool wasMinimizedToBackground() const { return backgrounded_; }

signals:
    void minimizedToBackground();

public slots:
    void onProgress(const catorar::ProgressSnapshot& snap);
    void onPausedChanged(bool paused);
    void onFinished(const catorar::Error& err);

private:
    OperationTask* task_ = nullptr;
    bool paused_ = false;
    bool backgrounded_ = false;
    bool done_ = false;

    QLabel* titleLabel_ = nullptr;
    QLabel* currentFileLabel_ = nullptr;
    QProgressBar* fileBar_ = nullptr;
    QProgressBar* overallBar_ = nullptr;
    QLabel* statsLeft_ = nullptr;
    QLabel* statsRight_ = nullptr;
    QLabel* statusLabel_ = nullptr;

    QPushButton* pauseBtn_ = nullptr;
    QPushButton* bgBtn_ = nullptr;
    QPushButton* cancelBtn_ = nullptr;
};

} // namespace catorar::ui
