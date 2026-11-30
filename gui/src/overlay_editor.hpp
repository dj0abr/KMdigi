// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDialog>
#include <QImage>
#include <QPointF>

#include <array>

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLineEdit;
class QSpinBox;

namespace kmdigi {

struct OverlayLayer {
    QPointF position;
    int size;
    int font = 0;
    bool bold = true;
};

struct TextOverlay {
    static constexpr int firstFreeText = 2;
    static constexpr int freeTextCount = 5;
    std::array<QString, firstFreeText + freeTextCount> texts{};
    std::array<OverlayLayer, 3> layers{{
        {{12. / 320, 12. / 256}, 28},
        {{12. / 320, 80. / 256}, 24},
        {{12. / 320, 218. / 256}, 24}
    }};
    int selected = 0;
};

QImage renderTextOverlay(QImage image, const TextOverlay& overlay);

class OverlayPreview;

class OverlayEditor final : public QDialog {
    Q_OBJECT

public:
    OverlayEditor(QImage image, TextOverlay overlay, QWidget* parent);
    const TextOverlay& overlay() const { return overlay_; }

protected:
    void closeEvent(QCloseEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void selectField(int index);
    void updateFreeTextTitle();
    void selectLayer(int index);

    TextOverlay overlay_;
    OverlayPreview* preview_;
    std::array<QLineEdit*, TextOverlay::firstFreeText + TextOverlay::freeTextCount> fields_{};
    QGroupBox* freeTextsGroup_;
    QComboBox* layer_;
    QComboBox* font_;
    QSpinBox* size_;
    QCheckBox* bold_;
};

} // namespace kmdigi
