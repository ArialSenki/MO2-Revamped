#include <QAbstractButton>
#include <QApplication>
#include <QAction>
#include <QButtonGroup>
#include <QCheckBox>
#include <QCloseEvent>
#include <QCryptographicHash>
#include <QDir>
#include <QEasingCurve>
#include <QElapsedTimer>
#include <QEnterEvent>
#include <QFile>
#include <QSaveFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QDialog>
#include <QFrame>
#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QTextBlock>
#include <QTextDocument>
#include <QProcess>
#include <QProgressBar>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QScreen>
#include <QSettings>
#include <QShortcut>
#include <QStyle>
#include <QStyleOptionButton>
#include <QTimer>
#include <QToolButton>
#include <QUuid>
#include <QVBoxLayout>
#include <cmath>
#include <functional>
#include <memory>
#include <QDesktopServices>
#include <QStyleHints>
#include <QUrl>
#ifdef Q_OS_WIN
#include <windows.h>
#include <dwmapi.h>
#include <shobjidl.h>
#endif
#include <QVariantAnimation>
#include <QVector>
#include <QWidget>
#include <QtMath>
#include <utility>
#include <vector>

#include "../../fonts/cjkfonts.h"
#include "../../wine/qtstartup.h"
#ifdef Q_OS_WIN
#include "../../wine/winegaps.h"
#endif

namespace {

struct ModeInfo {
    int id;
    QString title;
    QString description;
    QString glyph;
};

struct Theme {
    bool dark = true;
    QColor page, surface, input, border, text, muted, heading;
    QColor accent, accentHover, accentFg, selected, hover, danger, dangerHover, success, tile, tileInk;
    QColor fieldBottom;
};

// the colors of MO2 Revamped's Fluent v4 theme (themes/Build-FluentTheme.ps1),
// so setup and MO2 look like one program; the accent is the theme's fixed
// blue, not the Windows accent
Theme makeTheme(bool dark) {
    Theme t;
    t.dark = dark;
    if (dark) {
        t.page = QColor(0x20, 0x22, 0x26); t.surface = QColor(0x2B, 0x2B, 0x2B); t.input = QColor(0x2F, 0x2F, 0x2F);
        t.border = QColor(0x3D, 0x3D, 0x3D); t.text = QColor(0xFF, 0xFF, 0xFF); t.muted = QColor(0xC5, 0xC5, 0xC5);
        t.heading = QColor(0xFF, 0xFF, 0xFF); t.accent = QColor(0x4C, 0xC2, 0xFF); t.accentHover = QColor(0x48, 0xB1, 0xE8);
        t.accentFg = QColor(0x00, 0x00, 0x00);
        t.selected = QColor(0x34, 0x3B, 0x44); t.hover = QColor(0x32, 0x32, 0x32); t.danger = QColor(0xD1, 0x34, 0x38);
        t.dangerHover = QColor(0xDE, 0x4A, 0x4E); t.success = QColor(0x6C, 0xCB, 0x5F);
        t.tile = QColor(0x1F, 0x34, 0x43); t.tileInk = QColor(0x60, 0xCD, 0xFF);
        t.fieldBottom = QColor(0x9A, 0x9A, 0x9A);
    } else {
        t.page = QColor(0xEF, 0xF1, 0xF4); t.surface = QColor(0xFB, 0xFB, 0xFB); t.input = QColor(0xFF, 0xFF, 0xFF);
        t.border = QColor(0xE5, 0xE5, 0xE5); t.text = QColor(0x1A, 0x1A, 0x1A); t.muted = QColor(0x5D, 0x5D, 0x5D);
        t.heading = QColor(0x1A, 0x1A, 0x1A); t.accent = QColor(0x00, 0x5F, 0xB8); t.accentHover = QColor(0x1A, 0x6F, 0xC0);
        t.accentFg = QColor(0xFF, 0xFF, 0xFF);
        t.selected = QColor(0xE6, 0xEB, 0xF1); t.hover = QColor(0xF2, 0xF2, 0xF2); t.danger = QColor(0xC4, 0x2B, 0x1C);
        t.dangerHover = QColor(0xB3, 0x26, 0x1A); t.success = QColor(0x0F, 0x7B, 0x0F);
        t.tile = QColor(0xDC, 0xE8, 0xF5); t.tileInk = QColor(0x00, 0x5F, 0xB8);
        t.fieldBottom = QColor(0x8A, 0x8A, 0x8A);
    }
    return t;
}

QColor mix(const QColor &from, const QColor &to, qreal amount) {
    const qreal t = qBound<qreal>(0.0, amount, 1.0);
    return QColor::fromRgbF(from.redF() + (to.redF() - from.redF()) * t,
                            from.greenF() + (to.greenF() - from.greenF()) * t,
                            from.blueF() + (to.blueF() - from.blueF()) * t,
                            from.alphaF() + (to.alphaF() - from.alphaF()) * t);
}

QColor transparent(const QColor &color) {
    QColor result(color);
    result.setAlpha(0);
    return result;
}

// Arrow head at `tip`, pointing along `direction`.
void addArrowHead(QPainterPath &path, const QPointF &tip, QPointF direction, qreal size) {
    const qreal length = std::hypot(direction.x(), direction.y());
    if (length <= 0.0) return;
    direction /= length;
    const QPointF normal(-direction.y(), direction.x());
    path.moveTo(tip - direction * size + normal * size * 0.8);
    path.lineTo(tip);
    path.lineTo(tip - direction * size - normal * size * 0.8);
}

QPointF onCircle(const QPointF &center, qreal radius, qreal degrees) {
    const qreal angle = qDegreesToRadians(degrees);
    return {center.x() + radius * std::cos(angle), center.y() - radius * std::sin(angle)};
}

// Direction of travel for an arc that grows counter-clockwise (Qt angles).
QPointF ccwTangent(qreal degrees) {
    const qreal angle = qDegreesToRadians(degrees);
    return {-std::sin(angle), -std::cos(angle)};
}

// Line icons share one 24-unit grid, a 1.9 unit stroke and rounded joins so
// they read as a single family next to the layered brand mark.
void drawGlyph(QPainter &p, const QString &kind, const QRectF &box, const QColor &ink, const QColor &fill) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(box.topLeft());
    p.scale(box.width() / 24.0, box.height() / 24.0);
    QPen pen(ink, 1.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    QPainterPath path;
    if (kind == QStringLiteral("install")) {
        path.moveTo(12, 3.5); path.lineTo(12, 14);
        addArrowHead(path, QPointF(12, 14.2), QPointF(0, 1), 4.2);
        path.moveTo(4, 13.5); path.lineTo(4, 18);
        path.quadTo(4, 20.5, 6.5, 20.5); path.lineTo(17.5, 20.5);
        path.quadTo(20, 20.5, 20, 18); path.lineTo(20, 13.5);
        p.drawPath(path);
    } else if (kind == QStringLiteral("update")) {
        const QPointF c(12, 12);
        const QRectF circle(c.x() - 7.8, c.y() - 7.8, 15.6, 15.6);
        path.arcMoveTo(circle, 25); path.arcTo(circle, 25, 135);
        addArrowHead(path, onCircle(c, 7.8, 160), ccwTangent(160), 3.4);
        path.arcMoveTo(circle, 205); path.arcTo(circle, 205, 135);
        addArrowHead(path, onCircle(c, 7.8, 340), ccwTangent(340), 3.4);
        p.drawPath(path);
    } else if (kind == QStringLiteral("copy")) {
        p.drawRoundedRect(QRectF(9, 3.5, 11, 13.5), 2.2, 2.2);
        p.setBrush(fill);
        p.drawRoundedRect(QRectF(4, 7.5, 11, 13.5), 2.2, 2.2);
        p.setBrush(Qt::NoBrush);
        path.moveTo(7, 12.5); path.lineTo(12, 12.5);
        path.moveTo(7, 16.5); path.lineTo(10.5, 16.5);
        p.drawPath(path);
    } else if (kind == QStringLiteral("restore")) {
        const QPointF c(12, 12.5);
        const QRectF circle(c.x() - 8, c.y() - 8, 16, 16);
        path.arcMoveTo(circle, 165); path.arcTo(circle, 165, -300);
        addArrowHead(path, onCircle(c, 8, 165), ccwTangent(165), 3.4);
        path.moveTo(12, 8.5); path.lineTo(12, 12.8); path.lineTo(15, 14.6);
        p.drawPath(path);
    } else if (kind == QStringLiteral("remove")) {
        path.moveTo(4.5, 6.5); path.lineTo(19.5, 6.5);
        path.moveTo(9.5, 6.5); path.lineTo(9.5, 5);
        path.quadTo(9.5, 3.5, 11, 3.5); path.lineTo(13, 3.5);
        path.quadTo(14.5, 3.5, 14.5, 5); path.lineTo(14.5, 6.5);
        path.moveTo(6.5, 6.5); path.lineTo(7.4, 18.6);
        path.quadTo(7.6, 20.5, 9.5, 20.5); path.lineTo(14.5, 20.5);
        path.quadTo(16.4, 20.5, 16.6, 18.6); path.lineTo(17.5, 6.5);
        path.moveTo(10.2, 10.5); path.lineTo(10.2, 16.5);
        path.moveTo(13.8, 10.5); path.lineTo(13.8, 16.5);
        p.drawPath(path);
    } else if (kind == QStringLiteral("globe")) {
        p.drawEllipse(QRectF(3.5, 3.5, 17, 17));
        p.drawEllipse(QRectF(8.4, 3.5, 7.2, 17));
        path.moveTo(4.4, 9.3); path.lineTo(19.6, 9.3);
        path.moveTo(4.4, 14.7); path.lineTo(19.6, 14.7);
        p.drawPath(path);
    } else if (kind == QStringLiteral("folder")) {
        path.moveTo(3.5, 17.5); path.lineTo(3.5, 7);
        path.quadTo(3.5, 5.5, 5, 5.5); path.lineTo(9.3, 5.5);
        path.lineTo(11.3, 7.5); path.lineTo(19, 7.5);
        path.quadTo(20.5, 7.5, 20.5, 9); path.lineTo(20.5, 17.5);
        path.quadTo(20.5, 19, 19, 19); path.lineTo(5, 19);
        path.quadTo(3.5, 19, 3.5, 17.5);
        path.moveTo(3.5, 10.5); path.lineTo(20.5, 10.5);
        p.drawPath(path);
    }
    p.restore();
}

QIcon glyphIcon(const QString &kind, const QColor &ink, int size = 18) {
    QIcon icon;
    for (const qreal ratio : {1.0, 1.25, 1.5, 2.0}) {
        QPixmap pixmap(qRound(size * ratio), qRound(size * ratio));
        pixmap.setDevicePixelRatio(ratio);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        drawGlyph(painter, kind, QRectF(0, 0, size, size), ink, Qt::transparent);
        painter.end();
        icon.addPixmap(pixmap);
    }
    return icon;
}

// The folder this window and everything it starts work in: Windows' own,
// which no task installs to or removes. The host's folder was used before,
// and for an uninstaller inside the installation that kept the installation
// folder from being deleted.
QString systemDirectory() {
#ifdef Q_OS_WIN
    wchar_t path[MAX_PATH];
    const UINT length = GetSystemDirectoryW(path, MAX_PATH);
    if (length > 0 && length < MAX_PATH) return QString::fromWCharArray(path, int(length));
#endif
    return QDir::rootPath();  // cov-exclude: GetSystemDirectoryW always answers on Windows; this is the fallback of a build for another system
}

// the setup's languages (InstallerText.cs has the same ones), in the menu's order
struct Language {
    const char *code;
    QString name;
};
const std::vector<Language> &languages() {
    static const std::vector<Language> all = {
        {"es", QStringLiteral("Español")},
        {"en", QStringLiteral("English")},
        {"fr", QStringLiteral("Français")},
        {"de", QStringLiteral("Deutsch")},
        {"it", QStringLiteral("Italiano")},
        {"pt-BR", QStringLiteral("Português (Brasil)")},
        {"cs", QStringLiteral("Čeština")},
        {"hu", QStringLiteral("Magyar")},
        {"nl-NL", QStringLiteral("Nederlands")},
        {"pl-PL", QStringLiteral("Polski")},
        {"sv", QStringLiteral("Svenska")},
        {"tr", QStringLiteral("Türkçe")},
        {"ru", QStringLiteral("Русский")},
        {"uk", QStringLiteral("Українська")},
        {"zh-CN", QStringLiteral("简体中文")},
        {"zh-TW", QStringLiteral("繁體中文")},
        {"ja", QStringLiteral("日本語")},
        {"ko", QStringLiteral("한국어")}};
    return all;
}

// empty for a code the setup hasn't
QString languageName(const QString &code) {
    for (const Language &language : languages())
        if (code == QLatin1String(language.code)) return language.name;
    return {};
}

// Read the user's current preference at each transition. A settings change
// while setup is open applies to the next transition without a restart.
bool clientAnimationsEnabled() {
#ifdef Q_OS_WIN
    BOOL enabled = TRUE;
    if (::SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0))
        return enabled != FALSE;
#endif
    return true;
}

constexpr int PageFadeMs = 190;
void fadeIn(QWidget *widget, int duration = PageFadeMs) {
    if (!clientAnimationsEnabled()) return;
    auto *effect = new QGraphicsOpacityEffect(widget);
    effect->setOpacity(0.0);
    widget->setGraphicsEffect(effect);
    auto *animation = new QPropertyAnimation(effect, "opacity", widget);
    animation->setDuration(duration);
    animation->setStartValue(0.0);
    animation->setEndValue(1.0);
    animation->setEasingCurve(QEasingCurve::OutCubic);
    // Drop the effect afterwards so text renders with full ClearType quality.
    QObject::connect(animation, &QPropertyAnimation::finished, widget, [widget] { widget->setGraphicsEffect(nullptr); });
    animation->start(QAbstractAnimation::DeleteWhenStopped);
}

class BrandMark final : public QWidget {
public:
    explicit BrandMark(QWidget *parent = nullptr) : QWidget(parent), image_(QStringLiteral(":/brand/icon.png")) { setFixedSize(46, 46); }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        if (!image_.isNull()) {
            painter.drawPixmap(rect(), image_);
            return;
        }
        const QPointF c(width() / 2.0, height() / 2.0);
        const QColor colors[] = {QColor(150, 166, 184), QColor(24, 64, 128), QColor(30, 190, 240)};
        for (int i = 0; i < 3; ++i) {
            const qreal y = 9.0 - i * 8.0;
            QPolygonF layer{c + QPointF(0, y + 7), c + QPointF(18, y), c + QPointF(0, y - 7), c + QPointF(-18, y)};
            painter.setPen(Qt::NoPen);
            painter.setBrush(colors[i]);
            painter.drawPolygon(layer);
        }
    }
private:
    QPixmap image_;
};

class LanguageButton final : public QPushButton {
public:
    using QPushButton::QPushButton;
protected:
    void paintEvent(QPaintEvent *event) override {
        QPushButton::paintEvent(event);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QColor ink = palette().color(QPalette::ButtonText);
        if (!isEnabled()) ink.setAlpha(115);
        const qreal x = width() - 18.0;
        const qreal y = height() / 2.0;
        QPainterPath chevron;
        chevron.moveTo(x - 3.5, y - 1.8);
        chevron.lineTo(x, y + 1.8);
        chevron.lineTo(x + 3.5, y - 1.8);
        painter.setPen(QPen(ink, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(chevron);
    }
};

class GlyphTile final : public QWidget {
public:
    GlyphTile(QString glyph, int size, const Theme &theme, QWidget *parent = nullptr)
        : QWidget(parent), glyph_(std::move(glyph)), theme_(theme) {
        setFixedSize(size, size);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }
    void setGlyph(const QString &glyph) { glyph_ = glyph; update(); }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        p.setPen(Qt::NoPen);
        p.setBrush(theme_.accent);
        p.drawRoundedRect(r, 8, 8);
        const qreal inset = r.width() * 0.24;
        drawGlyph(p, glyph_, r.adjusted(inset, inset, -inset, -inset), theme_.accentFg, theme_.accent);
    }
private:
    QString glyph_;
    Theme theme_;
};

// Sidebar task with eased hover and selection transitions; stylesheets cannot
// animate, so the card paints itself.
class TaskCard final : public QAbstractButton {
public:
    TaskCard(int mode, QString glyph, const Theme &theme, QWidget *parent = nullptr)
        : QAbstractButton(parent), mode_(mode), glyph_(std::move(glyph)), theme_(theme) {
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::TabFocus);
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        setMinimumHeight(58);
        hoverAnimation_ = makeAnimation(&hover_);
        checkAnimation_ = makeAnimation(&check_);
        connect(this, &QAbstractButton::toggled, this, [this](bool on) { animateTo(checkAnimation_, check_, on ? 1.0 : 0.0); });
    }
    int mode() const { return mode_; }
    void setTheme(const Theme &theme) { theme_ = theme; update(); }
    QSize sizeHint() const override { return {236, 58}; }
protected:
    void enterEvent(QEnterEvent *event) override { animateTo(hoverAnimation_, hover_, 1.0); QAbstractButton::enterEvent(event); }
    void leaveEvent(QEvent *event) override { animateTo(hoverAnimation_, hover_, 0.0); QAbstractButton::leaveEvent(event); }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        const qreal hover = isEnabled() ? hover_ : 0.0;
        QColor background = mix(transparent(theme_.hover), theme_.hover, hover);
        background = mix(background, theme_.selected, check_);
        QColor outline = mix(transparent(theme_.border), theme_.border, hover * (1.0 - check_));
        QColor activeOutline(theme_.accent);
        activeOutline.setAlphaF(0.55);
        outline = mix(outline, activeOutline, check_);
        p.setPen(outline.alpha() > 0 ? QPen(outline, 1.0) : Qt::NoPen);
        p.setBrush(background);
        p.drawRoundedRect(r, 4, 4);

        if (check_ > 0.01) {
            const qreal barHeight = (r.height() - 26.0) * check_;
            p.setPen(Qt::NoPen);
            p.setBrush(theme_.accent);
            p.drawRoundedRect(QRectF(r.left() + 3.5, r.center().y() - barHeight / 2.0, 3.0, barHeight), 1.5, 1.5);
        }

        const QRectF tile(r.left() + 14.0, r.center().y() - 18.0, 36.0, 36.0);
        const QColor tileColor = mix(theme_.tile, theme_.accent, check_);
        const QColor ink = mix(theme_.tileInk, theme_.accentFg, check_);
        p.setPen(Qt::NoPen);
        p.setBrush(tileColor);
        p.drawEllipse(tile);
        drawGlyph(p, glyph_, tile.adjusted(8.5, 8.5, -8.5, -8.5), ink, tileColor);

        QFont titleFont = font();
        titleFont.setWeight(QFont::DemiBold);
        p.setFont(titleFont);
        QColor textColor = mix(theme_.text, theme_.heading, qMax(hover, check_));
        if (!isEnabled()) textColor = theme_.muted;
        p.setPen(textColor);
        const QRectF textRect(tile.right() + 12.0, r.top() + 4.0, r.right() - tile.right() - 22.0, r.height() - 8.0);
        p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextWordWrap, text());

        if (hasFocus()) {
            p.setPen(QPen(theme_.accent, 1.5));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r.adjusted(1, 1, -1, -1), 4, 4);
        }
    }
private:
    QVariantAnimation *makeAnimation(qreal *target) {
        auto *animation = new QVariantAnimation(this);
        animation->setDuration(170);
        animation->setEasingCurve(QEasingCurve::OutCubic);
        connect(animation, &QVariantAnimation::valueChanged, this, [this, target](const QVariant &value) { *target = value.toReal(); update(); });
        return animation;
    }
    void animateTo(QVariantAnimation *animation, qreal &current, qreal target) {
        animation->stop();
        if (!clientAnimationsEnabled()) {
            current = target;
            update();
            return;
        }
        animation->setStartValue(current);
        animation->setEndValue(target);
        animation->start();
    }
    int mode_;
    QString glyph_;
    Theme theme_;
    qreal hover_ = 0.0;
    qreal check_ = 0.0;
    QVariantAnimation *hoverAnimation_ = nullptr;
    QVariantAnimation *checkAnimation_ = nullptr;
};

// the options in three columns, or in two or one where the window is too narrow for
// their texts. A wide option takes more than one column
class ChecksLayout final : public QLayout {
public:
    explicit ChecksLayout(QWidget *parent) : QLayout(parent) {}
    ~ChecksLayout() override { for (const Cell &cell : cells_) delete cell.item; }
    void add(QWidget *widget, int span) {
        span_ = span;
        addWidget(widget);
        span_ = 1;
    }
    void addItem(QLayoutItem *item) override { cells_.append({item, span_}); }
    int count() const override { return int(cells_.size()); }   // cov-exclude: QLayout must have it; the arrangement never asks
    QLayoutItem *itemAt(int index) const override { return index >= 0 && index < cells_.size() ? cells_[index].item : nullptr; }
    QLayoutItem *takeAt(int index) override { return index >= 0 && index < cells_.size() ? cells_.takeAt(index).item : nullptr; }   // cov-exclude: QLayout must have it; no option is ever taken out
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override { return arrange(QRect(0, 0, width, 0), false); }
    QSize minimumSize() const override {
        int width = 0;
        for (const Cell &cell : cells_) if (!cell.item->isEmpty()) width = qMax(width, cell.item->minimumSize().width());
        const QMargins m = contentsMargins();
        return {width + m.left() + m.right(), 0};
    }
    QSize sizeHint() const override {
        const QMargins m = contentsMargins();
        const int width = total(widths(Columns)) + m.left() + m.right();
        return {width, heightForWidth(width)};
    }
    void setGeometry(const QRect &rect) override {
        QLayout::setGeometry(rect);
        arrange(rect, true);
    }
private:
    struct Cell { QLayoutItem *item; int span; };
    static constexpr int Columns = 3, Across = 28, Down = 9;

    static int total(const QList<int> &widths) {
        int sum = Across * int(widths.size() - 1);
        for (int width : widths) sum += width;
        return sum;
    }
    // what each column takes with this many of them
    QList<int> widths(int columns) const {
        QList<int> result(columns, 0);
        for (int span = 1; span <= columns; ++span)
            walk(columns, [&](const Cell &cell, int, int column, int used) {
                if (used != span) return;
                int have = Across * (used - 1);
                for (int i = 0; i < used; ++i) have += result[column + i];
                result[column + used - 1] += qMax(0, cell.item->sizeHint().width() - have);
            });
        return result;
    }
    template <typename Visit>
    void walk(int columns, Visit visit) const {
        int row = 0, column = 0;
        for (const Cell &cell : cells_) {
            if (cell.item->isEmpty()) continue;
            const int span = qMin(cell.span, columns);
            if (column + span > columns) { ++row; column = 0; }
            visit(cell, row, column, span);
            column += span;
        }
    }
    int arrange(const QRect &rect, bool apply) const {
        const QRect inside = rect.marginsRemoved(contentsMargins());
        int columns = Columns;
        QList<int> width = widths(columns);
        while (columns > 1 && total(width) > inside.width()) width = widths(--columns);
        QList<int> heights;
        walk(columns, [&](const Cell &cell, int row, int, int) {
            if (row >= heights.size()) heights.append(0);
            heights[row] = qMax(heights[row], cell.item->sizeHint().height());
        });
        QList<int> tops;
        int bottom = inside.top();
        for (int height : heights) { tops.append(bottom); bottom += height + Down; }
        if (apply)
            walk(columns, [&](const Cell &cell, int row, int column, int) {
                int left = inside.left();
                for (int i = 0; i < column; ++i) left += width[i] + Across;
                cell.item->setGeometry({left, tops[row], qMin(cell.item->sizeHint().width(), inside.right() - left + 1), heights[row]});
            });
        const int used = heights.isEmpty() ? 0 : bottom - Down - inside.top();
        return used + contentsMargins().top() + contentsMargins().bottom();
    }
    QList<Cell> cells_;
    int span_ = 1;
};

class SetupCheckBox final : public QCheckBox {
public:
    using QCheckBox::QCheckBox;
protected:
    void paintEvent(QPaintEvent *event) override {
        QCheckBox::paintEvent(event);
        if (!isChecked()) return;
        QStyleOptionButton option;
        initStyleOption(&option);
        const QRectF indicator = style()->subElementRect(QStyle::SE_CheckBoxIndicator, &option, this);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        // the accent's own ink (black on Dark's light blue); white on red
        QColor ink = property("danger").toBool() ? QColor(Qt::white) : palette().color(QPalette::HighlightedText);
        if (!isEnabled()) ink.setAlpha(140);
        painter.setPen(QPen(ink, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath check;
        check.moveTo(indicator.left() + indicator.width() * 0.24, indicator.top() + indicator.height() * 0.52);
        check.lineTo(indicator.left() + indicator.width() * 0.43, indicator.top() + indicator.height() * 0.70);
        check.lineTo(indicator.left() + indicator.width() * 0.77, indicator.top() + indicator.height() * 0.31);
        painter.drawPath(check);
    }
};

class SetupWindow final : public QMainWindow {
public:
    SetupWindow(QString host, QString language, QString fixedMode, QString fixedTarget, bool isolated, const QString &themeOverride)
        : host_(std::move(host)), language_(std::move(language)), fixedTarget_(std::move(fixedTarget)), isolated_(isolated) {
        if (fixedMode == QStringLiteral("uninstall")) fixedMode_ = 5;
        else if (fixedMode == QStringLiteral("restore")) fixedMode_ = 4;
        detectTheme(themeOverride);
        if (languageName(language_).isEmpty()) language_ = QStringLiteral("es");
        loadTranslations(language_);
        setWindowTitle(tr(QStringLiteral("Instalador de MO2 Revamped")));
        // The work area is in logical pixels (e.g. 464 high on a 768p
        // screen at 150% with a taskbar). Leave room for the native frame.
        setMinimumSize(640, 296);
        resize(1080, 760);
        if (QScreen *screen = QGuiApplication::primaryScreen()) {
            const QSize available = screen->availableGeometry().size();
            resize(qMin(1080, available.width() - 40), qMin(760, available.height() - 40));
        }
        buildShell();

        if (fixedMode_ >= 0) {
            setMode(fixedMode_);
            if (sidebar_) sidebar_->hide();
        } else {
            setMode(isolated_ ? 1 : 0);
        }
        // the installations Update, Restore and Uninstall offer
        if (fixedMode_ < 0) QTimer::singleShot(0, this, [this] { startPrefetch(); });
        applyTitleBar();
        connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
            if (!themeOverride_.isEmpty()) return;
            detectTheme(QString());
            applyStyle();
            applyTitleBar();
            // the cards, the globe and the page's icons keep a copy of the colors
            for (TaskCard *tile : taskTiles_) tile->setTheme(theme_);
            if (languageButton_) languageButton_->setIcon(glyphIcon(QStringLiteral("globe"), theme_.tileInk, 20));
            if (!busy_ && !asking_ && !waiting_ && !hasCompleted_) {
                savePageState();
                setMode(mode_, true);
            }
            update();
        });
    }

    ~SetupWindow() override {
#ifdef Q_OS_WIN
        if (taskbar_) { taskbar_->Release(); taskbar_ = nullptr; }
#endif
        // A QProcess destroyed while running kills its program and emits
        // finished(); its handlers would then run on this half-destroyed window
        // (closing during the startup search did that). Cut them off first.
        for (QProcess *process : findChildren<QProcess *>()) {
            process->disconnect();
            if (process->state() == QProcess::NotRunning) continue;
            // the request that opens MO2 after a task finishes its job even
            // when the window closes first; it is left running on its own
            if (process->property("keepOnClose").toBool()) {
                process->setParent(nullptr);
                connect(process, &QProcess::finished, process, &QObject::deleteLater);
                continue;
            }
            process->kill();
            process->waitForFinished(1000);
        }
        if (waiting_) QApplication::restoreOverrideCursor();
        inspectProcess_ = nullptr;
        backend_ = nullptr;
        if (!inspectFolder_.isEmpty()) QDir(inspectFolder_).removeRecursively();
        if (!jobDirectory_.isEmpty()) QDir(jobDirectory_).removeRecursively();
    }

    void showLanguageMenuSnapshot(const QString &path) {
        if (!languageButton_ || !languageMenu_) return;
        languageMenu_->popup(languageButton_->mapToGlobal(QPoint(0, languageButton_->height() + 4)));
        QTimer::singleShot(400, languageMenu_, [this, path] {
            languageMenu_->grab().save(path);
            QApplication::quit();
        });
    }

    void resizeEvent(QResizeEvent *event) override {
        QMainWindow::resizeEvent(event);
        const bool compact = height() < 570;
        // On narrow screens the task menu replaces the sidebar. Keep the
        // full page width and leave the primary action outside the scroll area.
        const bool narrow = width() < 800;
        if (taskButton_) {
            taskButton_->setVisible(narrow && fixedMode_ < 0);
            sidebar_->setVisible(!narrow && fixedMode_ < 0);
            brandTitle_->setVisible(!narrow || fixedMode_ >= 0);
            brandSub_->setVisible(!narrow);
            const bool tight = narrow || height() < ShortWindowHeight;
            const int marginX = narrow ? 10 : 20;
            const int marginY = tight ? 6 : 14;
            centralWidget()->layout()->setContentsMargins(marginX, marginY, marginX, marginY);
            centralWidget()->layout()->setSpacing(tight ? 5 : 14);
        }
        if (locationCard_ && reducedSpacing_ != (height() < ShortWindowHeight))
            updatePageSpacing();
        if (sideHint_) sideHint_->setVisible(!compact);
        if (sideTitle_) sideTitle_->setVisible(!compact);
        if (sideTitle_) {
            auto *layout = sideTitle_->parentWidget()->layout();
            layout->setContentsMargins(10, compact ? 4 : 14, 10, compact ? 4 : 12);
            layout->setSpacing(compact ? 1 : 4);
        }
        for (TaskCard *tile : taskTiles_)
            tile->setFixedHeight(compact ? 44 : 58);
    }

    void showModeSnapshot(int mode, const QString &path) {
        setMode(mode);
        QTimer::singleShot(700, this, [this, path] { grab().save(path); QApplication::quit(); });
    }

private:
    QString tr(const QString &key) const { return translations_.value(key, key); }

    void detectTheme(const QString &themeOverride) {
        bool dark;
        if (themeOverride == QStringLiteral("dark")) dark = true;
        else if (themeOverride == QStringLiteral("light")) dark = false;
        else {
            QSettings settings(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"), QSettings::NativeFormat);
            const int fallback = mo2r::wine::lightThemeDefault(mo2r::wine::nativeWine());
            dark = settings.value(QStringLiteral("AppsUseLightTheme"), fallback).toInt() == 0;
        }
        theme_ = makeTheme(dark);
        themeOverride_ = themeOverride;
    }

    // the title bar follows the window's light or dark theme (Windows 10 2004+)
    void applyTitleBar() {
#ifdef Q_OS_WIN
        const BOOL dark = theme_.dark ? TRUE : FALSE;
        DwmSetWindowAttribute(reinterpret_cast<HWND>(winId()), 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
#endif
    }

    // progress on the taskbar button: state 0 none, 1 normal, 2 error
    void setTaskbarProgress(int state, int value = 0) {
#ifdef Q_OS_WIN
        if (!taskbar_) {
            if (FAILED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_ITaskbarList3,
                                        reinterpret_cast<void **>(&taskbar_))) || !taskbar_)
                return;  // cov-exclude: Explorer's taskbar is not there on the private desktop of the tests
            // cov-exclude-begin: the taskbar button belongs to Explorer's taskbar, which the private desktop of the tests has not
            if (FAILED(taskbar_->HrInit())) { taskbar_->Release(); taskbar_ = nullptr; return; }
        }
        const HWND window = reinterpret_cast<HWND>(winId());
        taskbar_->SetProgressState(window, state == 0 ? TBPF_NOPROGRESS : state == 2 ? TBPF_ERROR : TBPF_NORMAL);
        if (state != 0) taskbar_->SetProgressValue(window, ULONGLONG(qBound(0, value, 1000)), 1000);
        // cov-exclude-end
#else
        Q_UNUSED(state); Q_UNUSED(value);
#endif
    }

    QString tempFile(const QString &pattern) const {
        // beside this program, in the folder the host extracted it to: an elevated
        // run reads its requests from there, where only administrators can write
        const QString name = pattern.arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
        // never %TEMP%: there a program of the user could rewrite a request
        // between this window writing it and the elevated engine reading it.
        // The folder always exists (this program runs from it); if "work"
        // can't be made, the task fails instead.
        const QString path = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("work/") + name);
        QDir().mkpath(QFileInfo(path).absolutePath());
        return path;
    }

    // every run of the engine, in a folder no task touches (see systemDirectory)
    void startHost(QProcess *process, const QStringList &arguments) const {
        process->setWorkingDirectory(systemDirectory());
        process->start(host_, arguments);
    }

    void openWithShell(const QString &path) const {
        // the desktop shell opens it with the user's normal token (see the
        // engine's --open-path), not this elevated window
        QProcess::startDetached(host_, {QStringLiteral("--open-path"), QDir::toNativeSeparators(path)}, systemDirectory());
    }

    QJsonObject runHost(const QStringList &arguments, const QString &output, int timeout = 8000) const {
        QProcess process;
        startHost(&process, arguments);
        QJsonObject result;
        if (process.waitForStarted(3000) && process.waitForFinished(timeout)) {
            QFile file(output);
            if (file.open(QIODevice::ReadOnly)) {
                QJsonParseError error;
                const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &error);
                if (error.error == QJsonParseError::NoError && document.isObject()) result = document.object();
            }
        } else {
            process.kill();
            process.waitForFinished(1000);
        }
        QFile::remove(output);
        return result;
    }

    // The engine run without blocking the window: `done` gets, on the UI
    // thread, whether it exited normally with code 0 in time and the JSON it
    // wrote to `output` (empty on failure or timeout). The process is a child
    // of this window, and the destructor disconnects every child process
    // first, so closing the window during a wait never calls back into it.
    void runHostAsync(const QStringList &arguments, const QString &output, int timeout,
                      std::function<void(bool, const QJsonObject &)> done, bool keepOnClose = false) {
        auto *process = new QProcess(this);
        process->setProperty("keepOnClose", keepOnClose);
        auto handled = std::make_shared<bool>(false);
        auto finish = [process, output, handled, done = std::move(done)](bool ran, bool exitOk) {
            if (*handled) return;
            *handled = true;
            process->disconnect();
            QJsonObject result;
            if (ran && !output.isEmpty()) {
                QFile file(output);
                if (file.open(QIODevice::ReadOnly)) {
                    QJsonParseError error;
                    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &error);
                    if (error.error == QJsonParseError::NoError && document.isObject()) result = document.object();
                }
            }
            if (process->state() == QProcess::NotRunning) {
                if (!output.isEmpty()) QFile::remove(output);
                process->deleteLater();
            } else {
                // A timeout must unblock the UI now, but killing the helper
                // is asynchronous. Let Windows close its output handle first.
                QObject::connect(process, &QProcess::finished, process, [process, output] {
                    if (!output.isEmpty()) QFile::remove(output);
                    process->deleteLater();
                });
                process->kill();
            }
            done(ran && exitOk, result);
        };
        connect(process, &QProcess::finished, this, [finish](int exitCode, QProcess::ExitStatus exitStatus) {
            finish(true, exitStatus == QProcess::NormalExit && exitCode == 0);
        });
        connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) finish(false, false);
        });
        // the same limit as the blocking version: 3 s to start plus `timeout`
        QTimer::singleShot(timeout + 3000, process, [process, finish] {
            // A launch detached by ~SetupWindow must never call back into it.
            if (!process->parent() || process->state() == QProcess::NotRunning) return;
            finish(false, false);
        });
        startHost(process, arguments);
    }

    void applyTranslations(const QJsonObject &loaded) {
        if (loaded.isEmpty()) return;
        translations_.clear();
        for (auto it = loaded.constBegin(); it != loaded.constEnd(); ++it) translations_.insert(it.key(), it.value().toString());
    }

    // only before the window is shown; a later change uses runHostAsync
    void loadTranslations(const QString &language) {
        mo2r::useCjkFaces(language);
        const QString output = tempFile(QStringLiteral("localization/%1.json"));
        applyTranslations(runHost({QStringLiteral("--translations"), language, output}, output));
    }

    // While the window waits on the engine it stays responsive (it repaints,
    // moves and can be closed) but takes no new input: tasks, folders,
    // options, the language and the main button are disabled, and the footer
    // says what it is waiting for. The previous footer text comes back after.
    void setWaiting(bool on, const QString &status = QString()) {
        if (on == waiting_) return;
        waiting_ = on;
        if (on) {
            waitStatus_ = statusLabel_->text();
            waitState_ = statusLabel_->property("state").toString();
            QApplication::setOverrideCursor(Qt::BusyCursor);
            setInputsEnabled(false);
            actionButton_->setEnabled(false);
            setStatus(status, QStringLiteral("busy"));
        } else {
            QApplication::restoreOverrideCursor();
            setStatus(waitStatus_, waitState_);
            setInputsEnabled(true);
            actionButton_->setEnabled(true);
        }
    }

    QVector<ModeInfo> modes() const {
        if (isolated_) return {{1, QStringLiteral("Instalar Elden Ring y Nightreign aislados"), QStringLiteral("Crea una copia portable dedicada a Elden Ring y Nightreign."), QStringLiteral("install")},
                               {2, QStringLiteral("Actualizar instalación aislada"), QStringLiteral("Actualiza solo la copia aislada y conserva sus datos."), QStringLiteral("update")},
                               {4, QStringLiteral("Restaurar copia anterior"), QStringLiteral("Recupera la copia previa de una actualización."), QStringLiteral("restore")},
                               {5, QStringLiteral("Desinstalar instalación aislada"), QStringLiteral("Retira esta copia; puedes conservar o borrar sus datos."), QStringLiteral("remove")}};
        return {{0, QStringLiteral("Instalar MO2 Revamped"), QStringLiteral("Instalación completa. Dentro de MO2 eliges tus instancias, también aisladas por juego."), QStringLiteral("install")},
                {2, QStringLiteral("Actualizar MO2 Revamped"), QStringLiteral("Actualiza una copia reconocida y crea una copia de seguridad."), QStringLiteral("update")},
                {3, QStringLiteral("Copiar datos"), QStringLiteral("Elige qué datos copiar; el origen permanece intacto."), QStringLiteral("copy")},
                {4, QStringLiteral("Restaurar copia anterior"), QStringLiteral("Recupera la copia previa de una actualización."), QStringLiteral("restore")},
                {5, QStringLiteral("Desinstalar MO2 Revamped"), QStringLiteral("Quita Revamped y conserva o elimina sus datos."), QStringLiteral("remove")}};
    }

    ModeInfo currentModeInfo() const {
        for (const ModeInfo &info : modes()) if (info.id == mode_) return info;
        // Fixed modes opened by the uninstaller are always available.
        if (mode_ == 4) return {4, QStringLiteral("Restaurar copia anterior"), QStringLiteral("Recupera la copia previa de una actualización."), QStringLiteral("restore")};
        return {5, QStringLiteral("Desinstalar MO2 Revamped"), QStringLiteral("Quita Revamped y conserva o elimina sus datos."), QStringLiteral("remove")};
    }

    void buildShell() {
        auto *central = new QWidget;
        central->setObjectName(QStringLiteral("central"));
        auto *root = new QVBoxLayout(central);
        root->setContentsMargins(20, 14, 20, 14);
        root->setSpacing(14);

        auto *header = new QFrame;
        header->setObjectName(QStringLiteral("header"));
        auto *headerLayout = headerLayout_ = new QHBoxLayout(header);
        headerLayout->setSpacing(13);
        headerLayout->addWidget(new BrandMark, 0, Qt::AlignVCenter);
        auto *brandText = new QVBoxLayout;
        brandText->setSpacing(1);
        taskButton_ = new LanguageButton;
        taskButton_->setObjectName(QStringLiteral("languageBox"));
        taskButton_->setFixedHeight(40);
        taskButton_->setCursor(Qt::PointingHandCursor);
        taskButton_->setMenu(new QMenu(taskButton_));
        taskButton_->menu()->setObjectName(QStringLiteral("languageMenu"));
        taskButton_->setIconSize(QSize(20, 20));
        taskButton_->setText(tr(QStringLiteral("¿Qué quieres hacer?")));
        taskButton_->hide();
        headerLayout->addWidget(taskButton_, 1);
        auto *brandTitle = brandTitle_ = new QLabel(QStringLiteral("MO2 Revamped"));
        brandTitle->setObjectName(QStringLiteral("brandTitle"));
        brandSub_ = new QLabel(brandSubtitle());
        brandSub_->setObjectName(QStringLiteral("brandSub"));
        brandText->addStretch();
        brandText->addWidget(brandTitle);
        brandText->addWidget(brandSub_);
        brandText->addStretch();
        headerLayout->addLayout(brandText);
        headerLayout->addStretch();

        languageButton_ = new LanguageButton;
        languageButton_->setObjectName(QStringLiteral("languageBox"));
        languageButton_->setText(languageName(language_));
        languageButton_->setIcon(glyphIcon(QStringLiteral("globe"), theme_.tileInk, 20));
        languageButton_->setIconSize(QSize(20, 20));
        languageButton_->setFixedSize(206, 40);
        languageButton_->setCursor(Qt::PointingHandCursor);
        languageButton_->setAccessibleName(tr(QStringLiteral("Idioma")));
        languageMenu_ = new QMenu(languageButton_);
        languageMenu_->setObjectName(QStringLiteral("languageMenu"));
        // Rounded corners need a translucent, frameless popup.
        languageMenu_->setWindowFlags(languageMenu_->windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
        languageMenu_->setAttribute(Qt::WA_TranslucentBackground);
        languageMenu_->setMinimumWidth(206);
        auto *menuFade = new QPropertyAnimation(languageMenu_, "windowOpacity", languageMenu_);
        menuFade->setDuration(140);
        menuFade->setStartValue(0.0);
        menuFade->setEndValue(1.0);
        menuFade->setEasingCurve(QEasingCurve::OutCubic);
        connect(languageMenu_, &QMenu::aboutToShow, this, [this, menuFade] {
            if (!clientAnimationsEnabled() || menuFade->state() != QAbstractAnimation::Stopped) {
                menuFade->stop();
                languageMenu_->setWindowOpacity(1.0);
                return;
            }
            languageMenu_->setWindowOpacity(0.0);
            menuFade->start();
        });
        for (const Language &language : languages()) {
            QAction *action = languageMenu_->addAction(language.name);
            const QString code = QString::fromLatin1(language.code);
            action->setData(code);
            action->setCheckable(true);
            action->setChecked(code == language_);
            connect(action, &QAction::triggered, this, [this, action] {
                const QString nextLanguage = action->data().toString();
                if (busy_ || waiting_ || nextLanguage == language_) {
                    action->setChecked(nextLanguage == language_);
                    return;
                }
                savePageState();
                language_ = nextLanguage;
                languageButton_->setText(languageName(language_));
                for (QAction *item : languageMenu_->actions())
                    item->setChecked(item->data().toString() == language_);
                mo2r::useCjkFaces(language_);
                setWaiting(true, tr(QStringLiteral("Cargando el idioma…")));
                const QString output = tempFile(QStringLiteral("localization/%1.json"));
                runHostAsync({QStringLiteral("--translations"), language_, output}, output, 8000,
                             [this](bool, const QJsonObject &loaded) {
                    applyTranslations(loaded);
                    setWaiting(false);
                    rebuildShellText();
                    setMode(mode_, true);
                });
            });
        }
        languageButton_->setMenu(languageMenu_);
        headerLayout->addWidget(languageButton_, 0, Qt::AlignVCenter);
        root->addWidget(header);

        auto *workspace = new QHBoxLayout;
        workspace->setSpacing(16);
        auto *sidebar = new QFrame;
        auto *navigation = new QScrollArea;
        sidebar_ = navigation;
        navigation->setFrameShape(QFrame::NoFrame);
        navigation->setWidgetResizable(true);
        navigation->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        navigation->setFixedWidth(268);
        sidebar->setObjectName(QStringLiteral("sidebar"));
        navigation->setWidget(sidebar);
        navigation->viewport()->setAutoFillBackground(false);
        sidebar->setAutoFillBackground(false);
        auto *sideLayout = new QVBoxLayout(sidebar);
        sideLayout->setContentsMargins(10, 14, 10, 12);
        sideLayout->setSpacing(4);
        sideTitle_ = new QLabel(tr(QStringLiteral("¿Qué quieres hacer?")));
        sideTitle_->setObjectName(QStringLiteral("sectionTitle"));
        sideTitle_->setContentsMargins(6, 0, 6, 0);
        sideHint_ = new QLabel(tr(QStringLiteral("Selecciona una tarea para ver sus opciones y la ubicación afectada.")));
        sideHint_->setObjectName(QStringLiteral("secondary"));
        sideHint_->setWordWrap(true);
        sideHint_->setContentsMargins(6, 0, 6, 10);
        sideLayout->addWidget(sideTitle_);
        sideLayout->addWidget(sideHint_);
        for (const ModeInfo &info : modes()) {
            auto *tile = new TaskCard(info.id, info.glyph, theme_);
            tile->setText(tr(info.title));
            tile->setAccessibleDescription(tr(info.description));
            sideLayout->addWidget(tile);
            taskTiles_.append(tile);
            auto *choice = taskButton_->menu()->addAction(tile->text());
            choice->setCheckable(true);
            connect(choice, &QAction::triggered, tile, [choice, tile] {
                tile->click();
                choice->setChecked(tile->isChecked());
            });
            connect(tile, &QAbstractButton::toggled, choice, &QAction::setChecked);
            connect(tile, &QAbstractButton::clicked, this, [this, tile, id = info.id] {
                if (mode_ == id) tile->setChecked(true);
                else setMode(id);
            });
        }
        sideLayout->addStretch();
        workspace->addWidget(navigation);

        scroll_ = new QScrollArea;
        scroll_->setObjectName(QStringLiteral("pageScroll"));
        scroll_->setWidgetResizable(true);
        scroll_->setFrameShape(QFrame::NoFrame);
        scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        workspace->addWidget(scroll_, 1);
        root->addLayout(workspace, 1);

        auto *footer = new QFrame;
        footer->setObjectName(QStringLiteral("footer"));
        auto *footerLayout = footerLayout_ = new QHBoxLayout(footer);
        footerLayout->setSpacing(10);
        statusLabel_ = new QLabel(tr(QStringLiteral("Listo. Revisa la carpeta seleccionada antes de continuar.")));
        statusLabel_->setObjectName(QStringLiteral("statusLabel"));
        statusLabel_->setWordWrap(true);
        footerLayout->addWidget(statusLabel_, 1);
        footerLayout->addWidget(whatsNewButton_ = new QPushButton(tr(QStringLiteral("Novedades de esta versión"))));
        whatsNewButton_->setObjectName(QStringLiteral("secondaryButton"));
        whatsNewButton_->setCursor(Qt::PointingHandCursor);
        whatsNewButton_->hide();
        connect(whatsNewButton_, &QPushButton::clicked, this, [this] {
            // opened by the desktop shell through the engine, so the browser
            // does not run as administrator like this window
            QProcess::startDetached(host_, {QStringLiteral("--open-url"),
                                            QStringLiteral("https://github.com/ArialSenki/MO2-Revamped/releases")},
                                    systemDirectory());
        });
        footerLayout->addWidget(closeButton_ = new QPushButton(tr(QStringLiteral("Cerrar"))));
        footerLayout->addWidget(actionButton_ = new QPushButton(tr(QStringLiteral("Instalar"))));
        closeButton_->setObjectName(QStringLiteral("secondaryButton"));
        closeButton_->setMinimumWidth(112);
        actionButton_->setMinimumWidth(172);
        actionButton_->setObjectName(QStringLiteral("primaryButton"));
        actionButton_->setDefault(true);
        closeButton_->setCursor(Qt::PointingHandCursor);
        actionButton_->setCursor(Qt::PointingHandCursor);
        root->addWidget(footer);
        setCentralWidget(central);

        connect(closeButton_, &QPushButton::clicked, this, [this] { if (!busy_) close(); });
        connect(actionButton_, &QPushButton::clicked, this, [this] { beginOperation(); });
        // a main window has no default button: Enter starts the task (which
        // still asks to confirm) and Esc closes while nothing runs
        for (const auto key : {Qt::Key_Return, Qt::Key_Enter}) {
            auto *enter = new QShortcut(QKeySequence(key), this);
            connect(enter, &QShortcut::activated, this, [this] {
                if (busy_ || waiting_) return;
                // the shortcut sees Enter before the focused control: a focused
                // button (Close, Browse, a task) is what Enter presses, as
                // elsewhere in Windows, not the task's main action
                QWidget *focus = QApplication::focusWidget();
                if (focus && focus != actionButton_ && focus->isEnabled() &&
                    (qobject_cast<QPushButton *>(focus) || dynamic_cast<TaskCard *>(focus))) {
                    static_cast<QAbstractButton *>(focus)->click();
                    return;
                }
                if (actionButton_ && actionButton_->isVisible() && actionButton_->isEnabled())
                    actionButton_->click();
            });
        }
        auto *escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
        connect(escape, &QShortcut::activated, this, [this] { if (!busy_) close(); });
        applyStyle();
    }

    QString brandSubtitle() const {
        QString text = tr(QStringLiteral("Instalación y mantenimiento seguros"));
#ifdef MO2R_VERSION
        text += QStringLiteral(" · v") + QStringLiteral(MO2R_VERSION);
#endif
        return text;
    }

    void rebuildShellText() {
        setWindowTitle(tr(QStringLiteral("Instalador de MO2 Revamped")));
        if (brandSub_) brandSub_->setText(brandSubtitle());
        taskButton_->setText(tr(QStringLiteral("¿Qué quieres hacer?")));
        if (sideTitle_) sideTitle_->setText(tr(QStringLiteral("¿Qué quieres hacer?")));
        if (sideHint_) sideHint_->setText(tr(QStringLiteral("Selecciona una tarea para ver sus opciones y la ubicación afectada.")));
        if (closeButton_) closeButton_->setText(tr(QStringLiteral("Cerrar")));
        if (languageButton_) languageButton_->setAccessibleName(tr(QStringLiteral("Idioma")));
        if (whatsNewButton_) whatsNewButton_->setText(tr(QStringLiteral("Novedades de esta versión")));
        for (TaskCard *tile : taskTiles_) {
            for (const ModeInfo &info : modes()) if (info.id == tile->mode()) {
                tile->setText(tr(info.title));
                taskButton_->menu()->actions().at(taskTiles_.indexOf(tile))->setText(tile->text());
                tile->setAccessibleDescription(tr(info.description));
            }
        }
    }

    QFrame *card(const QString &title, const QString &description = QString()) {
        auto *frame = new QFrame;
        frame->setObjectName(QStringLiteral("contentCard"));
        auto *layout = new QVBoxLayout(frame);
        layout->setContentsMargins(18, 15, 18, 16);
        layout->setSpacing(10);
        auto *heading = new QLabel(title);
        heading->setObjectName(QStringLiteral("cardTitle"));
        layout->addWidget(heading);
        if (!description.isEmpty()) {
            auto *sub = new QLabel(description);
            sub->setObjectName(QStringLiteral("secondary"));
            sub->setWordWrap(true);
            layout->addWidget(sub);
        }
        return frame;
    }

    QFrame *heroCard(const ModeInfo &info, const QString &title) {
        auto *frame = new QFrame;
        frame->setObjectName(QStringLiteral("heroCard"));
        auto *layout = heroLayout_ = new QHBoxLayout(frame);
        layout->setSpacing(15);
        layout->addWidget(new GlyphTile(info.glyph, 46, theme_), 0, Qt::AlignVCenter);
        auto *copy = new QVBoxLayout;
        copy->setSpacing(3);
        auto *heading = new QLabel(title);
        heading->setObjectName(QStringLiteral("heroTitle"));
        heading->setWordWrap(true);
        auto *description = new QLabel(tr(info.description));
        description->setObjectName(QStringLiteral("secondary"));
        description->setWordWrap(true);
        copy->addWidget(heading);
        copy->addWidget(description);
        layout->addLayout(copy, 1);
        return frame;
    }

    QLabel *noteLabel(const QString &text) {
        auto *note = new QLabel(text);
        note->setObjectName(QStringLiteral("secondary"));
        note->setWordWrap(true);
        return note;
    }

    QLabel *groupLabel(const QString &text) {
        auto *label = new QLabel(text);
        label->setObjectName(QStringLiteral("groupLabel"));
        return label;
    }

    QString defaultTarget(int id) const {
        if (!fixedTarget_.isEmpty() && fixedMode_ >= 0) return QDir::toNativeSeparators(fixedTarget_);
        if (id == 1) return QStringLiteral("C:\\MO2 Revamped\\Isolated\\Elden Ring");
        if (id == 3) return QStringLiteral("C:\\MO2 Revamped\\Portable");
        return QStringLiteral("C:\\MO2 Revamped");
    }

    void savePageState() {
        if (target_) savedPaths_[mode_][QStringLiteral("target")] = target_->text();
        if (sourceInstall_) savedPaths_[mode_][QStringLiteral("sourceInstall")] = sourceInstall_->text();
        if (sourceData_) savedPaths_[mode_][QStringLiteral("sourceData")] = sourceData_->text();
        for (auto it = checks_.begin(); it != checks_.end(); ++it) savedChecks_[mode_][it.key()] = it.value()->isChecked();
        if (removeAllRadio_) savedChecks_[mode_][QStringLiteral("removeAll")] = removeAllRadio_->isChecked();
    }

    QStringList installCandidates() {
        if (!registeredLoaded_) {
            registeredLoaded_ = true;
            const QString output = tempFile(QStringLiteral("installations-%1.json"));
            const QJsonObject result = runHost({QStringLiteral("--installations"), output}, output);
            for (const QJsonValue &value : result.value(QStringLiteral("paths")).toArray())
                if (!value.toString().isEmpty()) registered_ << QDir::toNativeSeparators(value.toString());
        }
        QStringList candidates = registered_;
        for (const QString &known : {QStringLiteral("C:\\MO2 Revamped"), QStringLiteral("C:\\MO2 Revamped\\Full"),
                                     QStringLiteral("C:\\MO2 Revamped\\MO2 Revamped"), QStringLiteral("C:\\MO2 Revamped\\Portable"),
                                     QStringLiteral("C:\\MO2 Revamped\\Isolated\\Elden Ring")}) {
            if (!candidates.contains(known, Qt::CaseInsensitive)) candidates << known;
        }
        return candidates;
    }

    // Finding the installations (and what each one allows) takes a run of the
    // setup engine per folder. It runs in the background from the start, so
    // switching tasks never waits for it; the folder fills in when it is done.
    void startPrefetch() {
        auto *process = new QProcess(this);
        const QString output = tempFile(QStringLiteral("installations-%1.json"));
        auto done = [this, process, output] {
            if (!registeredLoaded_) {
                registeredLoaded_ = true;
                QFile file(output);
                if (file.open(QIODevice::ReadOnly)) {
                    const QJsonObject result = QJsonDocument::fromJson(file.readAll()).object();
                    for (const QJsonValue &value : result.value(QStringLiteral("paths")).toArray())
                        if (!value.toString().isEmpty()) registered_ << QDir::toNativeSeparators(value.toString());
                }
            }
            QFile::remove(output);
            process->deleteLater();
            prefetchQueue_.clear();
            for (const QString &candidate : installCandidates())
                if (QFileInfo(QDir(candidate).filePath(QStringLiteral("ModOrganizer.exe"))).isFile())
                    prefetchQueue_ << candidate;
            prefetchOrder_ = prefetchQueue_;
            prefetchNext();
        };
        connect(process, &QProcess::finished, this, done);
        connect(process, &QProcess::errorOccurred, this, [process, done](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) done();
        });
        QTimer::singleShot(10000, process, [process] { process->kill(); });
        startHost(process, {QStringLiteral("--installations"), output});
    }

    void prefetchNext() {
        if (prefetchQueue_.isEmpty()) {
            prefetchDone_ = true;
            if (autofillTarget()) refreshInspection();
            return;
        }
        const QString candidate = prefetchQueue_.takeFirst();
        const QString output = tempFile(QStringLiteral("prefetch-%1.json"));
        auto *process = new QProcess(this);
        auto done = [this, process, output, candidate] {
            QFile file(output);
            if (file.open(QIODevice::ReadOnly)) prefetched_.insert(candidate, QJsonDocument::fromJson(file.readAll()).object());
            file.close();
            QFile::remove(output);
            process->deleteLater();
            prefetchNext();
        };
        connect(process, &QProcess::finished, this, done);
        connect(process, &QProcess::errorOccurred, this, [done](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) done();
        });
        QTimer::singleShot(8000, process, [process] { process->kill(); });
        startHost(process, {QStringLiteral("--inspect"), candidate, output, language_});
    }

    // the first installation the current task can use, once the background
    // search has found them; false when nothing changed
    bool autofillTarget() {
        // never while a task runs or after it: the folder shown is the one the
        // task worked on (the search can finish after Update was started)
        if (!target_ || busy_ || asking_ || waiting_ || hasCompleted_ || !(mode_ == 2 || mode_ == 4 || mode_ == 5) || fixedMode_ >= 0 || !prefetchDone_ ||
            savedPaths_.value(mode_).contains(QStringLiteral("target")) ||
            target_->text().trimmed() != defaultTarget(mode_))
            return false;
        for (const QString &candidate : prefetchOrder_) {
            const QJsonObject found = prefetched_.value(candidate);
            bool eligible = found.value(QStringLiteral("recognized")).toBool();
            if (mode_ == 2) eligible = eligible && found.value(QStringLiteral("compatibleVersion")).toBool();
            if (mode_ == 4) eligible = eligible && found.value(QStringLiteral("pendingRestore")).toBool() && found.value(QStringLiteral("validBackup")).toBool();
            if (!eligible) continue;
            const QString path = QDir::toNativeSeparators(candidate);
            if (target_->text().trimmed() == path) return false;
            const QSignalBlocker blocker(target_);
            target_->setText(path);
            return true;
        }
        return false;
    }

    void setMode(int id, bool force = false) {
        if (busy_ || waiting_ || (hasCompleted_ && !force)) return;
        const bool changed = id != mode_ || !pageBuilt_;
        if (pageBuilt_ && !force) savePageState();
        mode_ = id;
        taskButton_->setIcon(glyphIcon(currentModeInfo().glyph, theme_.tileInk, 20));
#ifdef Q_OS_WIN
        // a failed run left the taskbar button red; the new page starts clean
        if (taskbar_) setTaskbarProgress(0);
#endif
        for (TaskCard *tile : taskTiles_) tile->setChecked(tile->mode() == mode_);
        buildPage(changed || force);
        pageBuilt_ = true;
        autofillTarget();
        if (target_) refreshInspection();
    }

    void updateModeLabels() {
        const QString action = mode_ == 5 ? QStringLiteral("Desinstalar") :
                               mode_ == 4 ? QStringLiteral("Restaurar copia anterior") :
                               mode_ == 2 ? (isolated_ ? QStringLiteral("Actualizar instalación aislada") : QStringLiteral("Actualizar MO2 Revamped")) :
                               mode_ == 3 ? QStringLiteral("Copiar datos") : QStringLiteral("Instalar");
        // the offer of a failed uninstall belongs to it (see completeOperation)
        changedFiles_ = 0;
        actionButton_->setText(tr(action));
        actionButton_->setObjectName(mode_ == 5 ? QStringLiteral("dangerButton") : QStringLiteral("primaryButton"));
        repolish(actionButton_);
        setStatus(readyText(), QString());
    }

    QString readyText() const {
        // The uninstall card already says it is checking the installation.
        if (mode_ == 5 && (inspection_.isEmpty() || inspectProcess_ ||
                           (inspectTimer_ && inspectTimer_->isActive()))) return {};
        return tr(QStringLiteral("Listo. Revisa la carpeta seleccionada antes de continuar."));
    }

    void refreshInspectionFooter() {
        // A preview must not replace a validation wait, a failure or a task result.
        if (mode_ == 5 && !waiting_ && !busy_ && !hasCompleted_ &&
            statusLabel_->property("state").toString().isEmpty())
            statusLabel_->setText(readyText());
    }

    static void repolish(QWidget *widget) {
        widget->style()->unpolish(widget);
        widget->style()->polish(widget);
        widget->update();
    }

    void setStatus(const QString &text, const QString &state) {
        statusLabel_->setText(text);
        statusLabel_->setProperty("state", state);
        repolish(statusLabel_);
    }

    void addPathRow(QVBoxLayout *layout, const QString &label, QLineEdit **out, bool browse, const QString &stateKey) {
        auto *row = new QWidget;
        auto *rowLayout = new QVBoxLayout(row);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->setSpacing(6);
        auto *caption = new QLabel(label);
        caption->setObjectName(QStringLiteral("fieldLabel"));
        auto *controls = new QHBoxLayout;
        controls->setSpacing(8);
        auto *edit = new QLineEdit;
        edit->setClearButtonEnabled(!(fixedMode_ >= 0 && stateKey == QStringLiteral("target")));
        edit->setText(savedPaths_.value(mode_).value(stateKey, stateKey == QStringLiteral("target") ? defaultTarget(mode_) : QString()));
        caption->setBuddy(edit);
        controls->addWidget(edit, 1);
        if (browse) {
            auto *button = new QPushButton(tr(QStringLiteral("Examinar…")));
            button->setObjectName(QStringLiteral("secondaryButton"));
            button->setIcon(glyphIcon(QStringLiteral("folder"), theme_.tileInk, 18));
            button->setIconSize(QSize(18, 18));
            button->setMinimumWidth(122);
            button->setCursor(Qt::PointingHandCursor);
            controls->addWidget(button);
            connect(button, &QPushButton::clicked, this, [this, edit] {
                const QString current = edit->text().trimmed();
                const QString start = !current.isEmpty() && QDir(current).exists() ? current
                                    : !current.isEmpty() && QDir(QFileInfo(current).absolutePath()).exists() ? QFileInfo(current).absolutePath()
                                    : QDir::homePath();
                const QString path = QFileDialog::getExistingDirectory(this, tr(QStringLiteral("Selecciona una carpeta")), start,
                                                                       QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
                if (!path.isEmpty()) edit->setText(QDir::toNativeSeparators(path));
            });
        }
        rowLayout->addWidget(caption);
        rowLayout->addLayout(controls);
        layout->addWidget(row);
        *out = edit;
        if (stateKey == QStringLiteral("target")) connect(edit, &QLineEdit::textChanged, this, [this] { scheduleInspect(); });
        if (stateKey == QStringLiteral("sourceInstall")) connect(edit, &QLineEdit::textChanged, this, [this, edit] {
            if (sourceData_ && QFileInfo(QDir(edit->text().trimmed()).filePath(QStringLiteral("ModOrganizer.ini"))).isFile())
                sourceData_->setText(edit->text().trimmed());
        });
    }

    QCheckBox *addCheck(ChecksLayout *layout, const QString &key, const QString &label, bool fallback, int span = 1) {
        auto *check = new SetupCheckBox(tr(label));
        check->setCursor(Qt::PointingHandCursor);
        const auto saved = savedChecks_.value(mode_);
        check->setChecked(saved.contains(key) ? saved.value(key) : fallback);
        layout->add(check, span);
        checks_.insert(key, check);
        return check;
    }

    ChecksLayout *newGrid(QVBoxLayout *parent) {
        auto *gridWidget = new QWidget;
        auto *grid = new ChecksLayout(gridWidget);
        grid->setContentsMargins(0, 2, 0, 0);
        parent->addWidget(gridWidget);
        return grid;
    }

    // what a new installation (or an update) does once it is in place
    void addAfterInstallChecks(QVBoxLayout *layout, ChecksLayout *grid, bool forceClose) {
        addCheck(grid, QStringLiteral("startMenu"), QStringLiteral("Acceso en menú Inicio"), true);
        addCheck(grid, QStringLiteral("desktop"), QStringLiteral("Acceso en escritorio"), false);
        addCheck(grid, QStringLiteral("launch"), QStringLiteral("Abrir MO2 al terminar"), true);
        // off until the engine says nothing else (alive) opens the links
        QCheckBox *nxm = addCheck(grid, QStringLiteral("nxm"), QStringLiteral("Abrir los enlaces de Nexus (nxm://) con este MO2"), false, 2);
        connect(nxm, &QCheckBox::clicked, this, [this] { nxmTouched_ = true; });
        addCheck(grid, QStringLiteral("closeWhenDone"), QStringLiteral("Cerrar el instalador al terminar"), false);
        if (forceClose)
            addCheck(grid, QStringLiteral("forceClose"), mode_ == 3 ? QStringLiteral("Forzar el cierre del MO2 de origen si sigue abierto")
                                                                    : QStringLiteral("Forzar el cierre de MO2 en esta carpeta si sigue abierto"),
                     false, 3);
        nxmNote_ = noteLabel(QString());
        nxmNote_->hide();
        layout->addWidget(nxmNote_);
    }

    // At 640 x 296 keep the whole destination row above the footer.
    // Leave the text, controls and scrolling intact, including after a resize.
    static constexpr int ShortWindowHeight = 400;
    void updatePageSpacing() {
        const bool tight = height() < ShortWindowHeight;
        reducedSpacing_ = tight;
        headerLayout_->setContentsMargins(0, 0, 0, tight ? 4 : 14);
        footerLayout_->setContentsMargins(0, tight ? 4 : 12, 0, 0);
        pageLayout_->setSpacing(tight ? 6 : 12);
        const int heroPadding = tight ? 6 : 16;
        heroLayout_->setContentsMargins(18, heroPadding, 18, heroPadding);
        locationCard_->layout()->setContentsMargins(18, tight ? 6 : 15, 18, tight ? 6 : 16);
        locationCard_->layout()->setSpacing(tight ? 6 : 10);
    }

    void buildPage(bool animate) {
        target_ = sourceInstall_ = sourceData_ = nullptr;
        appDataCheck_ = nullptr;
        keepDataRadio_ = removeAllRadio_ = nullptr;
        uninstallNote_ = keptNote_ = nxmNote_ = dataGroupLabel_ = nullptr;
        dataChoice_ = failureActions_ = nullptr;
        nxmTouched_ = false;
        checks_.clear();
        inspection_ = QJsonObject();
        auto *page = new QWidget;
        page->setObjectName(QStringLiteral("setupPage"));
        page->setAttribute(Qt::WA_StyledBackground, true);
        auto *pageLayout = pageLayout_ = new QVBoxLayout(page);
        pageLayout->setContentsMargins(0, 0, 8, 6);

        const ModeInfo info = currentModeInfo();
        QString title = tr(info.title);
        if (fixedMode_ == 5 && isolated_) title = tr(QStringLiteral("Desinstalar instalación aislada"));
        pageLayout->addWidget(heroCard(info, title));

        locationCard_ = card(tr(QStringLiteral("Ubicación")));
        auto *locationLayout = qobject_cast<QVBoxLayout *>(locationCard_->layout());
        if (mode_ == 0 || mode_ == 1) {
            addPathRow(locationLayout, tr(QStringLiteral("Carpeta de destino")), &target_, true, QStringLiteral("target"));
        } else if (mode_ == 2) {
            addPathRow(locationLayout, tr(QStringLiteral("Instalación MO2 Revamped que se actualizará")), &target_, true, QStringLiteral("target"));
        } else if (mode_ == 3) {
            addPathRow(locationLayout, tr(QStringLiteral("Instalación MO2 de origen")), &sourceInstall_, true, QStringLiteral("sourceInstall"));
            addPathRow(locationLayout, tr(QStringLiteral("Carpeta de datos del origen")), &sourceData_, true, QStringLiteral("sourceData"));
            addPathRow(locationLayout, tr(QStringLiteral("Nueva carpeta de destino")), &target_, true, QStringLiteral("target"));
        } else if (mode_ == 4) {
            addPathRow(locationLayout, tr(QStringLiteral("Instalación de MO2 Revamped con copia de seguridad")), &target_, fixedMode_ < 0, QStringLiteral("target"));
        } else {
            addPathRow(locationLayout, tr(QStringLiteral("Carpeta de instalación de MO2 Revamped")), &target_, fixedMode_ < 0, QStringLiteral("target"));
        }
        if (fixedMode_ >= 0 && target_) target_->setReadOnly(true);
        pageLayout->addWidget(locationCard_);

        optionsCard_ = card(tr(QStringLiteral("Opciones")));
        auto *optionsLayout = qobject_cast<QVBoxLayout *>(optionsCard_->layout());
        if (mode_ == 0 || mode_ == 1 || mode_ == 2) {
            if (mode_ == 2) optionsLayout->addWidget(noteLabel(tr(QStringLiteral("Se hace una copia antes de reemplazar archivos. Un plugin adicional puede reemplazarse si el paquete usa la misma ruta. Se conservan perfiles, mods, descargas y accesos directos. Marca los accesos que falten."))));
            ChecksLayout *grid = newGrid(optionsLayout);
            addAfterInstallChecks(optionsLayout, grid, mode_ == 2);
        } else if (mode_ == 3) {
            optionsLayout->addWidget(groupLabel(tr(QStringLiteral("Datos que se copiarán"))));
            ChecksLayout *data = newGrid(optionsLayout);
            addCheck(data, QStringLiteral("profiles"), QStringLiteral("Perfiles y partidas"), true);
            addCheck(data, QStringLiteral("mods"), QStringLiteral("Mods instalados"), true);
            addCheck(data, QStringLiteral("downloads"), QStringLiteral("Descargas"), true);
            addCheck(data, QStringLiteral("overwrite"), QStringLiteral("Overwrite"), true);
            addCheck(data, QStringLiteral("settings"), QStringLiteral("Preferencias MO2"), true);
            addCheck(data, QStringLiteral("categories"), QStringLiteral("Categorías y mapa Nexus"), true);
            optionsLayout->addSpacing(4);
            optionsLayout->addWidget(groupLabel(tr(QStringLiteral("Tras la instalación"))));
            ChecksLayout *after = newGrid(optionsLayout);
            addAfterInstallChecks(optionsLayout, after, true);
        } else if (mode_ == 4) {
            optionsLayout->addWidget(noteLabel(tr(QStringLiteral("Recupera la versión anterior guardada al actualizar. Mantiene perfiles, mods, descargas y cualquier archivo que haya cambiado después."))));
            ChecksLayout *grid = newGrid(optionsLayout);
            addCheck(grid, QStringLiteral("forceClose"), QStringLiteral("Forzar el cierre de MO2 en esta carpeta si sigue abierto"), false, 3);
            addCheck(grid, QStringLiteral("closeWhenDone"), QStringLiteral("Cerrar el instalador al terminar"), false, 3);
        } else {
            // what goes depends on the kind of installation, which the
            // engine's inspection tells (applyInspection fills this in)
            uninstallNote_ = noteLabel(tr(QStringLiteral("Comprobando la instalación…")));
            optionsLayout->addWidget(uninstallNote_);
            optionsLayout->addWidget(dataGroupLabel_ = groupLabel(tr(QStringLiteral("Tus datos"))));
            auto *choice = new QWidget;
            auto *choiceLayout = new QVBoxLayout(choice);
            choiceLayout->setContentsMargins(0, 2, 0, 0);
            choiceLayout->setSpacing(9);
            auto *group = new QButtonGroup(choice);
            keepDataRadio_ = new QRadioButton(tr(QStringLiteral("Conservar mis mods y datos")));
            removeAllRadio_ = new QRadioButton(tr(QStringLiteral("Quitar todo, también mis mods, datos y la carpeta")));
            removeAllRadio_->setProperty("danger", true);
            for (QRadioButton *radio : {keepDataRadio_, removeAllRadio_}) {
                radio->setCursor(Qt::PointingHandCursor);
                group->addButton(radio);
                choiceLayout->addWidget(radio);
            }
            const auto saved = savedChecks_.value(mode_);
            (saved.value(QStringLiteral("removeAll"), false) ? removeAllRadio_ : keepDataRadio_)->setChecked(true);
            optionsLayout->addWidget(dataChoice_ = choice);
            ChecksLayout *data = newGrid(optionsLayout);
            appDataCheck_ = addCheck(data, QStringLiteral("removeAppData"), QStringLiteral("Quitar también mis instancias, mods, descargas y ajustes"), false);
            appDataCheck_->setProperty("danger", true);
            connect(appDataCheck_, &QCheckBox::toggled, this, [this] {
                if (mode_ == 5 && uninstallNote_) applyInspection();
            });
            keptNote_ = noteLabel(QString());
            optionsLayout->addWidget(keptNote_);
            optionsLayout->addSpacing(4);
            optionsLayout->addWidget(groupLabel(tr(QStringLiteral("Al desinstalar"))));
            ChecksLayout *grid = newGrid(optionsLayout);
            addCheck(grid, QStringLiteral("forceClose"), QStringLiteral("Forzar el cierre de MO2 en esta carpeta si sigue abierto"), false, 3);
            addCheck(grid, QStringLiteral("closeWhenDone"), QStringLiteral("Cerrar el instalador al terminar"), false, 3);
            // nothing to choose until the folder's kind is known
            dataGroupLabel_->hide();
            dataChoice_->hide();
            appDataCheck_->hide();
            keptNote_->hide();
        }
        pageLayout->addWidget(optionsCard_);

        progressCard_ = card(tr(QStringLiteral("Estado")));
        auto *progressLayout = qobject_cast<QVBoxLayout *>(progressCard_->layout());
        progressStatus_ = new QLabel;
        progressStatus_->setObjectName(QStringLiteral("secondary"));
        progressStatus_->setWordWrap(true);
        progressLayout->addWidget(progressStatus_);
        progress_ = new QProgressBar;
        progress_->setRange(0, 1000);
        progress_->setValue(0);
        progress_->setTextVisible(false);
        progress_->setFixedHeight(4);
        progressLayout->addWidget(progress_);
        progressAnimation_ = new QPropertyAnimation(progress_, "value", progress_);
        progressAnimation_->setDuration(320);
        progressAnimation_->setEasingCurve(QEasingCurve::OutCubic);
        detailsButton_ = new QToolButton;
        detailsButton_->setObjectName(QStringLiteral("linkButton"));
        detailsButton_->setText(tr(QStringLiteral("Ver detalles")));
        detailsButton_->setCursor(Qt::PointingHandCursor);
        detailsButton_->setCheckable(true);
        progressLayout->addWidget(detailsButton_, 0, Qt::AlignLeft);
        log_ = new QPlainTextEdit;
        log_->setReadOnly(true);
        log_->setMaximumBlockCount(400);
        log_->setMinimumHeight(110);
        log_->setMaximumHeight(170);
        log_->setPlaceholderText(tr(QStringLiteral("El proceso y los avisos aparecerán aquí.")));
        log_->hide();
        progressLayout->addWidget(log_);
        // after a failure: the detailed log and the folder the task worked on
        failureActions_ = new QWidget;
        auto *actions = new QHBoxLayout(failureActions_);
        actions->setContentsMargins(0, 4, 0, 0);
        actions->setSpacing(8);
        auto *openLog = new QPushButton(tr(QStringLiteral("Abrir el registro")));
        auto *openFolder = new QPushButton(tr(QStringLiteral("Abrir la carpeta")));
        for (QPushButton *button : {openLog, openFolder}) {
            button->setObjectName(QStringLiteral("secondaryButton"));
            button->setCursor(Qt::PointingHandCursor);
            actions->addWidget(button);
        }
        actions->addStretch();
        connect(openLog, &QPushButton::clicked, this, [this] {
            if (QFileInfo(logPath_).isFile()) openWithShell(logPath_);
            else openWithShell(logFolder());
        });
        connect(openFolder, &QPushButton::clicked, this, [this] {
            const QString folder = QDir::cleanPath(target_ ? target_->text().trimmed() : QString());
            openWithShell(!folder.isEmpty() && QDir(folder).exists() ? folder : logFolder());
        });
        failureActions_->hide();
        progressLayout->addWidget(failureActions_);
        connect(detailsButton_, &QToolButton::toggled, this, [this](bool on) {
            log_->setVisible(on);
            detailsButton_->setText(tr(on ? QStringLiteral("Ocultar detalles") : QStringLiteral("Ver detalles")));
            if (on) QTimer::singleShot(0, this, [this] { scroll_->ensureWidgetVisible(log_); });
        });
        progressCard_->hide();
        pageLayout->addWidget(progressCard_);
        pageLayout->addStretch();
        updatePageSpacing();

        QWidget *previous = scroll_->takeWidget();
        scroll_->setWidget(page);
        // A burst of changes should not keep blanking the entire page.
        // Count even the changes whose fade we skipped.
        const bool rapid = (previous && previous->graphicsEffect()) ||
                           (lastPageChange_.isValid() && lastPageChange_.elapsed() < PageFadeMs);
        lastPageChange_.start();
        if (previous) previous->deleteLater();
        if (animate && !rapid) fadeIn(page);
        updateModeLabels();
    }

    void applyStyle() {
        QString qss = QStringLiteral(
            "QWidget { font-family:'Segoe UI Variable Text','Segoe UI'; font-size:9pt; color:%1; }"
            "QMainWindow,QWidget#central,QWidget#qt_scrollarea_viewport,QWidget#setupPage { background:%2; }"
            "QFrame#header { background:transparent; border:none; border-bottom:1px solid %3; }"
            "QLabel#brandTitle { color:%4; font-size:16pt; font-weight:600; }"
            "QLabel#brandSub,QLabel#secondary { color:%5; }"
            "QLabel#sectionTitle { color:%4; font-size:10.5pt; font-weight:600; }"
            "QFrame#sidebar,QFrame#contentCard,QFrame#heroCard { background:%6; border:1px solid %3; border-radius:8px; }"
            "QFrame#heroCard { border-color:%3; }"
            "QLabel#heroTitle { color:%4; font-size:13pt; font-weight:600; }"
            "QLabel#cardTitle { color:%4; font-size:10.5pt; font-weight:600; }"
            "QLabel#groupLabel { color:%5; font-size:8pt; font-weight:600; letter-spacing:0.4px; text-transform:uppercase; }"
            "QLabel#fieldLabel { color:%4; font-weight:500; }"
            "QLabel#statusLabel { color:%5; }"
            "QLabel#statusLabel[state='success'] { color:%14; font-weight:600; }"
            "QLabel#statusLabel[state='error'] { color:%15; font-weight:600; }"
            "QLabel#statusLabel[state='busy'] { color:%1; }"
            "QLineEdit,QPlainTextEdit { background:%10; border:1px solid %3; border-bottom:1px solid %18; border-radius:4px; padding:7px 10px; selection-background-color:%11; selection-color:%17; }"
            "QLineEdit { min-height:22px; }"
            "QLineEdit:hover { background:%7; }"
            "QLineEdit:focus,QPlainTextEdit:focus { background:%10; border-bottom:2px solid %11; padding-bottom:6px; }"
            "QLineEdit:read-only { background:%2; color:%5; }"
            "QPlainTextEdit { font-family:'Cascadia Mono','Consolas'; font-size:8.5pt; }"
            "QPushButton { background:%6; border:1px solid %3; border-radius:4px; padding:8px 16px; min-height:20px; }"
            "QPushButton:hover { background:%7; }"
            "QPushButton:pressed { background:%8; }"
            "QPushButton:disabled { color:%5; background:%2; border-color:%3; }"
            "QPushButton:focus { border-color:%11; }"
            "QPushButton#primaryButton { background:%11; color:%17; border:1px solid %11; font-weight:600; }"
            "QPushButton#primaryButton:hover { background:%12; border-color:%12; }"
            "QPushButton#primaryButton:pressed { background:%11; }"
            "QPushButton#primaryButton:disabled,QPushButton#dangerButton:disabled { background:%3; color:%5; border-color:%3; }"
            "QPushButton#dangerButton { background:%15; color:white; border:1px solid %15; font-weight:600; }"
            "QPushButton#dangerButton:hover { background:%16; border-color:%16; }"
            "QPushButton#languageBox { text-align:left; background:%6; border:1px solid %3; border-radius:4px; padding:4px 34px 4px 10px; font-weight:500; }"
            "QPushButton#languageBox:hover { background:%7; }"
            "QPushButton#languageBox:pressed { background:%8; }"
            "QPushButton#languageBox::menu-indicator { image:none; width:0; }"
            "QMenu#languageMenu { background:%6; border:1px solid %3; border-radius:8px; padding:4px; }"
            "QMenu#languageMenu::item { background:transparent; color:%1; padding:8px 14px 8px 32px; margin:1px 0; border-radius:4px; }"
            "QMenu#languageMenu::item:selected { background:%7; color:%4; }"
            "QMenu#languageMenu::item:checked { background:%8; color:%4; font-weight:600; }"
            "QMenu#languageMenu::indicator { width:14px; height:14px; left:10px; }"
            "QToolButton#linkButton { background:transparent; border:none; color:%11; padding:0; font-weight:600; }"
            "QToolButton#linkButton:hover { color:%12; text-decoration:underline; }"
            "QCheckBox { spacing:9px; min-height:22px; }"
            "QCheckBox:disabled { color:%5; }"
            "QCheckBox::indicator { width:18px; height:18px; border:1px solid %18; border-radius:4px; background:%10; }"
            "QCheckBox::indicator:hover { border-color:%11; }"
            "QCheckBox::indicator:checked { background:%11; border-color:%11; }"
            "QCheckBox[danger='true']::indicator:checked { background:%15; border-color:%15; }"
            "QCheckBox::indicator:disabled { background:%2; border-color:%3; }"
            "QRadioButton { spacing:9px; min-height:22px; }"
            "QRadioButton:disabled { color:%5; }"
            "QRadioButton::indicator { width:18px; height:18px; border:1px solid %18; border-radius:10px; background:%10; }"
            "QRadioButton::indicator:hover { border-color:%11; }"
            "QRadioButton::indicator:checked { width:10px; height:10px; border:5px solid %11; border-radius:10px; background:%17; }"
            "QRadioButton[danger='true']::indicator:checked { border-color:%15; background:white; }"
            "QRadioButton::indicator:disabled { background:%2; border-color:%3; }"
            "QProgressBar { background:%3; border:none; border-radius:2px; max-height:4px; }"
            "QProgressBar::chunk { border-radius:2px; background:%11; }"
            "QScrollBar:vertical { background:transparent; width:10px; margin:2px 0; }"
            "QScrollBar::handle:vertical { background:%13; min-height:30px; border-radius:3px; margin:0 3px; }"
            "QScrollBar::handle:vertical:hover { background:%18; }"
            "QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical { height:0; }"
            "QScrollBar::add-page:vertical,QScrollBar::sub-page:vertical { background:transparent; }"
            "QFrame#footer { background:transparent; border:none; border-top:1px solid %3; }"
            "QMessageBox { background:%2; } QMessageBox QLabel { color:%1; }"
            "QToolTip { background:%6; color:%1; border:1px solid %3; border-radius:4px; padding:4px 6px; }"
        );
        const QColor strongBorder = mix(theme_.border, theme_.muted, 0.35);
        const QString colors[] = {theme_.text.name(), theme_.page.name(), theme_.border.name(), theme_.heading.name(),
                                  theme_.muted.name(), theme_.surface.name(), theme_.hover.name(), theme_.selected.name(),
                                  theme_.accent.name(), theme_.input.name(), theme_.accent.name(), theme_.accentHover.name(),
                                  strongBorder.name(), theme_.success.name(), theme_.danger.name(), theme_.dangerHover.name(),
                                  theme_.accentFg.name(), theme_.fieldBottom.name()};
        for (int i = 18; i >= 1; --i) qss.replace(QStringLiteral("%") + QString::number(i), colors[i - 1]);
        if (mo2r::wine::nativeWine() && !mo2r::wine::notoSans().isEmpty())
            qss.replace(QStringLiteral("'Segoe UI Variable Text','Segoe UI'"),
                        QStringLiteral("'Noto Sans','Segoe UI Variable Text','Segoe UI'"));
        setStyleSheet(qss);
        QPalette p = palette();
        p.setColor(QPalette::Window, theme_.page); p.setColor(QPalette::WindowText, theme_.text);
        p.setColor(QPalette::Base, theme_.input); p.setColor(QPalette::Text, theme_.text);
        p.setColor(QPalette::Button, theme_.surface); p.setColor(QPalette::ButtonText, theme_.text);
        p.setColor(QPalette::Highlight, theme_.accent); p.setColor(QPalette::HighlightedText, theme_.accentFg);
        p.setColor(QPalette::PlaceholderText, theme_.muted);
        setPalette(p);
    }

    bool retryingChangedFiles() const {
        return mode_ == 5 && changedFiles_ > 0 && target_ &&
            QDir::cleanPath(target_->text().trimmed()) == changedTarget_;
    }

    void scheduleInspect() {
        // A retry only belongs to the folder for which it was offered.
        if (mode_ == 5 && changedFiles_ > 0 && !retryingChangedFiles()) {
            changedFiles_ = 0;
            if (dataChoice_) dataChoice_->setEnabled(true);
            actionButton_->setText(tr(QStringLiteral("Desinstalar")));
        }
        if (!inspectTimer_) {
            inspectTimer_ = new QTimer(this);
            inspectTimer_->setSingleShot(true);
            connect(inspectTimer_, &QTimer::timeout, this, [this] { refreshInspection(); });
        }
        inspectTimer_->start(300);
        refreshInspectionFooter();
    }

    void cancelInspection() {
        if (inspectTimer_) inspectTimer_->stop();
        if (inspectProcess_) {
            QProcess *stale = inspectProcess_;
            inspectProcess_ = nullptr;
            stale->disconnect();
            connect(stale, &QProcess::finished, stale, &QObject::deleteLater);
            if (stale->state() == QProcess::NotRunning) stale->deleteLater();
            else stale->kill();
        }
        if (!inspectFolder_.isEmpty()) QDir(inspectFolder_).removeRecursively();
        inspectFolder_.clear();
    }

    // Asynchronous so typing a path never freezes the window.
    void refreshInspection() {
        if (!target_ || busy_) return;
        cancelInspection();
        inspectFolder_ = QFileInfo(tempFile(QStringLiteral("inspect-%1/result.json"))).absolutePath();
        const QString output = QDir(inspectFolder_).filePath(QStringLiteral("result.json"));
        const QString inspected = target_->text().trimmed();
        inspectProcess_ = new QProcess(this);
        refreshInspectionFooter();
        connect(inspectProcess_, &QProcess::finished, this, [this, output, inspected] {
            QJsonObject result;
            QFile file(output);
            if (file.open(QIODevice::ReadOnly)) result = QJsonDocument::fromJson(file.readAll()).object();
            file.close();
            QDir(inspectFolder_).removeRecursively();
            inspectFolder_.clear();
            inspectProcess_->deleteLater();
            inspectProcess_ = nullptr;
            if (!target_ || target_->text().trimmed() != inspected) return;
            inspection_ = result;
            applyInspection();
        });
        startHost(inspectProcess_, {QStringLiteral("--inspect"), inspected, output, language_});
    }

    QString inspectionKind() const { return inspection_.value(QStringLiteral("kind")).toString(); }

    static QStringList stringList(const QJsonValue &value) {
        QStringList list;
        for (const QJsonValue &item : value.toArray())
            if (!item.toString().isEmpty()) list << QDir::toNativeSeparators(item.toString());
        return list;
    }

    // the custom folders outside what an uninstall removes, one per line
    QString externalFoldersText() const {
        const QStringList external = stringList(inspection_.value(QStringLiteral("externalFolders")));
        if (external.isEmpty()) return QString();
        QStringList shown = external.mid(0, 6);
        if (external.size() > shown.size()) shown << QStringLiteral("…");
        return tr(QStringLiteral("Estas carpetas de tus instancias están fuera y nunca se tocan:")) + QStringLiteral("\n") + shown.join(QStringLiteral("\n"));
    }

    void applyNxmDefault() {
        QCheckBox *nxm = checks_.value(QStringLiteral("nxm"), nullptr);
        if (!nxm) return;
        const QString handler = QDir::toNativeSeparators(inspection_.value(QStringLiteral("nxmHandler")).toString());
        const bool foreign = inspection_.value(QStringLiteral("nxmHandlerLive")).toBool() &&
                             !inspection_.value(QStringLiteral("nxmHandlerHere")).toBool() && !handler.isEmpty();
        // a link handler that works (another MO2, Vortex) stays unless the
        // user, seeing which one, asks for this one; the engine checks again
        if (!nxmTouched_ && !savedChecks_.value(mode_).contains(QStringLiteral("nxm"))) nxm->setChecked(!foreign);
        if (nxmNote_) {
            nxmNote_->setText(tr(QStringLiteral("Los enlaces de Nexus se abren ahora con: ")) + handler);
            nxmNote_->setVisible(foreign);
        }
    }

    void applyInspection() {
        if (mode_ != 5) {
            if (mode_ != 4 && !inspection_.isEmpty()) applyNxmDefault();
            return;
        }
        if (!uninstallNote_) return;
        refreshInspectionFooter();
        const QString kind = inspectionKind();
        const bool recognized = inspection_.value(QStringLiteral("recognized")).toBool();
        const bool standard = kind == QStringLiteral("standard");
        const bool known = recognized && !kind.isEmpty();
        const QString target = target_ ? QDir::toNativeSeparators(QDir::cleanPath(target_->text().trimmed())) : QString();
        if (inspection_.isEmpty()) uninstallNote_->setText(tr(QStringLiteral("Comprobando la instalación…")));
        else if (!known) uninstallNote_->setText(tr(QStringLiteral("Esta carpeta no contiene una instalación reconocida de MO2 Revamped.")));
        else if (standard) {
            QString text = tr(QStringLiteral("Instalación estándar: se quitan MO2 Revamped y lo que MO2 creó en su carpeta ({0}); la carpeta también se quita si no queda nada más en ella. Tus instancias, mods, descargas y ajustes están en {1} y se conservan."));
            text.replace(QStringLiteral("{0}"), target);
            text.replace(QStringLiteral("{1}"), QDir::toNativeSeparators(inspection_.value(QStringLiteral("globalDataPath")).toString()));
            uninstallNote_->setText(text);
        } else {
            uninstallNote_->setText(tr(kind == QStringLiteral("isolated")
                ? QStringLiteral("Instalación aislada de Elden Ring y Nightreign: sus perfiles, mods, descargas y partidas compartidas están dentro de su carpeta. Se quitan siempre el programa y lo que MO2 crea al usarse (registros, cachés, volcados).")
                : QStringLiteral("Instalación portable: sus perfiles, mods, descargas y ajustes están dentro de su carpeta. Se quitan siempre el programa y lo que MO2 crea al usarse (registros, cachés, volcados).")));
        }
        if (dataGroupLabel_) dataGroupLabel_->setVisible(known);
        const bool retry = retryingChangedFiles();
        if (dataChoice_) {
            if (retry && keepDataRadio_) keepDataRadio_->setChecked(true);
            dataChoice_->setEnabled(!retry);
            dataChoice_->setVisible(known && !standard);
        }
        if (removeAllRadio_)
            removeAllRadio_->setText(tr(inspection_.value(QStringLiteral("hasBackupDirectory")).toBool()
                ? QStringLiteral("Quitar todo, también mis mods, datos, la carpeta y la copia previa")
                : QStringLiteral("Quitar todo, también mis mods, datos y la carpeta")));
        // the instances in AppData are shared by every standard installation
        // and belong to the account the setup runs as: removing them is only
        // offered when this is the last one and that account is the user's
        const QStringList others = stringList(inspection_.value(QStringLiteral("otherStandardInstalls")));
        const bool otherAccount = inspection_.value(QStringLiteral("globalDataOtherAccount")).toBool();
        const bool dataRemovable = standard && others.isEmpty() && !otherAccount && !retry;
        if (appDataCheck_) {
            appDataCheck_->setVisible(known && standard);
            if (!dataRemovable) appDataCheck_->setChecked(false);
            appDataCheck_->setEnabled(dataRemovable && !busy_ && !waiting_ && !hasCompleted_);
            if (known && dataRemovable && appDataCheck_->isChecked()) {
                uninstallNote_->setText(tr(QStringLiteral("Se desinstalará esta instalación de MO2 Revamped:")) +
                    QStringLiteral("\n") + target + QStringLiteral("\n") +
                    appDataCheck_->text() + QStringLiteral("\n") +
                    QDir::toNativeSeparators(inspection_.value(QStringLiteral("globalDataPath")).toString()));
            }
        }
        if (keptNote_) {
            QStringList lines;
            if (standard && !others.isEmpty())
                lines << tr(QStringLiteral("Tus instancias no se pueden quitar desde aquí: las comparten estas otras instalaciones estándar, que seguirían usándolas: ")) + others.join(QStringLiteral(", "));
            if (standard && otherAccount)
                lines << tr(QStringLiteral("Tus instancias no se pueden quitar desde aquí: el instalador se ejecuta con otra cuenta y solo vería las de esa cuenta."));
            const QStringList inside = stringList(inspection_.value(QStringLiteral("instanceFoldersInside")));
            if (standard && !inside.isEmpty())
                lines << tr(QStringLiteral("Dentro de la carpeta hay instancias que se conservan, salvo que marques la casilla de arriba: ")) + inside.join(QStringLiteral(", "));
            const QStringList unknown = stringList(inspection_.value(QStringLiteral("unknownEntries")));
            const bool wholeFolderPossible = !standard && inspection_.value(QStringLiteral("targetWasEmpty")).toBool();
            if (!unknown.isEmpty())
                lines << tr(wholeFolderPossible
                    ? QStringLiteral("No es de MO2 y se conserva, salvo si eliges «Quitar todo» (la carpeta estaba vacía cuando se instaló MO2): ")
                    : QStringLiteral("No es de MO2 y siempre se conserva (por eso la carpeta se mantiene): ")) + unknown.mid(0, 12).join(QStringLiteral(", ")) +
                         (unknown.size() > 12 ? QStringLiteral(", …") : QString());
            const QString external = externalFoldersText();
            if (!external.isEmpty()) lines << external;
            keptNote_->setText(lines.join(QStringLiteral("\n\n")));
            keptNote_->setVisible(known && !lines.isEmpty());
        }
    }

    bool pathsOverlap(QString left, QString right) const {
        // cleanPath() always yields '/' separators.
        left = QDir::cleanPath(QFileInfo(left).absoluteFilePath());
        right = QDir::cleanPath(QFileInfo(right).absoluteFilePath());
        const auto within = [](const QString &a, const QString &b) {
            const QString prefix = b.endsWith(QLatin1Char('/')) ? b : b + QLatin1Char('/');
            return a.compare(b, Qt::CaseInsensitive) == 0 || a.startsWith(prefix, Qt::CaseInsensitive);
        };
        return within(left, right) || within(right, left);
    }

    static bool isWithin(const QString &path, const QString &folder) {
        if (path.isEmpty() || folder.isEmpty()) return false;
        const QString a = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
        const QString b = QDir::cleanPath(QFileInfo(folder).absoluteFilePath());
        const QString prefix = b.endsWith(QLatin1Char('/')) ? b : b + QLatin1Char('/');
        return a.compare(b, Qt::CaseInsensitive) == 0 || a.startsWith(prefix, Qt::CaseInsensitive);
    }

    // Program Files only lets administrators write, and MO2 writes beside
    // itself (logs, plugin settings, a portable copy's mods)
    static bool inProgramFiles(const QString &target) {
        for (const char *name : {"ProgramFiles", "ProgramFiles(x86)", "ProgramW6432"}) {
            const QString folder = qEnvironmentVariable(name);
            if (isWithin(target, folder)) return true;
        }
        return false;
    }

    // a folder OneDrive syncs (personal or work account): it may keep files
    // online only or lock them while it syncs, which games and usvfs don't take
    static bool inOneDrive(const QString &target) {
        for (const char *name : {"OneDrive", "OneDriveConsumer", "OneDriveCommercial"}) {
            const QString folder = qEnvironmentVariable(name);
            if (!folder.isEmpty() && isWithin(target, folder)) return true;
        }
        return false;
    }

    static QString logFolder() {
        // an elevated engine logs beside the folder this window runs from
        // (Program Files\MO2 Revamped Setup\Installer Logs); without elevation
        // it uses %TEMP%
        const QString beside = QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("../Installer Logs"));
        if (QDir(beside).exists()) return QDir::toNativeSeparators(QDir::cleanPath(beside));
        return QDir::toNativeSeparators(QDir::temp().filePath(QStringLiteral("MO2 Revamped/Installer Logs")));
    }

    // Checks the page before a task. The engine checks (Copy data's source
    // data, the installation for Update, Restore and Uninstall) run without
    // blocking the window; `done` gets the outcome, possibly later. Nothing on
    // the page can change meanwhile: the wait disables its inputs, and asking_
    // keeps the background search and a theme change from touching it.
    void validate(std::function<void(bool, const QJsonArray &)> finish) {
        // The approved paths belong to this validation only. A cancelled
        // confirmation or a second attempt cannot reuse an earlier answer.
        const auto done = [finish](bool valid) { finish(valid, {}); };
        reinstall_ = false;
        const QString target = target_ ? QDir::cleanPath(target_->text().trimmed()) : QString();
        // the root of a drive could be installed to but never uninstalled from
        if (target.isEmpty() || !QDir::isAbsolutePath(target) || target.size() < 3 || QDir(target).isRoot())
            return done(showError(tr(QStringLiteral("Falta la ubicación")), tr(QStringLiteral("Indica una carpeta válida."))));
        if (mode_ == 3) {
            // relative paths would be read against the working folder here and
            // in the elevated backend; only full paths are accepted (and sent)
            const QString source = QDir::cleanPath(sourceInstall_->text().trimmed());
            const QString data = QDir::cleanPath(sourceData_->text().trimmed());
            if (source.isEmpty() || !QDir::isAbsolutePath(source) || !QFileInfo(QDir(source).filePath(QStringLiteral("ModOrganizer.exe"))).isFile())
                return done(showError(tr(QStringLiteral("Origen no encontrado")), tr(QStringLiteral("Selecciona la carpeta de origen que contiene ModOrganizer.exe."))));
            if (data.isEmpty() || !QDir::isAbsolutePath(data) || !QDir(data).exists())
                return done(showError(tr(QStringLiteral("Datos de origen no válidos")), tr(QStringLiteral("Selecciona una carpeta de datos válida y marca al menos una categoría que exista."))));
            int mask = 0;
            const QStringList keys = {QStringLiteral("profiles"), QStringLiteral("mods"), QStringLiteral("downloads"),
                                      QStringLiteral("overwrite"), QStringLiteral("settings"), QStringLiteral("categories")};
            for (int i = 0; i < keys.size(); ++i) if (checks_.value(keys.at(i))->isChecked()) mask |= (1 << i);
            const QString output = tempFile(QStringLiteral("migration-%1.json"));
            setWaiting(true, tr(QStringLiteral("Comprobando los datos de origen…")));
            runHostAsync({QStringLiteral("--migration-data"), QDir::toNativeSeparators(data), QString::number(mask), output, language_}, output, 15000,
                         [this, target, source, data, done, finish](bool ok, const QJsonObject &check) {
                setWaiting(false);
                const auto invalid = [this, done, &check] {
                    const QString error = check.value(QStringLiteral("error")).toString();
                    done(showError(tr(QStringLiteral("Datos de origen no válidos")), error.isEmpty()
                        ? tr(QStringLiteral("Selecciona una carpeta de datos válida y marca al menos una categoría que exista."))
                        : error));
                };
                const QJsonValue locations = check.value(QStringLiteral("externalRoots"));
                if (!ok || !check.value(QStringLiteral("error")).toString().isEmpty() ||
                    !check.value(QStringLiteral("hasData")).toBool() || !locations.isArray())
                    return invalid();
                if (pathsOverlap(target, source) || pathsOverlap(target, data))
                    return done(showError(tr(QStringLiteral("Carpetas solapadas")), tr(QStringLiteral("El origen y el destino deben ser carpetas separadas."))));
                const QJsonArray roots = locations.toArray();
                for (const QJsonValue &item : roots) {
                    const QString path = item.toString();
                    if (!isMigrationFolder(path)) return invalid();
                    if (pathsOverlap(target, path))
                        return done(showError(tr(QStringLiteral("Carpetas solapadas")), tr(QStringLiteral("El origen y el destino deben ser carpetas separadas."))));
                }
                inspectThen(target, [this, target, roots, done, finish] {
                    if (!validateNewTarget(target) || !confirmMigrationRoots(roots)) return done(false);
                    finish(true, roots);
                });
            });
            return;
        }
        // a new installation too: whether the folder holds kept data and who
        // opens Nexus links now are the engine's answers, fresh
        if (mode_ == 0 || mode_ == 1) return inspectThen(target, [this, target, done] { done(validateNewTarget(target)); });
        // Update, Restore and Uninstall need what the engine knows of the folder
        const QString output = tempFile(QStringLiteral("inspect-%1.json"));
        setWaiting(true, tr(QStringLiteral("Comprobando la instalación…")));
        runHostAsync({QStringLiteral("--inspect"), target, output, language_}, output, 7000,
                     [this, done](bool, const QJsonObject &result) {
            setWaiting(false);
            inspection_ = result;
            applyInspection();
            done(validateInspection());
        });
    }

    // the engine's inspection of the folder, then `next`; the page waits meanwhile
    void inspectThen(const QString &target, std::function<void()> next) {
        const QString output = tempFile(QStringLiteral("inspect-%1.json"));
        setWaiting(true, tr(QStringLiteral("Comprobando la instalación…")));
        runHostAsync({QStringLiteral("--inspect"), target, output, language_}, output, 7000,
                     [this, next](bool, const QJsonObject &result) {
            setWaiting(false);
            inspection_ = result;
            applyInspection();
            next();
        });
    }

    // the folder a new installation (or Copy data) goes to
    bool validateNewTarget(const QString &target) {
        // the engine's refusals: names Windows doesn't allow, a network
        // path, a drive that isn't there, the Windows folder, the user's
        // and system's own folders
        const QString problem = inspection_.value(QStringLiteral("targetProblem")).toString();
        if (!problem.isEmpty())
            return showError(tr(QStringLiteral("Ubicación no válida")), problem);
        if (QFileInfo(target).exists() && !QFileInfo(target).isDir())
            return showError(tr(QStringLiteral("Ubicación no válida")), tr(QStringLiteral("La ruta indicada no es válida.")));
        if (QDir(target).exists()) {
            if (QFileInfo(QDir(target).filePath(QStringLiteral("ModOrganizer.exe"))).isFile())
                return showError(tr(QStringLiteral("La carpeta ya contiene MO2")), tr(QStringLiteral("Esta carpeta ya contiene MO2. Elige «Actualizar MO2 Revamped» si es una copia de Revamped, o usa otra carpeta.")));
            if (!QDir(target).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System).isEmpty()) {
                // the data an uninstall kept: MO2 is installed back next to it
                // (the engine's own test, which the installation repeats)
                if (mode_ == 0 && inspection_.value(QStringLiteral("keptData")).toBool()) {
                    reinstall_ = true;
                    return true;
                }
                return showError(tr(QStringLiteral("El destino no está vacío")), tr(QStringLiteral("El destino contiene archivos. Elige una carpeta vacía para evitar sobrescribirlos.")));
            }
        }
        if (inProgramFiles(target) &&
            !contentDialog(tr(QStringLiteral("Carpeta protegida por Windows")),
                           tr(QStringLiteral("En Program Files solo pueden escribir los administradores, y MO2 escribe junto a sí mismo: registros, ajustes de plugins y, en una copia portable, también los mods y perfiles. MO2 abierto sin permisos de administrador no podría guardarlos, y algunas herramientas y juegos fallarían. Te recomendamos una carpeta como C:\\MO2 Revamped.\n\n¿Instalar aquí de todos modos?")),
                           tr(QStringLiteral("Instalar aquí")), tr(QStringLiteral("Elegir otra carpeta")), false))
            return false;
        if (inOneDrive(target) &&
            !contentDialog(tr(QStringLiteral("Carpeta sincronizada con OneDrive")),
                           tr(QStringLiteral("OneDrive puede dejar los mods y los archivos de MO2 solo en la nube o bloquearlos mientras los sincroniza, y entonces los juegos y herramientas fallan o no ven los mods. Además subiría gigabytes de mods. Te recomendamos una carpeta fuera de OneDrive, como C:\\MO2 Revamped.\n\n¿Instalar aquí de todos modos?")),
                           tr(QStringLiteral("Instalar aquí")), tr(QStringLiteral("Elegir otra carpeta")), false))
            return false;
        return true;
    }

    // Update, Restore and Uninstall, once inspection_ holds the folder's state
    bool validateInspection() {
        // a half-done uninstall: only uninstalling again finishes it
        if (mode_ != 5 && inspection_.value(QStringLiteral("retryUninstall")).toBool())
            return showError(tr(QStringLiteral("Desinstalación sin terminar")),
                             tr(QStringLiteral("Una desinstalación anterior de esta carpeta no terminó. Elige «Desinstalar MO2 Revamped» para completarla.")));
        if (mode_ == 2) {
            if (!inspection_.value(QStringLiteral("recognized")).toBool())
                return showError(tr(QStringLiteral("Instalación no reconocida")), tr(QStringLiteral("La actualización solo se admite en una instalación identificada de MO2 Revamped. No se modificó la carpeta seleccionada.")));
            if (inspection_.value(QStringLiteral("downgrade")).toBool()) {
                QString body = tr(QStringLiteral("Esta carpeta tiene MO2 Revamped {0} y este instalador trae la versión {1}, que es anterior. Si continúas, se instalará la versión anterior encima; tus datos se conservan y «Restaurar copia anterior» puede devolverte a la {0}.\n\n¿Instalar la versión anterior?"));
                body.replace(QStringLiteral("{0}"), inspection_.value(QStringLiteral("installedVersion")).toString());
                body.replace(QStringLiteral("{1}"), inspection_.value(QStringLiteral("setupVersion")).toString());
                if (!contentDialog(tr(QStringLiteral("Versión anterior")), body, tr(QStringLiteral("Instalar la versión anterior")), tr(QStringLiteral("No")), false))
                    return false;
            }
        } else if (!inspection_.value(QStringLiteral("recognized")).toBool()) {
            return showError(tr(QStringLiteral("Instalación no reconocida")), tr(QStringLiteral("Selecciona una carpeta que contenga una instalación identificada de MO2 Revamped. Las instalaciones originales de MO2 no se modifican.")));
        } else if (mode_ == 4 && (!inspection_.value(QStringLiteral("pendingRestore")).toBool() || !inspection_.value(QStringLiteral("validBackup")).toBool())) {
            return showError(tr(QStringLiteral("Copia previa no encontrada")), tr(QStringLiteral("Esta instalación no tiene una copia previa válida. «Restaurar copia anterior» solo está disponible después de una actualización con copia de seguridad.")));
        }
        return true;
    }

    static bool isMigrationFolder(const QString &path) {
        // Require a canonical local drive path. Keep each location on its
        // own line, and never approve a different spelling than we display.
        if (path.size() < 4 || path.at(0).toUpper() < QLatin1Char('A') ||
            path.at(0).toUpper() > QLatin1Char('Z') || path.at(1) != QLatin1Char(':') ||
            path.at(2) != QLatin1Char('\\') || path.indexOf(QLatin1Char(':'), 2) >= 0 ||
            QDir::toNativeSeparators(QDir::cleanPath(QDir::fromNativeSeparators(path))) != path) return false;
        for (const QChar ch : path) {
            if (ch.category() == QChar::Other_Control || ch.category() == QChar::Separator_Line ||
                ch.category() == QChar::Separator_Paragraph) return false;
        }
        return true;
    }

    bool confirmMigrationRoots(const QJsonArray &roots) {
        if (roots.isEmpty()) return true;
        return contentDialog(tr(QStringLiteral("Carpetas externas")),
            tr(QStringLiteral("La configuración de origen usa estas carpetas fuera de la carpeta de datos que elegiste. Según tu selección, MO2 copiará su contenido o seguirá usándolo en su ubicación actual. Puedes volver para cambiar la selección.")),
            tr(QStringLiteral("Permitir")), tr(QStringLiteral("Volver")), false, stringList(roots));
    }

    // The content dialog of MO2 Revamped: a title, the text, and the buttons
    // side by side in a band; an empty rejectText leaves one button.
    bool contentDialog(const QString &title, const QString &body, const QString &acceptText,
                       const QString &rejectText, bool danger, const QStringList &folders = {}) {
        QDialog dialog(this);
        dialog.setObjectName(QStringLiteral("contentDialog"));
        dialog.setWindowTitle(title);
        dialog.setWindowFlag(Qt::WindowContextHelpButtonHint, false);
        dialog.setMinimumWidth(460);
        dialog.setMaximumWidth(640);
        dialog.setStyleSheet(styleSheet() + QStringLiteral(
            "QDialog#contentDialog { background:%1; }"
            "QLabel#contentTitle { color:%2; font-size:15pt; font-weight:600; }"
            "QLabel#contentText { color:%3; }"
            "QFrame#contentFooter { background:%4; border:none; border-top:1px solid %5; }")
            .arg(theme_.surface.name(), theme_.heading.name(), theme_.text.name(),
                 theme_.page.name(), theme_.border.name()));

        auto *layout = new QVBoxLayout(&dialog);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        auto *content = new QVBoxLayout;
        content->setContentsMargins(24, 20, 24, 24);
        content->setSpacing(8);
        auto *heading = new QLabel(title, &dialog);
        heading->setObjectName(QStringLiteral("contentTitle"));
        heading->setWordWrap(true);
        content->addWidget(heading);
        auto *text = new QLabel(body, &dialog);
        text->setObjectName(QStringLiteral("contentText"));
        text->setWordWrap(true);
        text->setTextFormat(Qt::PlainText);
        content->addWidget(text);
        if (!folders.isEmpty()) {
            auto *paths = new QPlainTextEdit(&dialog);
            paths->setObjectName(QStringLiteral("externalMigrationRoots"));
            paths->setAccessibleName(title);
            paths->setReadOnly(true);
            paths->setTabChangesFocus(true);
            paths->setLineWrapMode(QPlainTextEdit::NoWrap);
            paths->setPlainText(folders.join(QLatin1Char('\n')));
            paths->setFixedHeight(paths->fontMetrics().lineSpacing() * qBound(3, int(folders.size()), 8) +
                                  32 + paths->style()->pixelMetric(QStyle::PM_ScrollBarExtent));
            content->addWidget(paths);
        }
        layout->addLayout(content, 1);

        auto *footer = new QFrame(&dialog);
        footer->setObjectName(QStringLiteral("contentFooter"));
        auto *buttons = new QHBoxLayout(footer);
        buttons->setContentsMargins(24, 24, 24, 24);
        buttons->setSpacing(8);
        auto *accept = new QPushButton(acceptText, footer);
        accept->setObjectName(danger ? QStringLiteral("dangerButton") : QStringLiteral("primaryButton"));
        accept->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        accept->setAutoDefault(false);
        connect(accept, &QPushButton::clicked, &dialog, &QDialog::accept);
        buttons->addWidget(accept);
        if (rejectText.isEmpty()) {
            accept->setDefault(true);
        } else {
            auto *reject = new QPushButton(rejectText, footer);
            reject->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            connect(reject, &QPushButton::clicked, &dialog, &QDialog::reject);
            buttons->addWidget(reject);
            // Enter answers no, as this question always has
            reject->setDefault(true);
            reject->setFocus();
        }
        layout->addWidget(footer);
        return dialog.exec() == QDialog::Accepted;
    }

    bool showError(const QString &title, const QString &body) {
        contentDialog(title, body, tr(QStringLiteral("Cerrar")), QString(), false);
        return false;
    }

    QString selectedCategories() const {
        QStringList selected;
        if (checks_.value(QStringLiteral("profiles"))->isChecked()) selected << tr(QStringLiteral("perfiles"));
        if (checks_.value(QStringLiteral("mods"))->isChecked()) selected << tr(QStringLiteral("mods"));
        if (checks_.value(QStringLiteral("downloads"))->isChecked()) selected << tr(QStringLiteral("descargas"));
        if (checks_.value(QStringLiteral("overwrite"))->isChecked()) selected << tr(QStringLiteral("Overwrite"));
        if (checks_.value(QStringLiteral("settings"))->isChecked()) selected << tr(QStringLiteral("preferencias"));
        if (checks_.value(QStringLiteral("categories"))->isChecked()) selected << tr(QStringLiteral("categorías"));
        return selected.isEmpty() ? tr(QStringLiteral("ninguna")) : selected.join(QStringLiteral(", "));
    }

    bool isChecked(const QString &key) const { return checks_.contains(key) && checks_.value(key)->isChecked(); }

    // what a new installation, an update or Copy data will do, as a list
    // under the folder; empty for the other tasks
    QString installSummary() const {
        if (mode_ > 3) return QString();
        const QDir kept(QDir::cleanPath(target_->text().trimmed()));
        QString edition;
        if (mode_ == 1 || (mode_ == 2 && inspectionKind() == QStringLiteral("isolated")) ||
            (reinstall_ && QFileInfo(kept.filePath(QStringLiteral("eldenring-only.portable"))).isFile()))
            edition = tr(QStringLiteral("aislada para Elden Ring y Nightreign, con sus datos dentro de su carpeta"));
        else if (mode_ == 3 || (mode_ == 2 && inspectionKind() == QStringLiteral("portable")) ||
                 (reinstall_ && (QFileInfo(kept.filePath(QStringLiteral("portable.txt"))).isFile() || QFileInfo(kept.filePath(QStringLiteral("ModOrganizer.ini"))).isFile())))
            edition = tr(QStringLiteral("portable, con sus datos dentro de su carpeta"));
        else
            edition = tr(QStringLiteral("estándar, con tus instancias en AppData\\Local\\MO2 Revamped"));
        QStringList shortcuts;
        if (isChecked(QStringLiteral("startMenu"))) shortcuts << tr(QStringLiteral("menú Inicio"));
        if (isChecked(QStringLiteral("desktop"))) shortcuts << tr(QStringLiteral("escritorio"));
        QStringList after;
        if (isChecked(QStringLiteral("launch"))) after << tr(QStringLiteral("abrir MO2"));
        if (isChecked(QStringLiteral("closeWhenDone"))) after << tr(QStringLiteral("cerrar el instalador"));
        QStringList lines;
        lines << tr(QStringLiteral("• Edición: ")) + edition;
        if (mode_ == 2) {
            const QString installed = inspection_.value(QStringLiteral("installedVersion")).toString();
            const QString setup = inspection_.value(QStringLiteral("setupVersion")).toString();
            if (inspection_.value(QStringLiteral("sameVersion")).toBool())
                lines << tr(QStringLiteral("• Versión: ")) + setup + tr(QStringLiteral(" (la misma: se reinstalan sus archivos, como una reparación)"));
            else if (!installed.isEmpty() && !setup.isEmpty())
                lines << tr(QStringLiteral("• Versión: ")) + installed + QStringLiteral(" → ") + setup;
        }
        lines << tr(QStringLiteral("• Accesos directos: ")) + (shortcuts.isEmpty() ? tr(QStringLiteral("ninguno nuevo")) : shortcuts.join(QStringLiteral(", ")));
        lines << tr(QStringLiteral("• Enlaces de Nexus (nxm://): ")) + (isChecked(QStringLiteral("nxm")) ? tr(QStringLiteral("se abrirán con este MO2")) : tr(QStringLiteral("no cambian")));
        if (!after.isEmpty()) lines << tr(QStringLiteral("• Al terminar: ")) + after.join(QStringLiteral(", "));
        if (isChecked(QStringLiteral("forceClose"))) lines << tr(QStringLiteral("• Si MO2 sigue abierto, se cerrará; podrías perder cambios sin guardar."));
        return QStringLiteral("\n\n") + lines.join(QStringLiteral("\n"));
    }

    QString otherAccountNote() const {
        QString note;
        // what a new installation should know about its folder (the engine's
        // text, already in the setup's language)
        if (mode_ == 0 || mode_ == 1 || mode_ == 3) {
            for (const QJsonValue &warning : inspection_.value(QStringLiteral("targetWarnings")).toArray())
                if (!warning.toString().isEmpty()) note += tr(QStringLiteral("\n\nAviso: ")) + warning.toString();
        }
        const QString warning = inspection_.value(QStringLiteral("otherAccountWarning")).toString();
        return warning.isEmpty() ? note : note + QStringLiteral("\n\n") + warning;
    }

    bool confirm() {
        const QString target = QDir::toNativeSeparators(target_->text().trimmed());
        QString title;
        QString body;
        bool destructive = false;
        if (mode_ == 0 && reinstall_) {
            title = tr(QStringLiteral("Reinstalar sobre los datos conservados"));
            body = tr(QStringLiteral("Esta carpeta tiene los datos de una instalación anterior (perfiles, mods, ajustes). MO2 Revamped se instalará de nuevo junto a ellos, sin modificarlos:")) +
                   QStringLiteral("\n\n") + target + installSummary() + otherAccountNote() + tr(QStringLiteral("\n\n¿Continuar?"));
        } else if (mode_ == 0) {
            title = tr(QStringLiteral("Instalación nueva"));
            body = tr(QStringLiteral("MO2 Revamped se instalará en:")) + QStringLiteral("\n\n") + target + installSummary() + otherAccountNote() + tr(QStringLiteral("\n\n¿Continuar?"));
        } else if (mode_ == 1) {
            title = tr(QStringLiteral("Instalación portable solo para Elden Ring y Nightreign"));
            body = tr(QStringLiteral("La edición portable aislada de MO2 se instalará en:")) + QStringLiteral("\n\n") + target +
                   tr(QStringLiteral("\n\nSolo incluirá soporte para Elden Ring y Nightreign y no leerá ni modificará las instancias globales de otras copias de MO2.")) +
                   installSummary() + otherAccountNote() + tr(QStringLiteral("\n\n¿Continuar?"));
        } else if (mode_ == 2) {
            title = tr(isolated_ ? QStringLiteral("Actualizar instalación aislada") : QStringLiteral("Actualizar MO2 Revamped"));
            body = tr(QStringLiteral("Se actualizarán los archivos del programa en:")) + QStringLiteral("\n\n") + target +
                   tr(QStringLiteral("\n\nLos archivos previos se guardarán para poder restaurarlos.")) +
                   installSummary() + otherAccountNote() + tr(QStringLiteral("\n\n¿Continuar?"));
        } else if (mode_ == 3) {
            title = tr(QStringLiteral("Copiar datos"));
            body = tr(QStringLiteral("Se creará una instalación portable en:")) + QStringLiteral("\n\n") + target +
                   tr(QStringLiteral("\n\nEl origen se conservará. Categorías seleccionadas: ")) + selectedCategories() + QStringLiteral(".") +
                   installSummary() + otherAccountNote() + tr(QStringLiteral("\n\n¿Continuar?"));
        } else if (mode_ == 4) {
            title = tr(QStringLiteral("Restaurar copia anterior"));
            body = tr(QStringLiteral("Se recuperarán los archivos originales guardados para:")) + QStringLiteral("\n\n") + target;
            if (isChecked(QStringLiteral("forceClose")))
                body += tr(QStringLiteral("\n\nSi MO2 sigue abierto, se intentará cerrarlo y se forzará el cierre de esta instalación si no responde; podrías perder cambios sin guardar."));
            body += tr(QStringLiteral("\n\nSe quitarán los accesos directos que añadió la actualización. Los perfiles, mods, descargas y archivos modificados se conservarán. ¿Continuar?"));
        } else {
            title = tr(isolated_ ? QStringLiteral("Desinstalar instalación aislada") : QStringLiteral("Desinstalar MO2 Revamped"));
            body = tr(QStringLiteral("Se desinstalará esta instalación de MO2 Revamped:")) + QStringLiteral("\n\n") + target;
            const bool standard = inspectionKind() == QStringLiteral("standard");
            const bool removeData = standard && isChecked(QStringLiteral("removeAppData"));
            bool wholeFolder = false;
            if (standard) {
                if (removeData) {
                    destructive = true;
                    body += tr(QStringLiteral("\n\nSe quitarán el programa y lo que MO2 creó en su carpeta, y también las instancias portables y aisladas que MO2 creó dentro de ella."));
                    QString dataWarning = tr(QStringLiteral("\n\nSe borrará la carpeta global de MO2 Revamped:\n{0}\nIncluye todas las instancias globales y sus perfiles, mods, descargas y ajustes, y las partidas de Elden Ring y Nightreign guardadas en cada perfil. Las carpetas de partidas compartidas de Elden Ring y Nightreign y sus copias de seguridad se conservan en ella. Se comparte entre instalaciones no portables de Revamped. Las partidas de Steam no se tocan."));
                    dataWarning.replace(QStringLiteral("{0}"), QDir::toNativeSeparators(inspection_.value(QStringLiteral("globalDataPath")).toString()));
                    body += dataWarning;
                    const QStringList inside = stringList(inspection_.value(QStringLiteral("instanceFoldersInside")));
                    if (!inside.isEmpty()) body += QStringLiteral("\n\n") + inside.join(QStringLiteral("\n"));
                } else {
                    QString kept = tr(QStringLiteral("\n\nSe quitarán el programa y lo que MO2 creó en su carpeta (registros, cachés, ajustes de plugins); la carpeta se quita si no queda nada más en ella. Se conservan tus instancias, mods, descargas y ajustes de:\n{0}"));
                    kept.replace(QStringLiteral("{0}"), QDir::toNativeSeparators(inspection_.value(QStringLiteral("globalDataPath")).toString()));
                    body += kept;
                    const QStringList inside = stringList(inspection_.value(QStringLiteral("instanceFoldersInside")));
                    if (!inside.isEmpty())
                        body += tr(QStringLiteral("\n\nTambién se conservan estas carpetas de instancias dentro de la carpeta de instalación: ")) + inside.join(QStringLiteral(", "));
                }
            } else if (removeAllRadio_ && removeAllRadio_->isChecked()) {
                destructive = true;
                wholeFolder = inspection_.value(QStringLiteral("targetWasEmpty")).toBool();
                body += tr(wholeFolder
                    ? QStringLiteral("\n\nSe borrará todo lo que haya dentro de la carpeta seleccionada, incluidos perfiles, mods, descargas, ajustes y archivos añadidos, y después la carpeta y las que creó la instalación si quedan vacías. Las carpetas de partidas compartidas de Elden Ring y Nightreign y sus copias de seguridad se conservan donde están. Los datos fuera de esta ruta no se tocarán. Esta acción no se puede deshacer.")
                    : QStringLiteral("\n\nSe borrarán el programa y los datos de MO2 de la carpeta: perfiles, mods, descargas, overwrite y ajustes. Las carpetas de partidas compartidas de Elden Ring y Nightreign y sus copias de seguridad se conservan. La carpeta no estaba vacía cuando se instaló MO2 (o su registro es antiguo), así que lo que no es de MO2 se conserva. Esta acción no se puede deshacer."));
            } else {
                body += tr(QStringLiteral("\n\nSe quitarán los archivos del programa y lo que MO2 creó al usarse (registros, cachés, volcados de errores). Se conservan tus perfiles, mods, descargas, overwrite y ajustes en la carpeta; si no queda nada en ella, también se quita."));
            }
            const QStringList unknown = stringList(inspection_.value(QStringLiteral("unknownEntries")));
            // what the user added later goes too: named, before they say yes
            if (wholeFolder && !unknown.isEmpty())
                body += tr(QStringLiteral("\n\nTambién se borrará esto, que no es de MO2: ")) + unknown.mid(0, 12).join(QStringLiteral(", ")) +
                        (unknown.size() > 12 ? QStringLiteral(", …") : QString());
            if (!wholeFolder && !unknown.isEmpty())
                body += tr(QStringLiteral("\n\nSe conservan porque no son de MO2: ")) + unknown.mid(0, 12).join(QStringLiteral(", ")) +
                        (unknown.size() > 12 ? QStringLiteral(", …") : QString());
            const QString external = externalFoldersText();
            if (!external.isEmpty()) body += QStringLiteral("\n\n") + external;
            body += tr(QStringLiteral("\n\nTambién se quitan los accesos directos que abrían este MO2 (escritorio, menú Inicio y barra de tareas) y la asociación de enlaces nxm:// si apuntaba a esta carpeta."));
            if (isChecked(QStringLiteral("forceClose")))
                body += tr(QStringLiteral("\n\nSi MO2 sigue abierto, se intentará cerrarlo y se forzará el cierre de esta instalación si no responde; podrías perder cambios sin guardar."));
            body += otherAccountNote();
            body += tr(QStringLiteral("\n\n¿Continuar?"));
        }
        return contentDialog(title, body, tr(QStringLiteral("Sí")), tr(QStringLiteral("No")), destructive);
    }

    void beginOperation() {
        if (busy_ || asking_ || waiting_ || hasCompleted_ || !target_) return;
        // the question boxes and the engine checks let events run: the
        // background search must not swap the folder (or a theme change
        // rebuild the page) under them, or the backend would get another
        // folder than the one confirmed
        // Validation obtains its own inspection. A pending preview could
        // otherwise change the options inside the confirmation event loop.
        cancelInspection();
        asking_ = true;
        // after an uninstall that kept changed program files, the button offers
        // to remove them too: asked on its own, with how many
        const bool changed = retryingChangedFiles();
        validate([this, changed](bool valid, const QJsonArray &approvedMigrationRoots) {
            const bool confirmed = valid && (changed ? confirmChangedFiles() : confirm());
            asking_ = false;
            removeChanged_ = confirmed && changed;
            if (confirmed) startOperation(approvedMigrationRoots);
        });
    }

    bool confirmChangedFiles() {
        QString context = QDir::toNativeSeparators(changedTarget_);
        if (isChecked(QStringLiteral("forceClose")))
            context += tr(QStringLiteral("\n\nSi MO2 sigue abierto, se intentará cerrarlo y se forzará el cierre de esta instalación si no responde; podrías perder cambios sin guardar."));
        context += QStringLiteral("\n\n");
        if (changedFiles_ == 1)
            return contentDialog(tr(QStringLiteral("Archivos del programa modificados")),
                                 context + tr(QStringLiteral("1 archivo del programa de esta instalación cambió después de instalarse (por ejemplo, porque se copió encima otra compilación), así que se conservó. Si continúas, también se quitará; antes se guarda una copia en %LOCALAPPDATA%\\MO2 Revamped Installer\\removed-files.\n\nTus perfiles, mods, descargas, overwrite, ajustes y partidas no se tocan, ni ningún archivo que no instalara el instalador.\n\n¿Quitarlo?")),
                                 tr(QStringLiteral("Quitarlo")), tr(QStringLiteral("No")), true);
        QString body = tr(QStringLiteral("{0} archivos del programa de esta instalación cambiaron después de instalarse (por ejemplo, porque se copiaron encima otras compilaciones), así que se conservaron. Si continúas, también se quitarán; antes se guarda una copia de cada uno en %LOCALAPPDATA%\\MO2 Revamped Installer\\removed-files.\n\nTus perfiles, mods, descargas, overwrite, ajustes y partidas no se tocan, ni ningún archivo que no instalara el instalador.\n\n¿Quitarlos?"));
        body.replace(QStringLiteral("{0}"), QString::number(changedFiles_));
        return contentDialog(tr(QStringLiteral("Archivos del programa modificados")), context + body,
                             tr(QStringLiteral("Quitarlos")), tr(QStringLiteral("No")), true);
    }

    void startOperation(const QJsonArray &approvedMigrationRoots) {
        savePageState();
        if (!jobDirectory_.isEmpty()) QDir(jobDirectory_).removeRecursively();
        jobDirectory_ = QFileInfo(tempFile(QStringLiteral("job-%1/request.json"))).absolutePath();
        requestPath_ = QDir(jobDirectory_).filePath(QStringLiteral("request.json"));
        eventsPath_ = QDir(jobDirectory_).filePath(QStringLiteral("events.jsonl"));
        resultPath_ = QDir(jobDirectory_).filePath(QStringLiteral("result.json"));
        QFile events(eventsPath_);
        if (!events.open(QIODevice::WriteOnly)) { showError(tr(QStringLiteral("Estado")), events.errorString()); return; }
        events.close();

        QJsonObject request;
        // a reinstall keeps the kind of copy it was: isolated, portable or standard
        const QDir kept(QDir::cleanPath(target_->text().trimmed()));
        const bool keptIsolated = reinstall_ && QFileInfo(kept.filePath(QStringLiteral("eldenring-only.portable"))).isFile();
        const bool keptPortable = reinstall_ && (keptIsolated || QFileInfo(kept.filePath(QStringLiteral("portable.txt"))).isFile() ||
                                                 QFileInfo(kept.filePath(QStringLiteral("ModOrganizer.ini"))).isFile());
        request.insert(QStringLiteral("Mode"), keptIsolated ? 1 : mode_);
        request.insert(QStringLiteral("InstanceKind"), (mode_ == 1 || mode_ == 3 || keptPortable) ? 0 : 1);
        request.insert(QStringLiteral("ReinstallOverKeptData"), reinstall_);
        request.insert(QStringLiteral("TargetDirectory"), QDir::toNativeSeparators(QDir::cleanPath(target_->text().trimmed())));
        request.insert(QStringLiteral("SourceInstallDirectory"), sourceInstall_ ? QDir::toNativeSeparators(QDir::cleanPath(sourceInstall_->text().trimmed())) : QString());
        request.insert(QStringLiteral("SourceDataDirectory"), sourceData_ ? QDir::toNativeSeparators(QDir::cleanPath(sourceData_->text().trimmed())) : QString());
        if (mode_ == 3)
            request.insert(QStringLiteral("ApprovedMigrationRoots"), approvedMigrationRoots);
        const auto checked = [this](const QString &key) { return checks_.contains(key) && checks_.value(key)->isChecked(); };
        request.insert(QStringLiteral("CopyProfiles"), checked(QStringLiteral("profiles")));
        request.insert(QStringLiteral("CopyMods"), checked(QStringLiteral("mods")));
        request.insert(QStringLiteral("CopyDownloads"), checked(QStringLiteral("downloads")));
        request.insert(QStringLiteral("CopyOverwrite"), checked(QStringLiteral("overwrite")));
        request.insert(QStringLiteral("CopySettings"), checked(QStringLiteral("settings")));
        request.insert(QStringLiteral("CopyCategories"), checked(QStringLiteral("categories")));
        request.insert(QStringLiteral("StartMenuShortcut"), checked(QStringLiteral("startMenu")));
        request.insert(QStringLiteral("DesktopShortcut"), checked(QStringLiteral("desktop")));
        request.insert(QStringLiteral("LaunchWhenDone"), checked(QStringLiteral("launch")));
        request.insert(QStringLiteral("RegisterNxmHandler"), checked(QStringLiteral("nxm")));
        // the handler the note named: the engine replaces that one, no other
        if (checked(QStringLiteral("nxm")) && inspection_.value(QStringLiteral("nxmHandlerLive")).toBool())
            request.insert(QStringLiteral("NxmHandlerToReplace"), inspection_.value(QStringLiteral("nxmHandler")).toString());
        request.insert(QStringLiteral("ForceCloseMo2"), checked(QStringLiteral("forceClose")));
        // a standard installation's data is in AppData (the engine also
        // takes the instance folders MO2 created inside the installation);
        // a portable or isolated copy's data is in its folder
        bool removeAll = false, removeAppData = false;
        // The modified-files confirmation expressly preserves user data.
        // Never carry over a deletion choice from the initial uninstall.
        if (mode_ == 5 && !removeChanged_) {
            if (inspectionKind() == QStringLiteral("standard")) removeAppData = checked(QStringLiteral("removeAppData"));
            else removeAll = removeAllRadio_ && removeAllRadio_->isChecked();
        }
        request.insert(QStringLiteral("RemoveAllRemainingContents"), removeAll);
        request.insert(QStringLiteral("RemoveRevampedAppData"), removeAppData);
        request.insert(QStringLiteral("RemoveModifiedProgramFiles"), mode_ == 5 && removeChanged_);
        removeChanged_ = false;
        closeWhenDone_ = checked(QStringLiteral("closeWhenDone"));
        logPath_.clear();
        const QByteArray approved = QJsonDocument(request).toJson(QJsonDocument::Compact);
        QSaveFile requestFile(requestPath_);
        if (!requestFile.open(QIODevice::WriteOnly) ||
            requestFile.write(approved) != approved.size() || !requestFile.commit()) {
            showError(tr(QStringLiteral("Estado")), requestFile.errorString());
            return;
        }
        // Pass a digest of the bytes approved here, independently of the job file.
        const QString requestHash = QString::fromLatin1(
            QCryptographicHash::hash(approved, QCryptographicHash::Sha256).toHex());

        busy_ = true;
        setInputsEnabled(false);
        // The progress card should never be faded inside a fading page.
        scroll_->widget()->setGraphicsEffect(nullptr);
        progressCard_->show();
        fadeIn(progressCard_, 220);
        if (failureActions_) failureActions_->hide();
        log_->clear();
        progressAnimation_->stop();
        progress_->setValue(0);
        progressTarget_ = 0;
        const QString preparing = tr(mode_ == 5 ? QStringLiteral("Preparando la desinstalación…") :
                                     mode_ == 4 ? QStringLiteral("Preparando la restauración…") : QStringLiteral("Preparando la instalación…"));
        setStatus(preparing, QStringLiteral("busy"));
        progressStatus_->setText(preparing);
        closeButton_->setEnabled(false);
        actionButton_->setEnabled(false);
        QTimer::singleShot(0, this, [this] { scroll_->ensureWidgetVisible(progressCard_); });
        eventOffset_ = 0;
        if (!eventTimer_) { eventTimer_ = new QTimer(this); connect(eventTimer_, &QTimer::timeout, this, [this] { readEvents(); }); }
        eventTimer_->start(150);
        backend_ = new QProcess(this);
        connect(backend_, &QProcess::finished, this, [this](int exitCode, QProcess::ExitStatus exitStatus) {
            completeOperation(exitCode, exitStatus == QProcess::NormalExit);
        });
        startHost(backend_, {QStringLiteral("--backend"), requestPath_, eventsPath_, resultPath_, language_, requestHash});
        if (!backend_->waitForStarted(5000)) {
            const QString startError = backend_->errorString();
            if (eventTimer_) eventTimer_->stop();
            disconnect(backend_, nullptr, this, nullptr);
            backend_->deleteLater();
            backend_ = nullptr;
            busy_ = false;
            setInputsEnabled(true);
            closeButton_->setEnabled(true);
            actionButton_->setEnabled(true);
            progressCard_->hide();
            setStatus(tr(QStringLiteral("La operación no pudo completarse.")), QStringLiteral("error"));
            showError(tr(QStringLiteral("Estado")), startError);
        }
    }

    void setInputsEnabled(bool enabled) {
        const bool active = enabled && !hasCompleted_;
        for (TaskCard *tile : taskTiles_) tile->setEnabled(active);
        if (languageButton_) languageButton_->setEnabled(active);
        taskButton_->setEnabled(active);
        if (locationCard_) locationCard_->setEnabled(active);
        if (optionsCard_) optionsCard_->setEnabled(active);
        if (active) applyInspection();
    }

    void closeEvent(QCloseEvent *event) override {
        if (busy_) {
            contentDialog(tr(QStringLiteral("Proceso en curso")),
                          tr(QStringLiteral("Espera a que termine el proceso antes de cerrar el asistente.")),
                          tr(QStringLiteral("Cerrar")), QString(), false);
            event->ignore();
            return;
        }
        event->accept();
    }

    void animateProgress(int percent) {
        // Stages report their own ranges; never let the bar move backwards.
        const int target = qBound(0, percent, 100) * 10;
        if (target <= progressTarget_) return;
        progressTarget_ = target;
        setTaskbarProgress(1, target);
        progressAnimation_->stop();
        if (!clientAnimationsEnabled()) {
            progress_->setValue(target);
            return;
        }
        progressAnimation_->setStartValue(progress_->value());
        progressAnimation_->setEndValue(target);
        progressAnimation_->start();
    }

    void readEvents() {
        QFile file(eventsPath_);
        if (!file.open(QIODevice::ReadOnly)) return;
        if (!file.seek(eventOffset_)) return;
        const QByteArray data = file.readAll();
        // Only consume complete lines; the backend may still be writing the last one.
        const int end = data.lastIndexOf('\n');
        if (end < 0) return;
        eventOffset_ += end + 1;
        for (const QByteArray &line : data.left(end).split('\n')) {
            const QJsonObject item = QJsonDocument::fromJson(line.trimmed()).object();
            if (item.value(QStringLiteral("type")).toString() != QStringLiteral("progress")) continue;
            animateProgress(item.value(QStringLiteral("percent")).toInt());
            const QString message = item.value(QStringLiteral("message")).toString();
            if (message.isEmpty()) continue;
            setStatus(message, QStringLiteral("busy"));
            progressStatus_->setText(message);
            // a stage reported again (every so many files) is one line in the details
            if (log_->document()->lastBlock().text() != message) log_->appendPlainText(message);
        }
    }

    void launchMo2(const QString &path, std::function<void(bool)> done) {
        // The setup runs elevated. The host asks the desktop shell to start
        // ModOrganizer.exe with the user's normal token, so drag and drop and
        // file ownership behave. explorer.exe is not used: it can open the
        // installation folder instead of running the program.
        // No fallback from this elevated window on failure: MO2, its games and
        // mods would all run as administrator. Closing the window meanwhile
        // leaves the request running (keepOnClose), so MO2 still opens.
        setWaiting(true, tr(QStringLiteral("Abriendo Mod Organizer 2…")));
        runHostAsync({QStringLiteral("--launch"), QDir::toNativeSeparators(path)}, QString(), 15000,
                     [this, done = std::move(done)](bool launched, const QJsonObject &) {
            setWaiting(false);
            done(launched);
        }, true);
    }

    void completeOperation(int exitCode, bool normalExit) {
        readEvents();
        if (eventTimer_) eventTimer_->stop();
        QFile resultFile(resultPath_);
        QJsonObject result;
        if (resultFile.open(QIODevice::ReadOnly)) result = QJsonDocument::fromJson(resultFile.readAll()).object();
        resultFile.close();
        if (backend_) { backend_->deleteLater(); backend_ = nullptr; }
        const bool success = normalExit && exitCode == 0 && result.value(QStringLiteral("success")).toBool();
        const QString launchPath = result.value(QStringLiteral("launchPath")).toString();
        QString message = result.value(QStringLiteral("message")).toString();
        if (message.isEmpty()) message = result.value(QStringLiteral("error")).toString();
        if (message.isEmpty()) message = tr(success ? QStringLiteral("Operación completada.") : QStringLiteral("La operación no pudo completarse."));
        const QString details = result.value(QStringLiteral("details")).toString();
        logPath_ = result.value(QStringLiteral("logPath")).toString();
        // a result with something to read keeps the window open
        const bool warnings = result.value(QStringLiteral("warnings")).toBool();
        progressStatus_->setText(message);
        log_->appendPlainText(QString());
        log_->appendPlainText(message);
        if (!details.isEmpty()) log_->appendPlainText(details);
        busy_ = false;
        closeButton_->setEnabled(true);
        actionButton_->setEnabled(true);

        progressCard_->setGraphicsEffect(nullptr);
        setTaskbarProgress(success ? 0 : 2, success ? 0 : 1000);
        if (success) {
            progressAnimation_->stop();
            progressTarget_ = progress_->maximum();
            progress_->setValue(progressTarget_);
            // what this version brings, after installing or updating it
            if (whatsNewButton_ && (mode_ == 0 || mode_ == 1 || mode_ == 2 || mode_ == 3)) whatsNewButton_->show();
            hasCompleted_ = true;
            setInputsEnabled(false);
            setStatus(message, QStringLiteral("success"));
            disconnect(actionButton_, nullptr, this, nullptr);
            actionButton_->hide();
            closeButton_->setObjectName(QStringLiteral("primaryButton"));
            repolish(closeButton_);
            closeButton_->setFocus();
            if (!details.isEmpty()) {
                // Keep the summary available when a user collapses the log
                // after the operation has already finished.
                auto summary = [status = progressStatus_, message, details](bool expanded) {
                    status->setText(expanded ? message : message + QStringLiteral("\n") + details);
                };
                connect(detailsButton_, &QToolButton::toggled, progressStatus_, summary);
                summary(detailsButton_->isChecked());
            }
            if (!launchPath.isEmpty() && QFileInfo(launchPath).isFile()) {
                launchMo2(launchPath, [this, launchPath, warnings](bool launched) {
                    if (launched) {
                        if (closeWhenDone_ && !warnings) QTimer::singleShot(600, this, [this] { close(); });
                        return;
                    }
                    actionButton_->setText(tr(QStringLiteral("Abrir MO2")));
                    actionButton_->setObjectName(QStringLiteral("secondaryButton"));
                    repolish(actionButton_);
                    actionButton_->show();
                    connect(actionButton_, &QPushButton::clicked, this, [this, launchPath] {
                        if (waiting_) return;
                        launchMo2(launchPath, [this](bool opened) {
                            if (opened) close();
                            else showError(tr(QStringLiteral("Estado")), tr(QStringLiteral("No se pudo abrir Mod Organizer 2.")));
                        });
                    });
                });
            } else if (closeWhenDone_ && !warnings) {
                // a moment to see it worked
                QTimer::singleShot(1500, this, [this] { close(); });
            }
        } else {
            // Keep the window usable so the user can fix the cause and retry.
            setInputsEnabled(true);
            setStatus(message, QStringLiteral("error"));
            // program files changed after the installation: running the same
            // uninstall again can't change them, removing them too can
            changedFiles_ = mode_ == 5 ? result.value(QStringLiteral("modifiedProgramFiles")).toInt() : 0;
            changedTarget_ = QDir::cleanPath(target_->text().trimmed());
            if (mode_ == 5) applyInspection();
            actionButton_->setText(changedFiles_ > 0 ? tr(QStringLiteral("Quitar también los archivos modificados…"))
                                                     : tr(QStringLiteral("Reintentar")));
            detailsButton_->setChecked(true);
            if (!logPath_.isEmpty()) log_->appendPlainText(tr(QStringLiteral("Registro detallado: {0}")).replace(QStringLiteral("{0}"), QDir::toNativeSeparators(logPath_)));
            if (failureActions_) failureActions_->show();
        }
    }

    QString host_;
    QString language_;
    QString fixedTarget_;
    bool isolated_ = false;
    bool busy_ = false;
    bool asking_ = false;
    bool hasCompleted_ = false;
    bool pageBuilt_ = false;
    QElapsedTimer lastPageChange_;
    bool registeredLoaded_ = false;
    bool prefetchDone_ = false;
    bool reinstall_ = false;
    bool waiting_ = false;
    // a failed uninstall's changed program files, the folder they are in, and
    // whether the next run removes them too (the user said yes)
    int changedFiles_ = 0;
    QString changedTarget_;
    bool removeChanged_ = false;
    QString waitStatus_, waitState_;
    QString themeOverride_;
    QPushButton *whatsNewButton_ = nullptr;
#ifdef Q_OS_WIN
    ITaskbarList3 *taskbar_ = nullptr;
#endif
    QStringList prefetchQueue_;
    QStringList prefetchOrder_;
    QHash<QString, QJsonObject> prefetched_;
    int fixedMode_ = -1;
    int mode_ = 0;
    int progressTarget_ = 0;
    Theme theme_;
    QStringList registered_;
    QHash<QString, QString> translations_;
    QHash<int, QHash<QString, QString>> savedPaths_;
    QHash<int, QHash<QString, bool>> savedChecks_;
    QHash<QString, QCheckBox *> checks_;
    QJsonObject inspection_;
    QVector<TaskCard *> taskTiles_;
    QLabel *brandSub_ = nullptr;
    QLabel *brandTitle_ = nullptr;
    LanguageButton *taskButton_ = nullptr;
    QLabel *sideTitle_ = nullptr;
    QLabel *sideHint_ = nullptr;
    QFrame *sidebar_ = nullptr;
    LanguageButton *languageButton_ = nullptr;
    QMenu *languageMenu_ = nullptr;
    QScrollArea *scroll_ = nullptr;
    QLabel *statusLabel_ = nullptr;
    QLabel *progressStatus_ = nullptr;
    QPushButton *closeButton_ = nullptr;
    QPushButton *actionButton_ = nullptr;
    QToolButton *detailsButton_ = nullptr;
    QLineEdit *target_ = nullptr;
    QLineEdit *sourceInstall_ = nullptr;
    QLineEdit *sourceData_ = nullptr;
    QCheckBox *appDataCheck_ = nullptr;
    QRadioButton *keepDataRadio_ = nullptr;
    QRadioButton *removeAllRadio_ = nullptr;
    QLabel *uninstallNote_ = nullptr;
    QLabel *keptNote_ = nullptr;
    QLabel *nxmNote_ = nullptr;
    QLabel *dataGroupLabel_ = nullptr;
    QWidget *dataChoice_ = nullptr;
    QWidget *failureActions_ = nullptr;
    bool nxmTouched_ = false;
    bool closeWhenDone_ = false;
    QString logPath_;
    QProgressBar *progress_ = nullptr;
    QPropertyAnimation *progressAnimation_ = nullptr;
    QPlainTextEdit *log_ = nullptr;
    QHBoxLayout *headerLayout_ = nullptr;
    QHBoxLayout *footerLayout_ = nullptr;
    QVBoxLayout *pageLayout_ = nullptr;
    QHBoxLayout *heroLayout_ = nullptr;
    bool reducedSpacing_ = false;
    QFrame *locationCard_ = nullptr;
    QFrame *optionsCard_ = nullptr;
    QFrame *progressCard_ = nullptr;
    QTimer *inspectTimer_ = nullptr;
    QTimer *eventTimer_ = nullptr;
    QProcess *backend_ = nullptr;
    QProcess *inspectProcess_ = nullptr;
    QString inspectFolder_;
    QString jobDirectory_, requestPath_, eventsPath_, resultPath_;
    qint64 eventOffset_ = 0;
};

} // namespace

int main(int argc, char *argv[]) {
#ifdef Q_OS_WIN
    if (mo2r::wine::nativeWine()) mo2r::wine::fillGaps();
#endif
    mo2r::wine::QtStartup qtStartup(mo2r::wine::nativeWine());
    QApplication app(argc, argv);
    qtStartup.restore();
    QCoreApplication::setOrganizationName(QStringLiteral("MO2 Revamped"));
    QCoreApplication::setApplicationName(QStringLiteral("Setup"));
    const QStringList args = app.arguments();
    QString host, language = QStringLiteral("en"), fixedMode, fixedTarget, snapshot, iconPath, theme;
    int snapshotMode = -1;
    bool isolated = false;
    bool snapshotLanguageMenu = false;
    for (int i = 1; i < args.size(); ++i) {
        const QString arg = args.at(i);
        if (arg == QStringLiteral("--host") && i + 1 < args.size()) host = args.at(++i);
        else if (arg == QStringLiteral("--language") && i + 1 < args.size()) language = args.at(++i);
        else if (arg == QStringLiteral("--fixed-mode") && i + 1 < args.size()) fixedMode = args.at(++i);
        else if (arg == QStringLiteral("--target") && i + 1 < args.size()) fixedTarget = args.at(++i);
        else if (arg == QStringLiteral("--icon") && i + 1 < args.size()) iconPath = args.at(++i);
        else if (arg == QStringLiteral("--theme") && i + 1 < args.size()) theme = args.at(++i);
        else if (arg == QStringLiteral("--snapshot") && i + 1 < args.size()) snapshot = args.at(++i);
        else if (arg == QStringLiteral("--snapshot-mode") && i + 1 < args.size()) snapshotMode = args.at(++i).toInt();
        else if (arg == QStringLiteral("--snapshot-language-menu")) snapshotLanguageMenu = true;
        else if (arg == QStringLiteral("--elden-ring-only")) isolated = true;
        else if (arg == QStringLiteral("--host-lock") && i + 1 < args.size()) {
#ifdef Q_OS_WIN
            // the setup file, held open by the host (see its LockHost): only
            // this window keeps it, not the engines and helpers it starts
            bool ok = false;
            const qulonglong value = args.at(++i).toULongLong(&ok);
            if (ok && value != 0)
                SetHandleInformation(reinterpret_cast<HANDLE>(static_cast<quintptr>(value)), HANDLE_FLAG_INHERIT, 0);
#else
            ++i;
#endif
        }
    }
    app.setWindowIcon(!iconPath.isEmpty() && QFileInfo::exists(iconPath) ? QIcon(iconPath) : QIcon(QStringLiteral(":/brand/icon.png")));
    if (host.isEmpty() || !QFileInfo::exists(host)) {
        const bool spanish = language.startsWith(QStringLiteral("es"));
        QMessageBox::critical(nullptr, QStringLiteral("MO2 Revamped"),
                              spanish ? QStringLiteral("No se pudo localizar el motor del instalador.")
                                      : QStringLiteral("The setup engine could not be found."));
        return 2;
    }
    // what this program starts must hold neither its own folder, which goes
    // when it closes, nor the installation an uninstall removes
    QDir::setCurrent(systemDirectory());
    SetupWindow window(host, language, fixedMode, fixedTarget, isolated, theme);
    window.show();
    if (!snapshot.isEmpty()) {
        if (snapshotLanguageMenu)
            QTimer::singleShot(900, &window, [&window, snapshot] { window.showLanguageMenuSnapshot(snapshot); });
        else if (snapshotMode >= 0)
            QTimer::singleShot(300, &window, [&window, snapshot, snapshotMode] { window.showModeSnapshot(snapshotMode, snapshot); });
        else
            QTimer::singleShot(900, &window, [&window, &app, snapshot] { window.grab().save(snapshot); app.quit(); });
    }
    return app.exec();
}
