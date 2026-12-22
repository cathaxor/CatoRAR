#pragma once

#include "core/Types.h"
#include "platform/windows/WindowsPlatform.h"

#include <QMetaType>
#include <QObject>
#include <QThread>
#include <functional>
#include <memory>

Q_DECLARE_METATYPE(catorar::ProgressSnapshot)
Q_DECLARE_METATYPE(catorar::Error)

namespace catorar::ui {

class OperationTask : public QObject {
    Q_OBJECT
public:
    using WorkFn = std::function<Error(OperationControl&, ProgressCallback)>;

    explicit OperationTask(QString title, WorkFn fn, bool supportsPause = true, QObject* parent = nullptr)
        : QObject(parent), title_(std::move(title)), fn_(std::move(fn)), supportsPause_(supportsPause) {}

    QString title() const { return title_; }
    bool supportsPause() const { return supportsPause_; }
    OperationControl& control() { return control_; }

    void startAsync() {
        auto* thread = new QThread();
        moveToThread(thread);
        connect(thread, &QThread::started, this, &OperationTask::runWork);
        connect(this, &OperationTask::finished, thread, &QThread::quit);
        connect(thread, &QThread::finished, thread, &QObject::deleteLater);
        thread->start();
    }

public slots:
    void requestPause() {
        if (supportsPause_) {
            control_.pause();
            emit pausedChanged(true);
        }
    }
    void requestResume() {
        control_.resume();
        emit pausedChanged(false);
    }
    void requestCancel() {
        control_.requestCancel();
    }

signals:
    void progressUpdated(const catorar::ProgressSnapshot& snap);
    void pausedChanged(bool paused);
    void finished(const catorar::Error& error);

private slots:
    void runWork() {
        PowerExecutionGuard guard;
        auto lastEmit = std::chrono::steady_clock::now() - std::chrono::milliseconds(200);
        Error err = fn_(control_, [this, &lastEmit](const ProgressSnapshot& snap) {
            const auto now = std::chrono::steady_clock::now();
            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastEmit).count() >= 50 ||
                (snap.totalBytesExpected > 0 && snap.totalBytesDone >= snap.totalBytesExpected)) {
                lastEmit = now;
                emit progressUpdated(snap);
            }
        });
        emit finished(err);
    }

private:
    QString title_;
    WorkFn fn_;
    bool supportsPause_ = true;
    OperationControl control_;
};

} // namespace catorar::ui
