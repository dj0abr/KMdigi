#include "image_view.hpp"
#include "settings.hpp"

#include <QComboBox>
#include <QCoreApplication>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QImageWriter>
#include <QLabel>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QSignalBlocker>
#include <QTemporaryDir>
#include <QUrl>
#include <QtConcurrentRun>

#include <utility>

namespace kmdigi {
namespace {

const auto overlayFilename = QStringLiteral("KMdigi-Textoverlay.png");

} // namespace

ImageView::ImageView()
{
    setObjectName(QStringLiteral("imageView"));
    setMinimumSize(160, 120);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void ImageView::setPlaceholder(QString placeholder)
{
    placeholder_ = std::move(placeholder);
    update();
}

void ImageView::setImage(QImage image)
{
    image_ = std::move(image);
    update();
}

void ImageView::paintEvent(QPaintEvent* event)
{
    QFrame::paintEvent(event);
    QPainter painter(this);
    const auto area = contentsRect().adjusted(5, 5, -5, -5);
    if (image_.isNull()) {
        painter.setPen(palette().color(QPalette::PlaceholderText));
        painter.drawText(area, Qt::AlignCenter | Qt::TextWordWrap, placeholder_);
    } else {
        const auto size = image_.size().scaled(area.size(), Qt::KeepAspectRatio)
                              .expandedTo(QSize(1, 1));
        QRect target(QPoint(), size);
        target.moveCenter(area.center());
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(target, image_);
    }
}

void ImageView::dragEnterEvent(QDragEnterEvent* event)
{
    const auto urls = event->mimeData()->urls();
    if (dropped && urls.size() == 1 && urls.front().isLocalFile()) {
        event->acceptProposedAction();
    }
}

void ImageView::dropEvent(QDropEvent* event)
{
    const auto urls = event->mimeData()->urls();
    if (dropped && urls.size() == 1 && urls.front().isLocalFile()) {
        dropped(urls.front().toLocalFile());
        event->acceptProposedAction();
    }
}

ImagePreview readImagePreview(const QString& path, QSize cropTo)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {{}, [detail = file.errorString()] { return detail; }};
    }
    constexpr qint64 maxFileBytes = 64 * 1024 * 1024;
    const auto fileSize = file.size();
    if (fileSize <= 0 || fileSize > maxFileBytes) {
        return {{}, [] {
            return QCoreApplication::translate("ImagePreview", "Die Dateigröße muss zwischen 1 Byte und 64 MiB liegen.");
        }};
    }

    QImageReader reader(&file);
    reader.setDecideFormatFromContent(true);
    const auto format = reader.format();
    if (format != "png" && format != "jpeg" && format != "jpg" && format != "bmp") {
        return {{}, [] {
            return QCoreApplication::translate("ImagePreview", "Erwartet wird ein PNG-, JPEG- oder BMP-Bild.");
        }};
    }
    constexpr int maxDimension = 16'384;
    constexpr qint64 maxPixels = 40'000'000;
    const auto size = reader.size();
    if (size.isEmpty() || size.width() > maxDimension || size.height() > maxDimension ||
        qint64(size.width()) * size.height() > maxPixels) {
        return {{}, [] {
            return QCoreApplication::translate("ImagePreview", "Die Bildabmessungen werden nicht unterstützt.");
        }};
    }

    auto image = reader.read();
    if (image.isNull()) {
        return {{}, [detail = reader.errorString()] { return detail; }};
    }
    if (!cropTo.isEmpty()) {
        const auto size = cropTo.scaled(image.size(), Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
        QRect crop(QPoint{}, size);
        crop.moveCenter(image.rect().center());
        image = image.copy(crop);
    }
    return {std::move(image), {}};
}

TxImage::TxImage(ImageView& view, QLabel& info, QComboBox& overlayChoice, QSize transmitSize,
                 Qt::AspectRatioMode fit, QObject* parent)
    : QObject(parent), view_(view), info_(info), overlayChoice_(overlayChoice),
      transmitSize_(transmitSize), fit_(fit)
{
    overlayChoice_.setObjectName(QStringLiteral("overlayTextSlot"));
    overlayChoice_.setSizeAdjustPolicy(QComboBox::AdjustToContents);
    for (int i = 0; i <= TextOverlay::freeTextCount; ++i) {
        overlayChoice_.addItem(QString{});
    }
    overlayChoice_.setEnabled(false);
    retranslateOnLanguageChange(&view_, [this] {
        overlayChoice_.setAccessibleName(tr("Freitext für das Sendebild"));
        overlayChoice_.setItemText(0, tr("Original"));
        for (int i = 1; i <= TextOverlay::freeTextCount; ++i) {
            overlayChoice_.setItemText(i, tr("Freitext %1").arg(i));
        }
        if (overlaySettings_) {
            showOverlayChoice(settings::loadTextOverlay(*overlaySettings_));
        }
        updateImageInfo();
    });
    connect(&overlayChoice_, qOverload<int>(&QComboBox::currentIndexChanged), this, &TxImage::chooseOverlay);
    connect(&preview_, &QFutureWatcher<ImagePreview>::finished, this, &TxImage::finishPreview);
}

QString TxImage::file() const
{
    return overlayDirectory_ ? overlayDirectory_->filePath(overlayFilename) : source_;
}

void TxImage::load(const QString& path)
{
    pending_ = path;
    if (loading_.isEmpty()) {
        startPreview();
    }
    updateImageInfo();
    overlayChoice_.setEnabled(false);
    emit changed();
}

void TxImage::startPreview()
{
    loading_ = std::exchange(pending_, {});
    const auto crop = fit_ == Qt::KeepAspectRatioByExpanding ? transmitSize_ : QSize{};
    preview_.setFuture(QtConcurrent::run([path = loading_, crop] { return readImagePreview(path, crop); }));
}

void TxImage::finishPreview()
{
    if (!pending_.isEmpty()) {
        startPreview();
        return;
    }
    auto result = preview_.result();
    const bool loaded = !result.image.isNull();
    previewError_ = std::move(result.error);
    if (loaded) {
        source_ = loading_;
        base_ = std::move(result.image);
        appliedChoice_ = 0;
        canvas_ = {};
        rendered_ = {};
        overlayDirectory_.reset();
        showImage(base_);
    }
    loading_.clear();
    updateImageInfo();
    if (loaded) {
        refreshOverlay();
    }
    overlayChoice_.setEnabled(overlaySettings_ && ready() && !transmitting_);
    emit changed();
}

void TxImage::showImage(const QImage& image)
{
    view_.setImage(image);
    previewError_ = {};
    updateImageInfo();
}

void TxImage::updateImageInfo()
{
    if (!loading_.isEmpty()) {
        info_.setText(tr("Bild wird vorbereitet …"));
    } else if (previewError_) {
        info_.setText(tr("Bild konnte nicht vorbereitet werden: %1").arg(previewError_()));
    } else if (source_.isEmpty()) {
        info_.setText(tr("PNG, JPEG oder BMP"));
    } else {
        info_.setText(QFileInfo(file()).fileName());
        info_.setToolTip(file());
    }
}

const QImage& TxImage::overlayCanvas()
{
    if (!canvas_.isNull()) {
        return canvas_;
    }
    canvas_ = QImage(transmitSize_, QImage::Format_RGB32);
    canvas_.fill(Qt::white);
    QPainter painter(&canvas_);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    if (fit_ == Qt::KeepAspectRatioByExpanding) {
        painter.drawImage(canvas_.rect(), base_.convertToFormat(QImage::Format_RGB32));
    } else {
        const auto size = QSizeF(base_.size()).scaled(transmitSize_, Qt::KeepAspectRatio)
                                              .toSize().expandedTo(QSize(1, 1));
        const QRect target(QPoint((canvas_.width() - size.width()) / 2,
                                  (canvas_.height() - size.height()) / 2), size);
        painter.drawImage(target, base_);
    }
    painter.end();
    return canvas_;
}

void TxImage::bindOverlaySettings(QSettings& settings)
{
    overlaySettings_ = &settings;
    refreshOverlay();
}

void TxImage::refreshOverlay()
{
    if (!overlaySettings_) {
        return;
    }
    const auto overlay = settings::loadTextOverlay(*overlaySettings_);
    if (appliedChoice_ != 0 && ready()) {
        applyOverlay(overlay, overlay.selected + 1);
    } else {
        showOverlayChoice(overlay);
    }
}

void TxImage::setTransmitting(bool transmitting)
{
    transmitting_ = transmitting;
    overlayChoice_.setEnabled(overlaySettings_ && ready() && !transmitting_);
}

void TxImage::editOverlay(QWidget* parent)
{
    if (!overlaySettings_ || !ready() || transmitting_) {
        return;
    }
    OverlayEditor editor(overlayCanvas(), settings::loadTextOverlay(*overlaySettings_), parent);
    if (editor.exec() == QDialog::Accepted &&
        applyOverlay(editor.overlay(), editor.overlay().selected + 1)) {
        settings::saveTextOverlay(*overlaySettings_, editor.overlay());
    }
}

void TxImage::chooseOverlay(int choice)
{
    if (overlaySettings_ && ready() && !transmitting_ && choice >= 0) {
        auto overlay = settings::loadTextOverlay(*overlaySettings_);
        if (choice > 0) {
            overlay.selected = choice - 1;
        }
        if (applyOverlay(overlay, choice)) {
            if (choice > 0) {
                settings::saveTextOverlay(*overlaySettings_, overlay);
            }
            return;
        }
    }
    const QSignalBlocker blocker(overlayChoice_);
    overlayChoice_.setCurrentIndex(appliedChoice_);
}

void TxImage::showOverlayChoice(const TextOverlay& overlay)
{
    const QSignalBlocker blocker(overlayChoice_);
    overlayChoice_.setItemData(0, tr("Originalbild senden oder einen Freitext für das Textoverlay auswählen"),
                               Qt::ToolTipRole);
    for (int i = 0; i < TextOverlay::freeTextCount; ++i) {
        const auto text = overlay.texts[TextOverlay::firstFreeText + i].trimmed();
        overlayChoice_.setItemData(i + 1,
            tr("Freitext %1 · %2").arg(i + 1).arg(text.isEmpty() ? tr("(leer)") : text),
            Qt::ToolTipRole);
    }
    overlayChoice_.setCurrentIndex(appliedChoice_);
    overlayChoice_.setToolTip(overlayChoice_.currentData(Qt::ToolTipRole).toString());
}

bool TxImage::applyOverlay(const TextOverlay& overlay, int choice)
{
    auto image = choice > 0 ? renderTextOverlay(overlayCanvas(), overlay) : QImage{};
    if (image != rendered_) {
        std::shared_ptr<QTemporaryDir> directory;
        if (!image.isNull()) {
            directory = std::make_shared<QTemporaryDir>(
                QDir::temp().filePath(QStringLiteral("KMdigi-XXXXXX")));
            QImageWriter writer(directory->filePath(overlayFilename), "png");
            const auto saved = directory->isValid() && writer.write(image);
            if (!saved) {
                const auto error = directory->isValid() ? writer.errorString() : directory->errorString();
                QMessageBox::warning(view_.window(), tr("Textoverlay"),
                    tr("Das bearbeitete Sendebild konnte nicht gespeichert werden. %1").arg(error));
                return false;
            }
        }
        overlayDirectory_ = std::move(directory);
        rendered_ = std::move(image);
        showImage(rendered_.isNull() ? base_ : rendered_);
    }
    appliedChoice_ = choice;
    showOverlayChoice(overlay);
    return true;
}

} // namespace kmdigi
