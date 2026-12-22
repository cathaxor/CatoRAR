#pragma once

#include "preview/SafePreviewEngine.h"

#include <QLabel>
#include <QComboBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStackedWidget>
#include <QWidget>

namespace catorar::ui {

class PreviewPanel : public QWidget {
    Q_OBJECT
public:
    explicit PreviewPanel(QWidget* parent = nullptr);

    void clearPreview();
    void showPreview(const PreviewPayload& payload, bool allowExternalOpen);
    void showMessage(const QString& title, const QString& msg);

signals:
    void openExternalRequested();

private:
    QLabel* headerLabel_ = nullptr;
    QLabel* metaLabel_ = nullptr;
    QPushButton* openExtBtn_ = nullptr;
    QLabel* emptyLabel_ = nullptr;
    QStackedWidget* body_ = nullptr;
    QWidget* details_ = nullptr;
    QComboBox* viewChooser_ = nullptr;
    QStackedWidget* views_ = nullptr;
    QPlainTextEdit* textView_ = nullptr;
    QLabel* imageView_ = nullptr;
    QPlainTextEdit* hexView_ = nullptr;
    QPlainTextEdit* hashView_ = nullptr;
};

} // namespace catorar::ui
