// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from the hs-stv overlay editor.
#include "overlay_editor.hpp"
#include "language.hpp"

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <utility>

namespace kmdigi {
namespace {

struct OverlayGeometry {
    QPainterPath path;
    QRectF bounds;
};

std::array<OverlayGeometry, 3> overlayGeometry(const TextOverlay& overlay, QSize target)
{
    std::array<OverlayGeometry, 3> result{};
    const double scale = std::min(target.width() / 320., target.height() / 256.);
    const double margin = 1 + 1.5 * scale;
    for (std::size_t i = 0; i < overlay.layers.size(); ++i) {
        const auto& layer = overlay.layers[i];
        const auto textIndex = i < TextOverlay::firstFreeText ? i
            : TextOverlay::firstFreeText + overlay.selected;
        const auto text = overlay.texts[textIndex].trimmed();
        if (text.isEmpty()) {
            continue;
        }
        QFont font;
        if (layer.font == 2) {
            font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        } else {
            font.setFamily(layer.font == 1 ? QStringLiteral("serif") : QStringLiteral("sans-serif"));
            font.setStyleHint(layer.font == 1 ? QFont::Serif : QFont::SansSerif);
        }
        font.setBold(layer.bold);
        font.setPixelSize(std::max(1, qRound(layer.size * scale)));
        QPainterPath path;
        path.addText(0, 0, font, text);
        const auto glyph = path.boundingRect();
        if (glyph.isEmpty()) {
            continue;
        }

        const double horizontal = std::clamp((target.width() - 2 * margin) / glyph.width(), 0., 1.);
        const double vertical = std::clamp((target.height() - 2 * margin) / glyph.height(), 0., 1.);
        const QSizeF size(glyph.width() * horizontal + 2 * margin,
                          glyph.height() * vertical + 2 * margin);
        const double x = std::clamp(layer.position.x() * target.width(),
                                    0., std::max(0., target.width() - size.width()));
        const double y = std::clamp(layer.position.y() * target.height(),
                                    0., std::max(0., target.height() - size.height()));
        QTransform transform;
        transform.translate(x + margin, y + margin);
        transform.scale(horizontal, vertical);
        transform.translate(-glyph.left(), -glyph.top());
        result[i] = {transform.map(path), QRectF(QPointF(x, y), size)};
    }
    return result;
}

void paintOverlay(QPainter& painter, QSize size, const std::array<OverlayGeometry, 3>& geometry)
{
    painter.setRenderHint(QPainter::Antialiasing);
    const double scale = std::min(size.width() / 320., size.height() / 256.);
    const QPen outline(Qt::black, 3 * scale, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    for (const auto& item : geometry) {
        painter.strokePath(item.path, outline);
        painter.fillPath(item.path, Qt::white);
    }
}

QPointF mousePosition(const QMouseEvent* event)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return event->position();
#else
    return event->localPos();
#endif
}

} // namespace

QImage renderTextOverlay(QImage image, const TextOverlay& overlay)
{
    const auto geometry = overlayGeometry(overlay, image.size());
    if (std::none_of(geometry.begin(), geometry.end(), [](const auto& item) {
        return !item.path.isEmpty();
    })) {
        return {};
    }
    QPainter painter(&image);
    paintOverlay(painter, image.size(), geometry);
    painter.end();
    return image;
}

class OverlayPreview final : public QWidget {
public:
    OverlayPreview(QImage image, TextOverlay& overlay, QWidget* parent)
        : QWidget(parent), image_(std::move(image)), overlay_(overlay)
    {
        setObjectName(QStringLiteral("overlayPreview"));
        setMinimumSize(220, 160);
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
    }

    void selectLayer(int index)
    {
        layer_ = index;
        update();
    }

    std::function<void(int)> layerSelected;

protected:
    void paintEvent(QPaintEvent*) override
    {
        const auto area = imageRect();
        QPainter painter(this);
        painter.fillRect(rect(), palette().brush(QPalette::Base));
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(area, image_);

        const auto geometry = overlayGeometry(overlay_, image_.size());
        painter.translate(area.topLeft());
        painter.scale(area.width() / image_.width(), area.height() / image_.height());
        paintOverlay(painter, image_.size(), geometry);
        if (!geometry[layer_].bounds.isEmpty()) {
            painter.setPen(QPen(QColor(QStringLiteral("#ffd56a")), 0, Qt::DashLine));
            painter.drawRect(geometry[layer_].bounds);
        }
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton) {
            const auto point = imagePoint(mousePosition(event));
            const auto geometry = overlayGeometry(overlay_, image_.size());
            for (int i = int(geometry.size()) - 1; i >= 0; --i) {
                if (geometry[i].bounds.contains(point)) {
                    layerSelected(i);
                    dragging_ = true;
                    dragOffset_ = point - geometry[i].bounds.topLeft();
                    setCursor(Qt::ClosedHandCursor);
                    event->accept();
                    return;
                }
            }
        }
        QWidget::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        const auto point = imagePoint(mousePosition(event));
        if (dragging_) {
            moveLayer(point - dragOffset_);
            return;
        }
        const auto geometry = overlayGeometry(overlay_, image_.size());
        const auto hit = std::any_of(geometry.begin(), geometry.end(), [point](const auto& item) {
            return item.bounds.contains(point);
        });
        setCursor(hit ? Qt::OpenHandCursor : Qt::ArrowCursor);
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton && dragging_) {
            moveLayer(imagePoint(mousePosition(event)) - dragOffset_);
            dragging_ = false;
            unsetCursor();
            event->accept();
            return;
        }
        QWidget::mouseReleaseEvent(event);
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        QPointF delta;
        switch (event->key()) {
        case Qt::Key_Left: delta.setX(-1); break;
        case Qt::Key_Right: delta.setX(1); break;
        case Qt::Key_Up: delta.setY(-1); break;
        case Qt::Key_Down: delta.setY(1); break;
        default: QWidget::keyPressEvent(event); return;
        }
        if (event->modifiers() & Qt::ShiftModifier) {
            delta *= 5;
        }
        moveLayer(overlayGeometry(overlay_, image_.size())[layer_].bounds.topLeft() + delta);
        event->accept();
    }

private:
    QRectF imageRect() const
    {
        const auto available = QRectF(rect()).adjusted(6, 6, -6, -6);
        const auto size = QSizeF(image_.size()).scaled(available.size(), Qt::KeepAspectRatio);
        return {available.center() - QPointF(size.width() / 2, size.height() / 2), size};
    }

    QPointF imagePoint(QPointF point) const
    {
        const auto area = imageRect();
        return {(point.x() - area.left()) * image_.width() / area.width(),
                (point.y() - area.top()) * image_.height() / area.height()};
    }

    void moveLayer(QPointF point)
    {
        const auto box = overlayGeometry(overlay_, image_.size())[layer_].bounds;
        if (box.isEmpty()) {
            return;
        }
        overlay_.layers[layer_].position = {
            std::clamp(point.x(), 0., std::max(0., image_.width() - box.width())) / image_.width(),
            std::clamp(point.y(), 0., std::max(0., image_.height() - box.height())) / image_.height()
        };
        update();
    }

    QImage image_;
    TextOverlay& overlay_;
    int layer_ = 0;
    bool dragging_ = false;
    QPointF dragOffset_;
};

OverlayEditor::OverlayEditor(QImage image, TextOverlay overlay, QWidget* parent)
    : QDialog(parent), overlay_(std::move(overlay)), preview_(new OverlayPreview(std::move(image), overlay_, this)),
      freeTextsGroup_(new QGroupBox), layer_(new QComboBox), font_(new QComboBox),
      size_(new QSpinBox), bold_(new QCheckBox)
{
    setObjectName(QStringLiteral("textOverlayEditor"));
    resize(760, 450);

    auto* layout = new QVBoxLayout(this);
    auto* content = new QHBoxLayout;
    auto* picture = new QVBoxLayout;
    picture->addWidget(preview_, 1);
    auto* help = new QLabel;
    help->setWordWrap(true);
    picture->addWidget(help);
    content->addLayout(picture, 1);

    auto* form = new QFormLayout;
    auto* freeTexts = new QFormLayout(freeTextsGroup_);
    std::array<QLabel*, TextOverlay::firstFreeText> callsignLabels{};
    const QStringList callsignFields{QStringLiteral("overlayOwnCall"), QStringLiteral("overlayOtherCall")};
    for (int i = 0; i < int(fields_.size()); ++i) {
        auto* field = new QLineEdit;
        fields_[i] = field;
        const bool isFreeText = i >= TextOverlay::firstFreeText;
        const int slot = i - TextOverlay::firstFreeText + 1;
        field->setObjectName(isFreeText ? QStringLiteral("overlayFreeText%1").arg(slot) : callsignFields[i]);
        field->setMaxLength(isFreeText ? 100 : 24);
        field->setText(overlay_.texts[i]);
        field->installEventFilter(this);
        if (isFreeText) {
            freeTexts->addRow(QString::number(slot), field);
        } else {
            callsignLabels[i] = new QLabel;
            callsignLabels[i]->setBuddy(field);
            form->addRow(callsignLabels[i], field);
        }
        connect(field, &QLineEdit::textChanged, this, [this, i](const QString& text) {
            overlay_.texts[i] = text;
            selectField(i);
        });
    }
    form->addRow(freeTextsGroup_);

    layer_->setObjectName(QStringLiteral("overlayLayer"));
    font_->setObjectName(QStringLiteral("overlayFont"));
    size_->setObjectName(QStringLiteral("overlaySize"));
    bold_->setObjectName(QStringLiteral("overlayBold"));
    for (int i = 0; i < int(overlay_.layers.size()); ++i) {
        layer_->addItem(QString{});
        font_->addItem(QString{});
    }
    size_->setRange(10, 48);
    auto* layerLabel = new QLabel;
    auto* fontLabel = new QLabel;
    auto* sizeLabel = new QLabel;
    layerLabel->setBuddy(layer_);
    fontLabel->setBuddy(font_);
    sizeLabel->setBuddy(size_);
    form->addRow(layerLabel, layer_);
    form->addRow(fontLabel, font_);
    form->addRow(sizeLabel, size_);
    form->addRow(QString{}, bold_);
    content->addLayout(form);
    layout->addLayout(content, 1);

    connect(layer_, qOverload<int>(&QComboBox::currentIndexChanged), this, &OverlayEditor::selectLayer);
    const auto styleChanged = [this] {
        auto& item = overlay_.layers[layer_->currentIndex()];
        item.font = font_->currentIndex();
        item.size = size_->value();
        item.bold = bold_->isChecked();
        preview_->update();
    };
    connect(font_, qOverload<int>(&QComboBox::currentIndexChanged), this, styleChanged);
    connect(size_, qOverload<int>(&QSpinBox::valueChanged), this, styleChanged);
    connect(bold_, &QCheckBox::toggled, this, styleChanged);
    preview_->layerSelected = [this](int index) { selectLayer(index); };

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto* apply = buttons->addButton(QString{}, QDialogButtonBox::AcceptRole);
    apply->setObjectName(QStringLiteral("overlayApply"));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
    retranslateOnLanguageChange(this, [this, help, callsignLabels, layerLabel, fontLabel, sizeLabel, apply] {
        setWindowTitle(tr("Textoverlay für das Sendebild"));
        help->setText(tr("Text ziehen oder mit den Pfeiltasten verschieben. "
                         "Mit Umschalt sind es fünf Pixel pro Schritt."));
        const QStringList names{tr("Eigenes Rufzeichen"), tr("Gegenstation"), tr("Freitext")};
        for (int i = 0; i < int(callsignLabels.size()); ++i) {
            callsignLabels[i]->setText(names[i]);
        }
        const QStringList fonts{tr("Serifenlos"), tr("Serifen"), tr("Festbreite")};
        for (int i = 0; i < names.size(); ++i) {
            layer_->setItemText(i, names[i]);
            font_->setItemText(i, fonts[i]);
        }
        layerLabel->setText(tr("Text formatieren"));
        fontLabel->setText(tr("Schrift"));
        sizeLabel->setText(tr("Größe"));
        size_->setSuffix(tr(" px"));
        size_->setToolTip(tr("Schriftgröße für 320 × 256 Pixel. Andere Bildgrößen skalieren proportional."));
        bold_->setText(tr("Fett"));
        apply->setText(tr("Übernehmen"));
        updateFreeTextTitle();
    });
    selectField(0);
    fields_[0]->setFocus();
}

void OverlayEditor::closeEvent(QCloseEvent* event)
{
    accept();
    event->accept();
}

bool OverlayEditor::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::FocusIn) {
        const auto field = std::find(fields_.begin(), fields_.end(), watched);
        if (field != fields_.end()) {
            selectField(int(field - fields_.begin()));
        }
    }
    return QDialog::eventFilter(watched, event);
}

void OverlayEditor::selectField(int index)
{
    if (index >= TextOverlay::firstFreeText) {
        overlay_.selected = index - TextOverlay::firstFreeText;
    }
    updateFreeTextTitle();
    selectLayer(std::min(index, TextOverlay::firstFreeText));
}

void OverlayEditor::updateFreeTextTitle()
{
    freeTextsGroup_->setTitle(tr("Freitexte · Auswahl %1").arg(overlay_.selected + 1));
}

void OverlayEditor::selectLayer(int index)
{
    const QSignalBlocker layerBlock(layer_), fontBlock(font_), sizeBlock(size_), boldBlock(bold_);
    const auto& item = overlay_.layers[index];
    layer_->setCurrentIndex(index);
    font_->setCurrentIndex(item.font);
    size_->setValue(item.size);
    bold_->setChecked(item.bold);
    preview_->selectLayer(index);
}

} // namespace kmdigi
