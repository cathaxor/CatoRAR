#include "ui/widgets/PreviewPanel.h"
#include "ui/models/ArchiveListModel.h"
#include "ui/themes/ThemeManager.h"

#include <QHBoxLayout>
#include <QPixmap>
#include <QScrollArea>
#include <QVBoxLayout>

namespace catorar::ui {

PreviewPanel::PreviewPanel(QWidget* parent) : QWidget(parent) {
    setObjectName("PreviewCard");
    setAttribute(Qt::WA_StyledBackground);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(6);
    ThemeManager::addDialogHeading(layout, tr("Preview"));

    body_ = new QStackedWidget(this);
    emptyLabel_ = new QLabel(tr("Select a file to preview it."), body_);
    emptyLabel_->setTextFormat(Qt::PlainText);
    emptyLabel_->setProperty("secondary", true);
    emptyLabel_->setWordWrap(true);
    emptyLabel_->setAlignment(Qt::AlignCenter);
    emptyLabel_->setMargin(12);
    body_->addWidget(emptyLabel_);

    details_ = new QWidget(body_);
    auto* detailsLayout = new QVBoxLayout(details_);
    detailsLayout->setContentsMargins(0, 0, 0, 0);
    detailsLayout->setSpacing(8);
    headerLabel_ = new QLabel(details_);
    headerLabel_->setTextFormat(Qt::PlainText);
    headerLabel_->setWordWrap(true);
    headerLabel_->setProperty("typeRole", "section");
    headerLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    detailsLayout->addWidget(headerLabel_);
    metaLabel_ = new QLabel(details_);
    metaLabel_->setTextFormat(Qt::PlainText);
    metaLabel_->setProperty("secondary", true);
    metaLabel_->setWordWrap(true);
    detailsLayout->addWidget(metaLabel_);

    viewChooser_ = new QComboBox(details_);
    viewChooser_->setAccessibleName(tr("Preview view"));
    viewChooser_->addItems({tr("Content"), tr("Image"), tr("Hex"), tr("Hashes & metadata")});
    detailsLayout->addWidget(viewChooser_);
    views_ = new QStackedWidget(details_);

    textView_ = new QPlainTextEdit(views_);
    textView_->setReadOnly(true);
    textView_->setProperty("codeView", true);
    ThemeManager::enableSmoothScrolling(textView_);
    views_->addWidget(textView_);

    auto* imgScroll = new QScrollArea(views_);
    imgScroll->setWidgetResizable(true);
    ThemeManager::enableSmoothScrolling(imgScroll);
    imageView_ = new QLabel(tr("No image loaded"), imgScroll);
    imageView_->setAlignment(Qt::AlignCenter);
    imgScroll->setWidget(imageView_);
    views_->addWidget(imgScroll);

    hexView_ = new QPlainTextEdit(views_);
    hexView_->setReadOnly(true);
    hexView_->setProperty("codeView", true);
    hexView_->setLineWrapMode(QPlainTextEdit::NoWrap);
    ThemeManager::enableSmoothScrolling(hexView_);
    views_->addWidget(hexView_);

    hashView_ = new QPlainTextEdit(views_);
    hashView_->setReadOnly(true);
    hashView_->setProperty("codeView", true);
    ThemeManager::enableSmoothScrolling(hashView_);
    views_->addWidget(hashView_);
    detailsLayout->addWidget(views_, 1);

    openExtBtn_ = new QPushButton(tr("Open Externally"), details_);
    detailsLayout->addWidget(openExtBtn_);
    connect(openExtBtn_, &QPushButton::clicked, this, &PreviewPanel::openExternalRequested);
    connect(viewChooser_, &QComboBox::currentIndexChanged, views_, &QStackedWidget::setCurrentIndex);
    connect(views_, &QStackedWidget::currentChanged, this, [this] {
        ThemeManager::reveal(views_->currentWidget());
    });

    body_->addWidget(details_);
    layout->addWidget(body_, 1);
    clearPreview();
}

void PreviewPanel::clearPreview() {
    body_->setCurrentWidget(emptyLabel_);
    emptyLabel_->setText(tr("Select a file to preview it."));
    openExtBtn_->setVisible(false);
    textView_->clear();
    imageView_->setText(tr("No image loaded"));
    hexView_->clear();
    hashView_->clear();
}

void PreviewPanel::showMessage(const QString& title, const QString& msg) {
    clearPreview();
    emptyLabel_->setText(title + "\n\n" + msg);
}

void PreviewPanel::showPreview(const PreviewPayload& p, bool allowExternalOpen) {
    headerLabel_->setText(QString::fromStdString(p.filename));
    headerLabel_->setToolTip(QString("<qt>%1</qt>").arg(headerLabel_->text().toHtmlEscaped()));
    metaLabel_->setText(QString("%1  •  %2%3")
                            .arg(ArchiveListModel::formatSize(p.totalSize),
                                 QString::fromStdString(p.mimeHint),
                                 p.truncated ? " (truncated preview)" : ""));
    openExtBtn_->setVisible(allowExternalOpen);
    imageView_->setText(tr("No image loaded"));

    hexView_->setPlainText(QString::fromStdString(p.hexDump));
    hashView_->setPlainText(
        QString("Filename: %1\nTotal Size: %2 bytes\nSampled Bytes: %3\nMIME Hint: %4\n\nCRC32:  %5\nSHA256: %6")
            .arg(QString::fromStdString(p.filename))
            .arg(p.totalSize)
            .arg(p.hashes.bytesProcessed)
            .arg(QString::fromStdString(p.mimeHint))
            .arg(QString::fromStdString(p.hashes.crc32Hex))
            .arg(QString::fromStdString(p.hashes.sha256Hex)));

    QPixmap image;
    if (p.kind == PreviewKind::Image) {
        image.loadFromData(p.rawImageBytes.data(), static_cast<uint>(p.rawImageBytes.size()));
    }

    if (!image.isNull()) {
        imageView_->setPixmap(image.scaled(420, 420, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        viewChooser_->setCurrentIndex(1);
        textView_->setPlainText(tr("Image file. Choose Image or Hex to inspect it."));
    } else if (p.kind == PreviewKind::BinaryHex || p.kind == PreviewKind::Image) {
        textView_->setPlainText(tr("Choose Hex to inspect the file bytes."));
        viewChooser_->setCurrentIndex(2);
    } else {
        textView_->setPlainText(QString::fromStdString(p.textContent));
        viewChooser_->setCurrentIndex(0);
    }
    if (body_->currentWidget() != details_) {
        body_->setCurrentWidget(details_);
        ThemeManager::reveal(details_);
    }
}

} // namespace catorar::ui
