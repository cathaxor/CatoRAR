#include "ui/dialogs/ProgressDialog.h"
#include "ui/models/ArchiveListModel.h"
#include "ui/themes/ThemeManager.h"

#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QStyle>
#include <QVBoxLayout>
#include <cmath>

namespace catorar::ui {

namespace {
QString fmtDuration(double sec) {
    if (sec < 0.0 || !std::isfinite(sec)) return "--:--";
    const int s = static_cast<int>(sec);
    const int h = s / 3600;
    const int m = (s % 3600) / 60;
    const int r = s % 60;
    if (h > 0) return QString("%1:%2:%3").arg(h).arg(m, 2, 10, QChar('0')).arg(r, 2, 10, QChar('0'));
    return QString("%1:%2").arg(m, 2, 10, QChar('0')).arg(r, 2, 10, QChar('0'));
}
} // namespace

ProgressDialog::ProgressDialog(OperationTask* task, QWidget* parent)
    : QDialog(parent), task_(task) {
    setWindowTitle(task->title() + " — CatoRAR");
    setMinimumWidth(440);
    setModal(false);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(24, 20, 24, 20);
    root->setSpacing(12);

    titleLabel_ = new QLabel(task->title(), this);
    titleLabel_->setTextFormat(Qt::PlainText);
    titleLabel_->setWordWrap(true);
    titleLabel_->setProperty("typeRole", "dialogTitle");
    root->addWidget(titleLabel_);

    currentFileLabel_ = new QLabel("Preparing...", this);
    currentFileLabel_->setTextFormat(Qt::PlainText);
    currentFileLabel_->setWordWrap(true);
    currentFileLabel_->setProperty("secondary", true);
    root->addWidget(currentFileLabel_);

    fileBar_ = new QProgressBar(this);
    fileBar_->setRange(0, 100);
    fileBar_->setFormat("%p%");
    root->addWidget(new QLabel(tr("Current file"), this));
    root->addWidget(fileBar_);

    overallBar_ = new QProgressBar(this);
    overallBar_->setRange(0, 100);
    overallBar_->setFormat("%p%");
    root->addWidget(new QLabel(tr("Overall progress"), this));
    root->addWidget(overallBar_);

    auto* statsCard = new QFrame(this);
    statsCard->setObjectName("DashCard");
    auto* grid = new QGridLayout(statsCard);
    grid->setContentsMargins(14, 12, 14, 12);
    statsLeft_ = new QLabel("Processed: 0 B\nFiles: 0\nSpeed: 0 B/s\nThreads: 1", statsCard);
    statsRight_ = new QLabel("Elapsed: 00:00\nRemaining: --:--\nRatio: --", statsCard);
    statsLeft_->setProperty("secondary", true);
    statsRight_->setProperty("secondary", true);
    grid->addWidget(statsLeft_, 0, 0);
    grid->addWidget(statsRight_, 0, 1);
    root->addWidget(statsCard);

    statusLabel_ = new QLabel("Running...", this);
    statusLabel_->setTextFormat(Qt::PlainText);
    statusLabel_->setWordWrap(true);
    root->addWidget(statusLabel_);

    auto* btnRow = new QHBoxLayout();
    pauseBtn_ = new QPushButton("Pause", this);
    pauseBtn_->setEnabled(task->supportsPause());
    bgBtn_ = new QPushButton("Background", this);
    cancelBtn_ = new QPushButton("Cancel", this);
    cancelBtn_->setProperty("danger", true);

    btnRow->addWidget(pauseBtn_);
    btnRow->addWidget(bgBtn_);
    btnRow->addStretch(1);
    btnRow->addWidget(cancelBtn_);
    root->addLayout(btnRow);

    connect(pauseBtn_, &QPushButton::clicked, this, [this] {
        if (!paused_) task_->requestPause();
        else task_->requestResume();
    });
    connect(bgBtn_, &QPushButton::clicked, this, [this] {
        backgrounded_ = true;
        hide();
        emit minimizedToBackground();
    });
    connect(cancelBtn_, &QPushButton::clicked, this, [this] {
        if (done_) {
            accept();
        } else {
            cancelBtn_->setEnabled(false);
            statusLabel_->setText("Cancelling safely...");
            task_->requestCancel();
        }
    });

    connect(task_, &OperationTask::progressUpdated, this, &ProgressDialog::onProgress);
    connect(task_, &OperationTask::pausedChanged, this, &ProgressDialog::onPausedChanged);
    connect(task_, &OperationTask::finished, this, &ProgressDialog::onFinished);
}

void ProgressDialog::onProgress(const ProgressSnapshot& s) {
    currentFileLabel_->setText(QString::fromStdString(s.currentItem));
    pauseBtn_->setEnabled(s.supportsPause && !done_);

    if (s.currentFileBytesTotal > 0) {
        fileBar_->setRange(0, 100);
        ThemeManager::animateProgressBar(
            fileBar_, static_cast<int>(std::min<uint64_t>(100, (s.currentFileBytesDone * 100) / s.currentFileBytesTotal)));
    }
    if (s.totalBytesExpected > 0) {
        overallBar_->setRange(0, 100);
        ThemeManager::animateProgressBar(
            overallBar_, static_cast<int>(std::min<uint64_t>(100, (s.totalBytesDone * 100) / s.totalBytesExpected)));
    } else {
        overallBar_->setRange(0, 0);
    }

    const uint64_t remFiles = s.totalFiles > s.filesProcessed ? (s.totalFiles - s.filesProcessed) : 0;
    statsLeft_->setText(
        QString("Processed: %1 / %2\nFiles: %3 done (%4 remaining)\nSpeed: %5/s (avg %6/s)\nCPU Threads: %7")
            .arg(ArchiveListModel::formatSize(s.totalBytesDone),
                 ArchiveListModel::formatSize(s.totalBytesExpected))
            .arg(s.filesProcessed)
            .arg(remFiles)
            .arg(ArchiveListModel::formatSize(static_cast<uint64_t>(std::max(0.0, s.currentSpeedBytesPerSec))),
                 ArchiveListModel::formatSize(static_cast<uint64_t>(std::max(0.0, s.averageSpeedBytesPerSec))))
            .arg(s.activeThreads));

    statsRight_->setText(
        QString("Elapsed: %1\nRemaining (ETA): %2\nCompression Ratio: %3")
            .arg(fmtDuration(s.elapsedSeconds),
                 fmtDuration(s.estimatedRemainingSeconds),
                 s.compressionRatio > 0.0 ? QString("%1%").arg(QString::number(s.compressionRatio, 'f', 1)) : "--"));

    statusLabel_->setText(QString::fromStdString(s.statusText));
}

void ProgressDialog::onPausedChanged(bool paused) {
    paused_ = paused;
    pauseBtn_->setText(paused ? "Resume" : "Pause");
    statusLabel_->setText(paused ? "Paused" : "Resumed");
}

void ProgressDialog::onFinished(const Error& err) {
    done_ = true;
    pauseBtn_->setEnabled(false);
    bgBtn_->setEnabled(false);
    cancelBtn_->setEnabled(true);
    cancelBtn_->setProperty("danger", false);
    cancelBtn_->style()->unpolish(cancelBtn_);
    cancelBtn_->style()->polish(cancelBtn_);
    cancelBtn_->setText("Close");

    if (err.ok()) {
        overallBar_->setRange(0, 100);
        overallBar_->setValue(100);
        fileBar_->setValue(100);
        statusLabel_->setText("Completed successfully.");
        statusLabel_->setProperty("badge", "success");
        if (!backgrounded_) accept();
    } else {
        statusLabel_->setText(QString::fromStdString("Error: " + err.message + (err.detail.empty() ? "" : (" (" + err.detail + ")"))));
        statusLabel_->setProperty("badge", "error");
        show();
    }
    statusLabel_->style()->unpolish(statusLabel_);
    statusLabel_->style()->polish(statusLabel_);
}

} // namespace catorar::ui
