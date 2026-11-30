#pragma once

#include "language.hpp"
#include "overlay_editor.hpp"

#include <QFrame>
#include <QFutureWatcher>
#include <QImage>
#include <QString>

#include <functional>
#include <memory>

class QComboBox;
class QLabel;
class QSettings;
class QTemporaryDir;

namespace kmdigi {

class ImageView final : public QFrame {
public:
    ImageView();
    void setPlaceholder(QString placeholder);
    void setImage(QImage image);

    std::function<void(const QString&)> dropped;

protected:
    void paintEvent(QPaintEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    QString placeholder_;
    QImage image_;
};

struct ImagePreview {
    QImage image;
    UiText error;
};

ImagePreview readImagePreview(const QString& path, QSize cropTo = {});

class TxImage final : public QObject {
    Q_OBJECT

public:
    TxImage(ImageView& view, QLabel& info, QComboBox& overlayChoice, QSize transmitSize,
            Qt::AspectRatioMode fit, QObject* parent);

    bool ready() const { return !source_.isEmpty() && loading_.isEmpty(); }
    QString file() const;
    const QString& sourceFile() const { return source_; }
    std::shared_ptr<const QTemporaryDir> overlayDirectory() const { return overlayDirectory_; }
    void load(const QString& path);
    void bindOverlaySettings(QSettings& settings);
    void refreshOverlay();
    void editOverlay(QWidget* parent);
    void setTransmitting(bool transmitting);

signals:
    void changed();

private:
    void startPreview();
    void finishPreview();
    void showImage(const QImage& image);
    void updateImageInfo();
    const QImage& overlayCanvas();
    bool applyOverlay(const TextOverlay& overlay, int choice);
    void chooseOverlay(int choice);
    void showOverlayChoice(const TextOverlay& overlay);

    ImageView& view_;
    QLabel& info_;
    QComboBox& overlayChoice_;
    QSettings* overlaySettings_ = nullptr;
    QSize transmitSize_;
    Qt::AspectRatioMode fit_;
    QFutureWatcher<ImagePreview> preview_;
    QString source_;
    QString loading_;
    QString pending_;
    UiText previewError_;
    QImage base_;
    QImage canvas_;
    QImage rendered_;
    int appliedChoice_ = 0;
    bool transmitting_ = false;
    std::shared_ptr<const QTemporaryDir> overlayDirectory_;
};

} // namespace kmdigi
