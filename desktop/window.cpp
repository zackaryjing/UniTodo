#include "window.hpp"
#include "preferences.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QCursor>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QFormLayout>
#include <QGridLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollBar>
#include <QScreen>
#include <QShortcut>
#include <QSignalBlocker>
#include <QMouseEvent>
#include <QFrame>
#include <QSlider>
#include <QStyledItemDelegate>
#include <QStyleOptionButton>
#include <QStylePainter>
#include <QSystemTrayIcon>
#include <QTextEdit>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <utility>

#if defined(UNITODO_XCB) && QT_CONFIG(xcb)
#include <QtGui/qguiapplication_platform.h>
#include <xcb/xcb.h>
#endif
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace todo {
namespace {

constexpr int completion_role = Qt::UserRole + 1;
constexpr int tags_role = Qt::UserRole + 2;
constexpr int range_role = Qt::UserRole + 3;
constexpr int window_step = 24;
constexpr CommandInfo desktop_commands[] = {
    {"backup", "", "Back up the SQLite database"},
    {"details", "", "Edit notes and tags for the selected task"},
    {"full", "", "Open the full-size window"},
    {"import", "[file|text]", "Import Markdown from a file or editable text"},
    {"opacity", "0.5–1.0", "Set the opacity of the window background"},
    {"nopin", "", "Turn off always on top"},
    {"pin", "", "Keep the window always on top"},
    {"prefs", "", "Open appearance and startup preferences"},
    {"quit", "", "Quit UniTodo"},
    {"settings", "", "Open server, Token and certificate settings"},
};

const QString window_style = QStringLiteral(R"css(
    QWidget { color: #e3ece8; }
    QDialog { background: #17211e; }
    QDialog#card { background: transparent; }
    QLabel#cardTitle { font-size: 16px; font-weight: 600; color: #ebf5ef; }
    QLabel#summary { color: #a4b6b0; }
    QLabel#mode { color: #8be0ba; }
    QLabel#status { color: #abbbb4; font-size: 10pt; }
    QLabel#chip {
        color: #adf3d2; background: rgba(38, 62, 53, 170);
        border-radius: 5px; padding: 1px 7px; font-size: 10pt;
    }
    QLabel#empty { color: #92a49d; }
    QToolButton, QPushButton {
        color: #dfede6; background: rgba(55, 74, 67, 105);
        padding: 6px 10px; border: 1px solid transparent; border-radius: 6px;
    }
    QToolButton:hover, QPushButton:hover { background: #31433d; }
    QPushButton { outline: none; }
    QPushButton:focus { border-color: #8be0ba; }
    QCheckBox { spacing: 6px; outline: none; }
    QCheckBox:focus { color: #adf3d2; }
    QCheckBox::indicator {
        width: 12px; height: 12px; border-radius: 3px;
        background: #182924; border: 1px solid #577467;
    }
    QCheckBox::indicator:checked { background: #8be0ba; border-color: #8be0ba; }
    QCheckBox::indicator:focus { border-color: #adf3d2; }
    QToolButton:checked { color: #adf3d2; background: #263e35; }
    QFrame#segments {
        background: rgba(236, 245, 240, 8);
        border: 1px solid rgba(132, 175, 157, 46);
        border-radius: 7px;
    }
    QFrame#segments QToolButton {
        background: transparent; border: 0; border-radius: 5px;
        padding: 1px 7px; color: #a4b6b0;
    }
    QFrame#segments QToolButton:hover { color: #e3ece8; background: rgba(50, 65, 59, 150); }
    QFrame#segments QToolButton:checked { color: #adf3d2; background: #263e35; }
    QToolButton#addIcon {
        background: transparent; padding: 0; border-radius: 5px;
        color: #90e0bb; font-size: 17px;
    }
    QToolButton#addIcon:hover { background: #31433d; }
    QToolButton#chrome {
        background: transparent; padding: 0; border-radius: 5px;
    }
    QToolButton#chrome:hover { background: #32413b; }
    QToolButton#chrome:checked { color: #adf3d2; background: #263e35; }
    QToolButton#help {
        background: transparent; padding: 0; border-radius: 10px;
        color: #a4b6b0; font-size: 11px;
    }
    QToolButton#help:hover { color: #e3ece8; background: #32413b; }
    QLineEdit, QTextEdit, QPushButton#focusShortcut {
        color: #eef7f2; background: #182924; selection-background-color: #4e7867;
        border: 1px solid #48685a; border-radius: 6px; padding: 7px 9px;
    }
    QLineEdit:focus, QTextEdit:focus, QPushButton#focusShortcut:focus { border-color: #8be0ba; }
    QListWidget { background: transparent; border: 0; outline: 0; padding: 0; }
    QSlider::groove:horizontal { background: #48685a; height: 4px; border-radius: 2px; }
    QSlider::sub-page:horizontal { background: #8be0ba; border-radius: 2px; }
    QSlider::handle:horizontal {
        background: #a4b6b0; width: 12px; margin: -4px 0; border-radius: 5px;
    }
    QSlider::handle:horizontal:focus { background: #adf3d2; }
    QScrollBar:vertical { background: transparent; width: 7px; margin: 0; }
    QScrollBar::handle:vertical { background: #536961; border-radius: 3px; min-height: 25px; }
    QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
    QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
)css");

QString q(std::string_view text) { return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())); }
std::string u(const QString& text) { return text.toUtf8().toStdString(); }

std::filesystem::path fs_path(const QString& path) {
#ifdef _WIN32
    return path.toStdWString();
#else
    return todo::utf8_path(u(path));
#endif
}

QToolButton* button(const QString& label, const QString& tooltip, QWidget* parent) {
    auto* result = new QToolButton(parent);
    result->setText(label);
    result->setToolTip(tooltip);
    result->setFocusPolicy(Qt::NoFocus);
    result->setCursor(Qt::PointingHandCursor);
    return result;
}

class TextDialogButtons : public QDialogButtonBox {
public:
    TextDialogButtons(StandardButtons actions, QWidget* parent) : QDialogButtonBox(actions, parent) {
        for (auto* action_button : buttons()) action_button->setIcon(QIcon());
    }
};

void draw_checkmark(QPainter& painter, const QRectF& box, const QColor& color) {
    const auto center = box.center();
    const auto scale = std::min(box.width(), box.height()) / 14.0;
    painter.setPen(QPen(color, 1.4 * scale, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPolyline(QPolygonF{center + QPointF(-4, 0) * scale,
                                   center + QPointF(-1, 3) * scale,
                                   center + QPointF(4, -3) * scale});
}

class CardCheckBox : public QCheckBox {
public:
    using QCheckBox::QCheckBox;

protected:
    void paintEvent(QPaintEvent*) override {
        QStyleOptionButton option;
        initStyleOption(&option);
        QStylePainter painter(this);
        painter.drawControl(QStyle::CE_CheckBox, option);
        if (!isChecked()) return;

        const auto indicator = style()->subElementRect(QStyle::SE_CheckBoxIndicator, &option, this);
        painter.setRenderHint(QPainter::Antialiasing);
        draw_checkmark(painter, indicator, QColor("#17211e"));
    }
};

class ShortcutCapture : public QPushButton {
public:
    explicit ShortcutCapture(QWidget* parent) : QPushButton(parent) {
        setObjectName("focusShortcut");
        setAccessibleName("Show and focus shortcut");
        setToolTip("Enter to record a shortcut. Esc cancels recording.");
        connect(this, &QPushButton::clicked, this, [this] { begin_capture(); });
        set_shortcut({});
    }

    const QKeySequence& shortcut() const { return shortcut_; }

#ifdef Q_OS_WIN
    bool capture(const QKeySequence& shortcut) {
        if (!capturing_) return false;
        set_shortcut(shortcut);
        return true;
    }
#endif

    void set_shortcut(const QKeySequence& shortcut) {
        capturing_ = false;
        shortcut_ = shortcut;
        setText(shortcut_.isEmpty() ? "Set shortcut" : focus_shortcut_label(shortcut_));
    }

protected:
    bool event(QEvent* event) override {
        if (capturing_ && event->type() == QEvent::ShortcutOverride) {
            event->accept();
            return true;
        }
        if (capturing_ && event->type() == QEvent::FocusOut) set_shortcut(shortcut_);
        if (event->type() != QEvent::KeyPress) return QPushButton::event(event);

        auto* key = static_cast<QKeyEvent*>(event);
        if (capturing_) {
            if (key->key() == Qt::Key_Escape) set_shortcut(shortcut_);
            else if (!key->isAutoRepeat()) {
                const QKeySequence captured(key->keyCombination());
                if (valid_focus_shortcut(captured)) set_shortcut(captured);
                else setText("Use a modifier and a key · Esc cancels");
            }
            return true;
        }
        if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) &&
            !(key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier | Qt::ShiftModifier))) {
            begin_capture();
            return true;
        }
        return QPushButton::event(event);
    }

private:
    void begin_capture() {
        setFocus();
        capturing_ = true;
        setText("Press a key combination · Esc cancels");
    }

    QKeySequence shortcut_;
    bool capturing_ = false;
};

constexpr int toolbar_icon_size = 18;
constexpr auto synced_icon_color = "#adf3d2";

QIcon toolbar_icon(const QColor& color, const std::function<void(QPainter&)>& draw) {
    QIcon icon;
    for (int scale : {1, 2, 3}) {
        QPixmap pixmap(toolbar_icon_size * scale, toolbar_icon_size * scale);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(color, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        draw(painter);
        painter.end();
        icon.addPixmap(pixmap);
    }
    return icon;
}

QIcon close_icon() {
    return toolbar_icon(QColor("#dfede6"), [](QPainter& painter) {
        painter.drawLine(QPointF(5, 5), QPointF(13, 13));
        painter.drawLine(QPointF(13, 5), QPointF(5, 13));
    });
}

QIcon pin_icon(bool pinned) {
    return toolbar_icon(QColor(pinned ? synced_icon_color : "#dfede6"), [](QPainter& painter) {
        painter.translate(9, 9);
        painter.rotate(35);
        QPainterPath head;
        head.moveTo(-3.5, -5.5);
        head.lineTo(3.5, -5.5);
        head.lineTo(2.5, -4);
        head.lineTo(2.5, -1);
        head.lineTo(4.5, 1);
        head.lineTo(4.5, 2);
        head.lineTo(-4.5, 2);
        head.lineTo(-4.5, 1);
        head.lineTo(-2.5, -1);
        head.lineTo(-2.5, -4);
        head.closeSubpath();
        painter.drawPath(head);
        painter.drawLine(QPointF(0, 2), QPointF(0, 7));
    });
}

enum class SyncIndicator { idle, queued, syncing, synced, failed };

const QIcon& sync_icon(SyncIndicator state) {
    auto make_icon = [](SyncIndicator indicator, const QColor& color) {
        return toolbar_icon(color, [indicator](QPainter& painter) {
            painter.drawArc(QRectF(3, 3, 12, 12), 30 * 16, 293 * 16);
            painter.drawPolyline(QPolygonF{QPointF(10.8, 6), QPointF(14.8, 6), QPointF(14.8, 2)});
            switch (indicator) {
                case SyncIndicator::idle: break;
                case SyncIndicator::queued: painter.drawPoint(QPointF(9, 9)); break;
                case SyncIndicator::syncing:
                    painter.drawLine(QPointF(7, 9), QPointF(11, 9));
                    break;
                case SyncIndicator::synced:
                    painter.drawPolyline(QPolygonF{QPointF(6.5, 9.1), QPointF(8.2, 10.8), QPointF(11.1, 7.9)});
                    break;
                case SyncIndicator::failed:
                    painter.drawLine(QPointF(9, 6.8), QPointF(9, 9.4));
                    painter.drawPoint(QPointF(9, 11.4));
                    break;
            }
        });
    };
    static const QIcon idle = make_icon(SyncIndicator::idle, QColor("#abbbb4"));
    static const QIcon queued = make_icon(SyncIndicator::queued, QColor("#e9c487"));
    static const QIcon syncing = make_icon(SyncIndicator::syncing, QColor("#a8dbe8"));
    static const QIcon synced = make_icon(SyncIndicator::synced, QColor(synced_icon_color));
    static const QIcon failed = make_icon(SyncIndicator::failed, QColor("#f1a49a"));
    switch (state) {
        case SyncIndicator::queued: return queued;
        case SyncIndicator::syncing: return syncing;
        case SyncIndicator::synced: return synced;
        case SyncIndicator::failed: return failed;
        default: return idle;
    }
}

class TaskDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex& index) const override {
        return {100, index.data(tags_role).toString().isEmpty() ? 39 : 53};
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& item, const QModelIndex& index) const override {
        const auto completion = index.data(completion_role);
        if (!completion.isValid()) return;

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const auto rect = item.rect.adjusted(1, 2, -2, -2);
        const bool cursor = item.state.testFlag(QStyle::State_Selected);
        const bool selected = index.data(range_role).toBool();
        const bool done = completion.toBool();
        if (cursor || selected || item.state.testFlag(QStyle::State_MouseOver)) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(cursor ? QColor(50, 85, 72, 190) : QColor(45, 69, 62, 130));
            painter->drawRoundedRect(rect, 6, 6);
        }
        if (cursor) {
            painter->setBrush(QColor("#92dfbb"));
            painter->setPen(Qt::NoPen);
            painter->drawRoundedRect(QRect(rect.left() + 1, rect.top() + 7, 3, rect.height() - 14), 1, 1);
        }
        auto tags = index.data(tags_role).toString();
        const int middle = tags.isEmpty() ? rect.center().y() : rect.top() + 17;
        QRect checkbox(rect.left() + 13, middle - 7, 14, 14);
        painter->setPen(QPen(done ? QColor("#79bb9d") : QColor("#a1bcb1"), 1.1));
        painter->setBrush(done ? QBrush(QColor("#315746")) : QBrush(Qt::NoBrush));
        painter->drawRoundedRect(checkbox, 3, 3);
        if (done) draw_checkmark(*painter, checkbox, QColor("#bdf2d5"));

        auto font = item.font;
        font.setStrikeOut(done);
        painter->setFont(font);
        painter->setPen(done ? QColor("#9badA5") : QColor("#eff6f2"));
        QRect title(rect.left() + 38, middle - 12, std::max(0, rect.width() - 50), 25);
        auto displayed = QFontMetrics(font).elidedText(index.data().toString(), Qt::ElideRight, title.width());
        painter->drawText(title, Qt::AlignVCenter | Qt::AlignLeft, displayed);
        if (!tags.isEmpty()) {
            font.setStrikeOut(false);
            font.setPointSizeF(std::max(9.0, font.pointSizeF() - 1));
            painter->setFont(font);
            painter->setPen(QColor("#a3c2b2"));
            QRect sub(title.left(), middle + 12, title.width(), 18);
            painter->drawText(sub, Qt::AlignVCenter | Qt::AlignLeft,
                              QFontMetrics(font).elidedText(tags, Qt::ElideRight, sub.width()));
        }
        painter->restore();
    }
};

QString key_name(const QKeyEvent& event) {
    if (event.modifiers() == Qt::ControlModifier) {
        if (event.key() == Qt::Key_D) return "Ctrl+d";
        if (event.key() == Qt::Key_U) return "Ctrl+u";
        return {};
    }
    if (event.modifiers().testAnyFlags(Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) return {};
    switch (event.key()) {
        case Qt::Key_Escape: return "Esc";
        case Qt::Key_Return:
        case Qt::Key_Enter: return "Enter";
        case Qt::Key_Space: return "Space";
        case Qt::Key_Home: return "Home";
        case Qt::Key_End: return "End";
        case Qt::Key_PageUp: return "PageUp";
        case Qt::Key_PageDown: return "PageDown";
        case Qt::Key_Delete: return "Delete";
        default: return event.text();
    }
}

class ShortcutTable : public QTreeWidget {
public:
    ShortcutTable(QLineEdit& search, QLabel& status, QWidget* parent)
        : QTreeWidget(parent), search_(search), status_(status) {
        search_.hide();
        search_.installEventFilter(this);
        connect(&search_, &QLineEdit::textEdited, this, [this](const QString& text) {
            auto query = text.trimmed();
            if (query.isEmpty()) {
                select(search_origin_);
                status_.setText(search_origin_status_);
            } else find_match(query, search_origin_, searching_backwards_);
        });
    }

protected:
    QModelIndex moveCursor(CursorAction action, Qt::KeyboardModifiers modifiers) override {
        const auto current = currentIndex();
        if (modifiers == Qt::NoModifier && current.isValid()) {
            if (action == MoveUp && !indexAbove(current).isValid()) action = MoveEnd;
            else if (action == MoveDown && !indexBelow(current).isValid()) action = MoveHome;
        }
        return QTreeWidget::moveCursor(action, modifiers);
    }

    void keyboardSearch(const QString&) override {} // Searches start with / or ?.

    void keyPressEvent(QKeyEvent* event) override {
        auto name = key_name(*event);
        auto action = keys_.feed(u(name));
        switch (action) {
            case Action::up: move_to(moveCursor(MoveUp, Qt::NoModifier)); return;
            case Action::down: move_to(moveCursor(MoveDown, Qt::NoModifier)); return;
            case Action::first: move_to(moveCursor(MoveHome, Qt::NoModifier)); return;
            case Action::last: move_to(moveCursor(MoveEnd, Qt::NoModifier)); return;
            case Action::toggle:
                if (auto* item = currentItem()) emit itemActivated(item, currentColumn());
                return;
            case Action::page_up:
            case Action::page_down:
                if (name.startsWith("Ctrl+")) { half_page(action == Action::page_up); return; }
                break;
            case Action::search: open_search(false); return;
            case Action::next:
            case Action::previous:
                if (!last_query_.isEmpty()) {
                    find_match(last_query_, currentItem(), last_backwards_, action == Action::previous);
                }
                return;
            default: break;
        }
        if (name == "?") { open_search(true); return; }
        QTreeWidget::keyPressEvent(event);
    }

    bool eventFilter(QObject* object, QEvent* event) override {
        if (object == &search_ && event->type() == QEvent::KeyPress) {
            auto key = static_cast<QKeyEvent*>(event)->key();
            if (key == Qt::Key_Return || key == Qt::Key_Enter) {
                auto query = search_.text().trimmed();
                if (!query.isEmpty()) last_query_ = query;
                last_backwards_ = searching_backwards_;
                if (!last_query_.isEmpty()) find_match(last_query_, search_origin_, last_backwards_);
                close_search();
                return true;
            }
            if (key == Qt::Key_Escape) {
                select(search_origin_);
                status_.setText(search_origin_status_);
                close_search();
                return true;
            }
        }
        return QTreeWidget::eventFilter(object, event);
    }

private:
    void move_to(const QModelIndex& index) {
        if (!index.isValid()) return;
        setCurrentIndex(index);
        scrollTo(index);
    }

    void half_page(bool up) {
        auto index = currentIndex();
        const int lines = std::max(1, viewport()->height() / (2 * std::max(1, rowHeight(index))));
        for (int line = 0; line < lines; ++line) {
            auto next = up ? indexAbove(index) : indexBelow(index);
            if (!next.isValid()) break;
            index = next;
        }
        move_to(index);
    }

    void open_search(bool backwards) {
        search_origin_ = currentItem();
        search_origin_status_ = status_.text();
        searching_backwards_ = backwards;
        search_.clear();
        search_.setPlaceholderText(backwards ? "? Search keys and actions" : "/ Search keys and actions");
        search_.show();
        search_.setFocus();
    }

    void close_search() {
        search_.hide();
        setFocus();
    }

    void select(QTreeWidgetItem* item) {
        if (!item) return;
        for (auto* parent = item->parent(); parent; parent = parent->parent()) parent->setExpanded(true);
        move_to(indexFromItem(item));
    }

    void find_match(const QString& query, QTreeWidgetItem* origin, bool backwards, bool reverse = false) {
        QList<QTreeWidgetItem*> rows;
        for (QTreeWidgetItemIterator row(this); *row; ++row) rows.append(*row);
        const auto count = rows.size();
        auto position = rows.indexOf(origin);
        const bool scan_backwards = backwards != reverse;
        if (position < 0 && scan_backwards) position = 0;
        const auto step = scan_backwards ? count - 1 : 1;
        const auto sensitivity = std::any_of(query.begin(), query.end(), [](QChar ch) { return ch.isUpper(); })
            ? Qt::CaseSensitive : Qt::CaseInsensitive;
        const QString label = (backwards ? "?" : "/") + query;
        for (qsizetype checked = 0; checked < count; ++checked) {
            position = (position + step) % count;
            auto* row = rows[position];
            if (row->text(0).contains(query, sensitivity) || row->text(1).contains(query, sensitivity)) {
                select(row);
                status_.setText(label);
                return;
            }
        }
        select(origin);
        status_.setText(label + "  ·  No match");
    }

    Keymap keys_;
    QLineEdit& search_;
    QLabel& status_;
    QTreeWidgetItem* search_origin_ = nullptr;
    QString search_origin_status_;
    QString last_query_;
    bool searching_backwards_ = false;
    bool last_backwards_ = false;
};

QScreen* preferred_screen() {
    if (auto* screen = QGuiApplication::screenAt(QCursor::pos())) return screen;
    return QGuiApplication::primaryScreen();
}

QRect fit_on_screen(const QRect& window, const QRect& area) {
    auto size = window.size().boundedTo(area.size());
    int left = std::clamp(window.left(), area.left(), area.right() - size.width() + 1);
    int top = std::clamp(window.top(), area.top(), area.bottom() - size.height() + 1);
    return {QPoint(left, top), size};
}

void ensure_on_screen(QWidget* window, bool center = false) {
    auto bounds = window->geometry();
    if (auto* screen = QGuiApplication::screenAt(bounds.center()); screen && !center) {
        window->setGeometry(fit_on_screen(bounds, screen->availableGeometry()));
    } else if (auto* target = preferred_screen()) {
        auto area = target->availableGeometry();
        bounds.moveCenter(area.center());
        window->setGeometry(fit_on_screen(bounds, area));
    }
}

constexpr int resize_border = 6;

Qt::Edges window_edges(const QPoint& position, const QSize& size) {
    Qt::Edges edges;
    if (position.x() <= resize_border) edges |= Qt::LeftEdge;
    else if (position.x() >= size.width() - resize_border - 1) edges |= Qt::RightEdge;
    if (position.y() <= resize_border) edges |= Qt::TopEdge;
    else if (position.y() >= size.height() - resize_border - 1) edges |= Qt::BottomEdge;
    return edges;
}

Qt::CursorShape resize_cursor(Qt::Edges edges) {
    const bool left = edges.testFlag(Qt::LeftEdge);
    const bool right = edges.testFlag(Qt::RightEdge);
    const bool top = edges.testFlag(Qt::TopEdge);
    const bool bottom = edges.testFlag(Qt::BottomEdge);
    if ((left && top) || (right && bottom)) return Qt::SizeFDiagCursor;
    if ((right && top) || (left && bottom)) return Qt::SizeBDiagCursor;
    if (left || right) return Qt::SizeHorCursor;
    return Qt::SizeVerCursor;
}

void paint_window_frame(QWidget* window, double opacity = 1.0) {
    QPainter painter(window);
    painter.setRenderHint(QPainter::Antialiasing);
    auto background = QColor("#17211e");
    background.setAlphaF(opacity);
    painter.setBrush(background);
    painter.setPen(QPen(QColor(129, 172, 153, 128), 1));
    painter.drawRoundedRect(QRectF(window->rect()).adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);
}

class CardDialog : public QDialog {
public:
    explicit CardDialog(const QString& title, QWidget* parent = nullptr,
                        Qt::WindowFlags flags = Qt::Dialog) : QDialog(parent) {
        setWindowFlags(flags | Qt::FramelessWindowHint);
        setAttribute(Qt::WA_TranslucentBackground);
        setObjectName("card");
        setStyleSheet(window_style);
        setWindowTitle(title);
        setAccessibleName(title);
        auto* outer = new QVBoxLayout(this);
        outer->setContentsMargins(16, 13, 16, 14);
        outer->setSpacing(9);
        auto* heading = new QLabel(title, this);
        heading->setObjectName("cardTitle");
        outer->addWidget(heading);
        body_ = new QVBoxLayout;
        body_->setSpacing(9);
        outer->addLayout(body_, 1);
    }

    QVBoxLayout* body() const { return body_; }

protected:
    void paintEvent(QPaintEvent*) override {
        paint_window_frame(this);
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && windowHandle() &&
            windowHandle()->startSystemMove()) {
            event->accept();
            return;
        }
        QDialog::mousePressEvent(event);
    }

    void showEvent(QShowEvent* event) override {
        if (!drag_ready_) {
            drag_ready_ = true;
            for (auto* label : findChildren<QLabel*>()) label->installEventFilter(this);
        }
        QDialog::showEvent(event);
    }

    bool eventFilter(QObject* object, QEvent* event) override {
        if (event->type() == QEvent::MouseButtonPress) {
            auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() == Qt::LeftButton && windowHandle()) {
                return windowHandle()->startSystemMove();
            }
        }
        return QDialog::eventFilter(object, event);
    }

private:
    QVBoxLayout* body_ = nullptr;
    bool drag_ready_ = false;
};

class AltWindowDrag : public QObject {
public:
    explicit AltWindowDrag(Window* window) : QObject(window) {
        qApp->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject* object, QEvent* event) override {
        const auto type = event->type();
        if (type != QEvent::MouseButtonPress && type != QEvent::MouseButtonDblClick &&
            type != QEvent::MouseButtonRelease) return false;
        auto* widget = qobject_cast<QWidget*>(object);
        if (!widget) return false;
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() != Qt::LeftButton) return false;
        if (type == QEvent::MouseButtonRelease) return std::exchange(dragging_, false);
        dragging_ = false;
        auto* window = widget->window();
        if (mouse->modifiers() != Qt::AltModifier ||
            (window != parent() && !dynamic_cast<CardDialog*>(window))) return false;
        dragging_ = true;
        if (auto* surface = window->windowHandle()) surface->startSystemMove();
        return true;
    }

private:
    bool dragging_ = false;
};

void center_dialog(QDialog& dialog, QWidget* parent, bool resize = false) {
    if (resize) dialog.adjustSize();
    if (parent && parent->isVisible()) {
        auto frame = dialog.frameGeometry();
        frame.moveCenter(parent->frameGeometry().center());
        dialog.move(frame.topLeft());
    }
    ensure_on_screen(&dialog, !parent || !parent->isVisible());
}

int settings_control_height(const QWidget& widget) {
    return std::max(36, widget.fontMetrics().height() + 18);
}

class SettingsForm : public QGridLayout {
public:
    explicit SettingsForm(CardDialog& dialog) : dialog_(dialog) {
        dialog_.setMinimumWidth(460);
        setContentsMargins(0, 0, 0, 0);
        setHorizontalSpacing(12);
        setVerticalSpacing(8);
        setColumnMinimumWidth(0, 116);
        setColumnStretch(1, 1);
        dialog_.body()->addLayout(this);
    }

    void add_row(const QString& text, QWidget& field, QWidget* buddy = nullptr) {
        auto* label = new QLabel(text, &dialog_);
        const auto normal_font = label->font();
        auto bold_font = normal_font;
        bold_font.setBold(true);
        label->setFont(bold_font);
        label->setMinimumWidth(label->sizeHint().width());
        label->setFont(normal_font);
        label->setBuddy(buddy ? buddy : &field);

        field.setFixedHeight(settings_control_height(dialog_));
        const int row = count() / 2;
        addWidget(label, row, 0, Qt::AlignVCenter);
        addWidget(&field, row, 1);
    }

    int exec() {
        auto highlight_row = [this](QWidget* current) {
            for (int row = 0; row < rowCount(); ++row) {
                auto* label = itemAtPosition(row, 0)->widget();
                auto* field = itemAtPosition(row, 1)->widget();
                const bool focused = current && (field == current || field->isAncestorOf(current));
                label->setStyleSheet(focused ? "color: #adf3d2; font-weight: bold;" : "");
            }
        };
        QObject focus_scope;
        QObject::connect(qApp, &QApplication::focusChanged, &focus_scope,
            [&highlight_row](QWidget*, QWidget* current) { highlight_row(current); });
        highlight_row(dialog_.focusWidget());
        center_dialog(dialog_, dialog_.parentWidget(), true);
        return dialog_.exec();
    }

private:
    CardDialog& dialog_;
};

void show_notice(QWidget* parent, const QString& title, const QString& text) {
    CardDialog dialog(title, parent);
    auto* message = new QLabel(text, &dialog);
    message->setTextFormat(Qt::PlainText);
    message->setWordWrap(true);
    message->setMaximumWidth(420);
    dialog.body()->addWidget(message);
    auto* buttons = new TextDialogButtons(QDialogButtonBox::Ok, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    dialog.body()->addWidget(buttons);
    center_dialog(dialog, parent, true);
    dialog.exec();
}

#if defined(UNITODO_XCB) && QT_CONFIG(xcb)
xcb_connection_t* x11_connection() {
    if (QGuiApplication::platformName() != QStringLiteral("xcb")) return nullptr;
    auto* x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
    return x11 ? x11->connection() : nullptr;
}

void set_transparent_x11_background(QWindow* surface) {
    if (auto* connection = x11_connection(); connection && surface->handle()) {
        // Fractional scaling can leave a native pixel beyond Qt's paint area.
        constexpr std::uint32_t transparent = 0;
        xcb_change_window_attributes(connection, static_cast<xcb_window_t>(surface->winId()),
            XCB_CW_BACK_PIXEL, &transparent);
    }
}

void clear_transparent_x11_padding(QWidget* window, xcb_connection_t* connection,
    xcb_window_t id, const xcb_get_geometry_reply_t& geometry) {
    if (!window->testAttribute(Qt::WA_TranslucentBackground)) return;
    set_transparent_x11_background(window->windowHandle());
    const auto painted_size = window->size() * window->devicePixelRatioF();
    if (geometry.width > painted_size.width()) {
        xcb_clear_area(connection, false, id, painted_size.width(), 0, 0, 0);
    }
    if (geometry.height > painted_size.height()) {
        xcb_clear_area(connection, false, id, 0, painted_size.height(), 0, 0);
    }
}

bool set_x11_window_state(QWidget* window, bool enabled, std::string_view first, std::string_view second = {}) {
    auto* connection = x11_connection();
    if (!connection || !window->windowHandle()) return false;
    const auto id = static_cast<xcb_window_t>(window->windowHandle()->winId());
    const auto intern = [connection](std::string_view name) {
        return xcb_intern_atom(connection, false, static_cast<uint16_t>(name.size()), name.data());
    };
    const auto state_cookie = intern("_NET_WM_STATE");
    const auto first_cookie = intern(first);
    const auto second_cookie = second.empty() ? xcb_intern_atom_cookie_t{} : intern(second);
    const auto geometry_cookie = xcb_get_geometry(connection, id);
    const auto atom = [connection](xcb_intern_atom_cookie_t cookie) -> xcb_atom_t {
        std::unique_ptr<xcb_intern_atom_reply_t, decltype(&std::free)> reply(
            xcb_intern_atom_reply(connection, cookie, nullptr), &std::free);
        return reply ? reply->atom : xcb_atom_t{XCB_ATOM_NONE};
    };
    const auto state = atom(state_cookie);
    const auto first_atom = atom(first_cookie);
    const auto second_atom = second.empty() ? xcb_atom_t{XCB_ATOM_NONE} : atom(second_cookie);
    std::unique_ptr<xcb_get_geometry_reply_t, decltype(&std::free)> geometry(
        xcb_get_geometry_reply(connection, geometry_cookie, nullptr), &std::free);
    if (!state || !first_atom || (!second.empty() && !second_atom) || !geometry) return false;

    xcb_client_message_event_t event{};
    event.response_type = XCB_CLIENT_MESSAGE;
    event.format = 32;
    event.window = id;
    event.type = state;
    event.data.data32[0] = enabled ? 1 : 0; // EWMH add or remove.
    event.data.data32[1] = first_atom;
    event.data.data32[2] = second_atom;
    event.data.data32[3] = 1; // Application request.
    xcb_send_event(connection, false, geometry->root,
        XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY | XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT,
        reinterpret_cast<const char*>(&event));
    xcb_flush(connection);
    return true;
}

#endif

#ifdef Q_OS_WIN
void activate_window(HWND window) {
    const auto foreground = GetForegroundWindow();
    if (!foreground || foreground == window) return;
    const auto foreground_thread = GetWindowThreadProcessId(foreground, nullptr);
    const auto current_thread = GetCurrentThreadId();
    // A window raised by a hotkey or tray click can be visible without receiving keyboard input.
    if (!foreground_thread || foreground_thread == current_thread ||
        !SendMessageTimeoutW(foreground, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 100, nullptr) ||
        !AttachThreadInput(current_thread, foreground_thread, TRUE)) return;

    BringWindowToTop(window);
    SetActiveWindow(window);
    SetFocus(window);
    AttachThreadInput(current_thread, foreground_thread, FALSE);
}
#endif

void request_window_focus(QWidget* window) {
    window->activateWindow();
    if (!window->windowHandle()) return;
    window->windowHandle()->requestActivate();

#ifdef Q_OS_WIN
    activate_window(reinterpret_cast<HWND>(window->winId()));
#endif

#if defined(UNITODO_XCB) && QT_CONFIG(xcb)
    auto* connection = x11_connection();
    if (!connection) return;
    auto id = static_cast<xcb_window_t>(window->windowHandle()->winId());
    constexpr char name[] = "_NET_ACTIVE_WINDOW";
    auto atom = xcb_intern_atom(connection, true, sizeof(name) - 1, name);
    auto geometry = xcb_get_geometry(connection, id);
    std::unique_ptr<xcb_intern_atom_reply_t, decltype(&std::free)> atom_reply(
        xcb_intern_atom_reply(connection, atom, nullptr), &std::free);
    std::unique_ptr<xcb_get_geometry_reply_t, decltype(&std::free)> geometry_reply(
        xcb_get_geometry_reply(connection, geometry, nullptr), &std::free);
    if (!geometry_reply) return;
    clear_transparent_x11_padding(window, connection, id, *geometry_reply);
    if (!atom_reply || !atom_reply->atom) return;

    // A launcher command is an explicit request to focus this window.
    xcb_client_message_event_t event{};
    event.response_type = XCB_CLIENT_MESSAGE;
    event.format = 32;
    event.window = id;
    event.type = atom_reply->atom;
    event.data.data32[0] = 2; // EWMH pager or launcher source.
    xcb_send_event(connection, false, geometry_reply->root,
        XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY | XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT,
        reinterpret_cast<const char*>(&event));
    xcb_flush(connection);
#endif
}

bool has_window_focus(QWidget* window) {
    if (window->isActiveWindow()) return true;
#if defined(UNITODO_XCB) && QT_CONFIG(xcb)
    if (auto* connection = x11_connection(); connection && window->windowHandle()) {
        // Qt can miss the activation state of tool windows on XWayland.
        auto cookie = xcb_get_input_focus(connection);
        std::unique_ptr<xcb_get_input_focus_reply_t, decltype(&std::free)> focus(
            xcb_get_input_focus_reply(connection, cookie, nullptr), &std::free);
        return focus && focus->focus == window->windowHandle()->winId();
    }
#endif
    return false;
}

bool set_native_pin(QWidget* window, bool pinned) {
#ifdef Q_OS_WIN
    return SetWindowPos(reinterpret_cast<HWND>(window->winId()), pinned ? HWND_TOPMOST : HWND_NOTOPMOST,
        0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
#elif defined(UNITODO_XCB) && QT_CONFIG(xcb)
    return set_x11_window_state(window, pinned, "_NET_WM_STATE_ABOVE");
#else
    return false;
#endif
}

}

Window::Window(std::filesystem::path directory)
    : directory_(std::move(directory)), store_(directory_), view_(store_) {
    setWindowTitle("UniTodo");
    setMinimumSize(340, 250);
    setAttribute(Qt::WA_TranslucentBackground);
    setMouseTracking(true);
    setStyleSheet(window_style);
    new AltWindowDrag(this);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 10, 10, 8);
    layout->setSpacing(6);

    header_ = new QWidget(this);
    header_->installEventFilter(this);
    header_->setFixedHeight(24);
    auto* toolbar = new QHBoxLayout(header_);
    toolbar->setContentsMargins(0, 0, 0, 0);
    toolbar->setSpacing(5);

    auto* segments = new QFrame(header_);
    segments->setObjectName("segments");
    segments->setFixedHeight(24);
    auto* choices = new QHBoxLayout(segments);
    choices->setContentsMargins(1, 1, 1, 1);
    choices->setSpacing(0);
    pending_ = button("Pending", "Pending tasks", segments);
    all_ = button("All", "All tasks", segments);
    completed_ = button("Done", "Completed tasks", segments);
    auto filter_font = pending_->font();
    filter_font.setPointSizeF(10);
    int filter_width = 0;
    for (auto* control : {pending_, all_, completed_}) {
        control->setCheckable(true);
        control->setFont(filter_font);
        control->setFixedHeight(20);
        filter_width = std::max(filter_width, QFontMetrics(filter_font).horizontalAdvance(control->text()));
    }
    for (auto* control : {pending_, all_, completed_}) control->setFixedWidth(filter_width + 14);
    choices->addWidget(pending_);
    choices->addWidget(all_);
    choices->addWidget(completed_);
    connect(pending_, &QToolButton::clicked, this, [this] { select_filter(Filter::pending); });
    connect(all_, &QToolButton::clicked, this, [this] { select_filter(Filter::all); });
    connect(completed_, &QToolButton::clicked, this, [this] { select_filter(Filter::completed); });

    auto* add = button("+", "New task (a / o / O)", header_);
    add->setObjectName("addIcon");
    add->setFixedSize(24, 24);
    add->setAccessibleName("New task");
    sync_button_ = button({}, "Sync now (R)", header_);
    sync_button_->setObjectName("chrome");
    sync_button_->setIconSize({16, 16});
    sync_button_->setFixedSize(24, 24);
    sync_button_->setAccessibleName("Sync now (R)");
    pin_button_ = button({}, "Toggle always on top (Ctrl+Shift+P)", header_);
    pin_button_->setObjectName("chrome");
    pin_button_->setIconSize({16, 16});
    pin_button_->setFixedSize(24, 24);
    pin_button_->setCheckable(true);
    pin_button_->setAccessibleName("Always on top");
    auto* hide_button = button({}, "Hide window (:q)", header_);
    hide_button->setObjectName("chrome");
    hide_button->setIcon(close_icon());
    hide_button->setIconSize({16, 16});
    hide_button->setFixedSize(24, 24);
    hide_button->setAccessibleName("Hide window");
    toolbar->addWidget(segments);
    toolbar->addWidget(add);
    toolbar->addStretch();
    toolbar->addWidget(sync_button_);
    toolbar->addWidget(pin_button_);
    toolbar->addWidget(hide_button);
    layout->addWidget(header_);

    list_ = new QListWidget(this);
    list_->setAccessibleName("Tasks");
    list_->setMouseTracking(true);
    list_->setSelectionMode(QAbstractItemView::SingleSelection);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setItemDelegate(new TaskDelegate(list_));
    list_->installEventFilter(this);
    list_->viewport()->installEventFilter(this);
    layout->addWidget(list_, 1);

    mode_ = new QLabel(this);
    mode_->setObjectName("mode");
    auto mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPointSize(9);
    mode_->setFont(mono);
    mode_->installEventFilter(this);

    search_status_ = new QLabel(this);
    search_status_->setObjectName("chip");
    search_status_->setTextFormat(Qt::PlainText);
    search_status_->hide();
    search_status_->installEventFilter(this);

    status_ = new QLabel(this);
    status_->setObjectName("status");
    status_->setTextFormat(Qt::PlainText);
    status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    status_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    status_->installEventFilter(this);

    prompt_row_ = new QWidget(this);
    prompt_row_->installEventFilter(this);
    auto* composer = new QHBoxLayout(prompt_row_);
    composer->setContentsMargins(0, 0, 0, 0);
    composer->setSpacing(6);
    prompt_label_ = new QLabel(prompt_row_);
    prompt_label_->installEventFilter(this);
    input_ = new QLineEdit(prompt_row_);
    input_->setFixedHeight(39);
    input_->installEventFilter(this);
    auto* enter = button("↵", "Save or confirm (Enter)", prompt_row_);
    enter->setAccessibleName("Save or confirm");
    composer->addWidget(prompt_label_);
    composer->addWidget(input_, 1);
    composer->addWidget(enter);
    prompt_row_->hide();
    layout->addWidget(prompt_row_);

    auto* help = button("?", "Keyboard shortcuts and commands (?)", this);
    help->setObjectName("help");
    help->setFixedSize(20, 20);
    help->setAccessibleName("Keyboard shortcuts");

    auto* footer = new QHBoxLayout;
    footer->setContentsMargins(0, 0, 0, 0);
    footer->setSpacing(7);
    footer->addWidget(mode_);
    footer->addWidget(search_status_);
    footer->addWidget(status_, 1);
    footer->addWidget(help);
    layout->addLayout(footer);

    connect(list_, &QListWidget::currentRowChanged, this, [this](int index) {
        if (index >= 0 && index < static_cast<int>(view_.tasks.size())) {
            view_.select(index);
            refresh_selection();
        }
    });
    connect(list_, &QListWidget::itemDoubleClicked, this, [this](auto*) { action(Action::edit); });
    connect(add, &QToolButton::clicked, this, [this] { action(Action::add); });
    connect(enter, &QToolButton::clicked, this, [this] { accept_prompt(); });
    connect(input_, &QLineEdit::returnPressed, this, [this] { accept_prompt(); });
    connect(input_, &QLineEdit::textEdited, this, [this] { command_completion_.reset(); });
    connect(help, &QToolButton::clicked, this, &Window::keyboard_help);
    connect(sync_button_, &QToolButton::clicked, this, [this] { start_sync(true); });
    connect(pin_button_, &QToolButton::clicked, this, [this] { set_pinned(!pinned_); });
    connect(hide_button, &QToolButton::clicked, this, [this] { hide(); });

    auto* pin_shortcut = new QShortcut(QKeySequence("Ctrl+Shift+P"), this);
    pin_shortcut->setAutoRepeat(false);
    connect(pin_shortcut, &QShortcut::activated, this, [this] { set_pinned(!pinned_); });
    const std::pair<Qt::Key, QPoint> directions[] = {
        {Qt::Key_Left, {-window_step, 0}}, {Qt::Key_Right, {window_step, 0}},
        {Qt::Key_Up, {0, -window_step}}, {Qt::Key_Down, {0, window_step}},
    };
    auto bind_direction = [this](Qt::KeyboardModifiers modifiers, Qt::Key key, auto handler) {
        auto* shortcut = new QShortcut(QKeySequence(QKeyCombination(modifiers, key)), list_);
        shortcut->setContext(Qt::WidgetShortcut);
        connect(shortcut, &QShortcut::activated, this, handler);
    };
    for (const auto& [key, offset] : directions) {
        bind_direction(Qt::ControlModifier | Qt::ShiftModifier, key, [this, offset] { move_window(offset); });
        bind_direction(Qt::ControlModifier, key, [this, offset] { resize_window(offset); });
    }

    sync_soon_ = new QTimer(this);
    sync_soon_->setSingleShot(true);
    connect(sync_soon_, &QTimer::timeout, this, [this] { start_sync(); });
    poll_ = new QTimer(this);
    poll_->setInterval(1000);
    connect(poll_, &QTimer::timeout, this, [this] {
        if (!isVisible()) return;
        guarded([&] {
            auto version = store_.data_version();
            if (version != data_version_) {
                data_version_ = version;
                refresh();
            }
        });
    });
    periodic_sync_ = new QTimer(this);
    periodic_sync_->setInterval(10000);
    connect(periodic_sync_, &QTimer::timeout, this, [this] { start_sync(); });

    save_geometry_ = new QTimer(this);
    save_geometry_->setSingleShot(true);
    save_geometry_->setInterval(300);
    connect(save_geometry_, &QTimer::timeout, this, [this] {
        preferences_.setValue("geometry", saveGeometry());
    });

    opacity_ = std::clamp(preferences_.value("opacity", default_background_opacity).toDouble(), 0.5, 1.0);
    set_pinned(preferences_.value("pinned", true).toBool());
    resize(pinned_ ? QSize(438, 362) : QSize(710, 525));
    auto old_geometry = preferences_.value(pinned_ ? "overlayGeometry" : "windowGeometry");
    auto saved = preferences_.value("geometry", old_geometry).toByteArray();
    ensure_on_screen(this, saved.isEmpty() || !restoreGeometry(saved));
    data_version_ = store_.data_version();
    refresh();
}

Window::~Window() {
    if (isVisible()) preferences_.setValue("geometry", saveGeometry());
    if (sync_worker_) {
        sync_worker_->wait();
        delete sync_worker_;
    }
    delete quick_;
}

void Window::dispatch(const QString& command) {
    guarded([&] {
        if (command == "background") return;
        if (command == "quick") { quick_add(); return; }
        if (command == "toggle" && isVisible() && !isMinimized() && has_window_focus(this)) {
            hide();
            return;
        }
        if (command == "pin") { set_pinned(!pinned_); return; }
        if (command == "full") show_full();
        refresh();
        present(this);
    });
}

#ifdef Q_OS_WIN
void Window::set_windows_focus_handler(std::function<void(const QKeySequence&)> handler) {
    windows_focus_handler_ = std::move(handler);
}

void Window::set_windows_shortcuts(const QKeySequence& focus, const QKeySequence& quick) {
    windows_focus_shortcut_ = focus;
    windows_quick_shortcut_ = quick;
}

bool Window::capture_windows_shortcut(const QKeySequence& shortcut) {
    auto* capture = dynamic_cast<ShortcutCapture*>(QApplication::focusWidget());
    return capture && capture->window()->parentWidget() == this && capture->capture(shortcut);
}
#endif

void Window::set_pinned(bool pinned) {
    if (windowFlags().testFlag(Qt::FramelessWindowHint) && pinned_ == pinned) return;
    const bool visible = isVisible();
    const auto bounds = geometry();
    pinned_ = pinned;
    preferences_.setValue("pinned", pinned_);
    pin_button_->setChecked(pinned_);
    pin_button_->setIcon(pin_icon(pinned_));
    if (visible && set_native_pin(this, pinned_)) return;
    auto type = Qt::Window;
#ifdef Q_OS_LINUX
    if (QGuiApplication::platformName() != "xcb" && QSystemTrayIcon::isSystemTrayAvailable()) type = Qt::Tool;
#endif
    auto flags = type | Qt::FramelessWindowHint;
    if (pinned_) flags |= Qt::WindowStaysOnTopHint;
    setWindowFlags(flags);
#ifdef Q_OS_WIN
    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        const auto handle = reinterpret_cast<HWND>(winId());
        const auto style = GetWindowLongPtrW(handle, GWL_EXSTYLE);
        SetWindowLongPtrW(handle, GWL_EXSTYLE, (style | WS_EX_TOOLWINDOW) & ~WS_EX_APPWINDOW);
    }
#endif
    setGeometry(bounds);
    if (visible) present(this);
    update();
}

void Window::show_full() {
    set_pinned(false);
    resize(size().expandedTo(QSize(710, 525)));
    ensure_on_screen(this);
}

void Window::move_window(const QPoint& offset) {
    if (isMaximized() || isFullScreen()) return;
    if (auto* display = screen()) {
        setGeometry(fit_on_screen(geometry().translated(offset), display->availableGeometry()));
    }
}

void Window::resize_window(const QPoint& offset) {
    if (isMaximized() || isFullScreen() || !screen()) return;
    const auto bounds = geometry();
    const auto area = screen()->availableGeometry();
    const auto minimum = minimumSize().expandedTo(minimumSizeHint());
    const auto maximum = maximumSize().boundedTo({area.right() - bounds.left() + 1,
                                                  area.bottom() - bounds.top() + 1});
    const auto adjusted = [](int size, int change, int min_size, int max_size) {
        return size + std::clamp(change, std::min(0, min_size - size), std::max(0, max_size - size));
    };
    const QSize next(adjusted(width(), offset.x(), minimum.width(), maximum.width()),
                     adjusted(height(), offset.y(), minimum.height(), maximum.height()));
    if (next != size()) resize(next);
}

Qt::Edges Window::edges_at(const QPoint& position) const {
    return window_edges(position, size());
}

void Window::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && !isMaximized() && !isFullScreen()) {
        const auto edges = edges_at(event->position().toPoint());
        if (edges) {
            if (windowHandle()) windowHandle()->startSystemResize(edges);
            event->accept();
            return;
        }
        if (windowHandle() && windowHandle()->startSystemMove()) {
            event->accept();
            return;
        }
    }
    QWidget::mousePressEvent(event);
}

void Window::mouseMoveEvent(QMouseEvent* event) {
    if (!(event->buttons() & Qt::LeftButton)) {
        const auto edges = edges_at(event->position().toPoint());
        if (edges) setCursor(resize_cursor(edges));
        else unsetCursor();
    }
    QWidget::mouseMoveEvent(event);
}

void Window::leaveEvent(QEvent* event) {
    unsetCursor();
    QWidget::leaveEvent(event);
}

void Window::present(QWidget* window) {
#ifdef Q_OS_WIN
    const bool apply_pin = !window->isVisible();
#else
    constexpr bool apply_pin = true;
#endif
    ensure_on_screen(window);
    window->showNormal();
    window->raise();
    request_window_focus(window);
    if (window == this) {
        if (apply_pin && windowFlags().testFlag(Qt::WindowStaysOnTopHint) != pinned_) {
            set_native_pin(this, pinned_);
        }
        if (input_mode_ == Input::none) list_->setFocus();
        else input_->setFocus();
        sync_soon_->start(150);
    }
}

void Window::keyboard_help() {
    CardDialog dialog("Keyboard shortcuts", this);
    dialog.resize(570, 560);
    auto* layout = dialog.body();
    QLineEdit search(&dialog);
    search.setAccessibleName("Search keyboard shortcuts");
    QLabel status("j/k Move   gg/G First/last   / Search   Enter Open", &dialog);
    status.setObjectName("status");
    status.setTextFormat(Qt::PlainText);
    status.setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    ShortcutTable table(search, status, &dialog);
    table.setHeaderLabels({"Keys", "Action"});
    table.setColumnWidth(0, 200);
    table.setUniformRowHeights(true);
    table.setExpandsOnDoubleClick(false);
    table.setAlternatingRowColors(true);
    table.setStyleSheet("QTreeWidget { background: #17211e; alternate-background-color: #1e2b26; }"
                        "QTreeWidget::item:selected { background: #325548; color: #eff6f2; }"
                        "QHeaderView::section { background: #263e35; padding: 6px; border: 0; }");
    layout->addWidget(&table, 1);
    layout->addWidget(&search);
    layout->addWidget(&status);

    auto heading_for = [&](const QString& name) {
        auto* heading = new QTreeWidgetItem(&table, {name});
        heading->setFirstColumnSpanned(true);
        auto font = heading->font(0);
        font.setBold(true);
        heading->setFont(0, font);
        return heading;
    };
    auto add_row = [](QTreeWidgetItem* heading, const QString& keys, const QString& action) {
        auto* entry = new QTreeWidgetItem(heading, {keys, action});
        entry->setForeground(0, QColor("#adf3d2"));
        return entry;
    };
    auto section = [&](const QString& name, std::initializer_list<std::pair<QString, QString>> rows) {
        auto* heading = heading_for(name);
        for (const auto& [keys, action] : rows) {
            add_row(heading, keys, action);
        }
        heading->setExpanded(rows.size() <= 8);
    };
    section("Normal", {
        {"↑ / ↓   k / j", "Select the previous or next task"},
        {"L / H", "Switch forward or back through the filters"},
        {"a   o / O", "Add at the end, below or above"},
        {"e / E", "Edit title or task details"},
        {"Enter", "Complete or reopen"},
        {"d   u", "Delete or undo"},
        {"gg / G   Ctrl+u / Ctrl+d", "Jump to first or last, or scroll half a page"},
        {"J / K", "Move the selected task down or up"},
        {"V (Shift+v)", "Enter Visual Line mode"},
        {"yy / Space y", "Copy the current task as Markdown"},
        {"vag / Space vag", "Copy tasks in the current view as Markdown"},
        {"p / Space p", "Paste tasks from the clipboard"},
        {"/   n / N", "Search, or go to next or previous match"},
        {"R (Shift+r)", "Sync now"},
        {"?   :", "Show keyboard shortcuts or enter a command"},
        {"Tab / Shift+Tab", "Cycle completions while entering a command"},
    });
    auto* command_section = heading_for("Commands");
    for (auto commands : {common_commands(), std::span<const CommandInfo>(desktop_commands)}) {
        for (const auto& info : commands) {
            auto name = ":" + q(info.name);
            bool has_arguments = !info.arguments.empty();
            auto* row = add_row(command_section, has_arguments ? name + " " + q(info.arguments) : name,
                q(info.description));
            row->setData(0, Qt::UserRole, name);
            row->setData(0, Qt::UserRole + 1, has_arguments);
        }
    }
    add_row(command_section, ":yank all", "Copy all tasks as Markdown")->setData(0, Qt::UserRole, ":yank all");
    command_section->sortChildren(0, Qt::AscendingOrder);
    QString chosen_command;
    bool choose_arguments = false;
    connect(&table, &QTreeWidget::itemActivated, &dialog, [&](QTreeWidgetItem* item) {
        if (item->childCount()) {
            item->setExpanded(!item->isExpanded());
            return;
        }
        chosen_command = item->data(0, Qt::UserRole).toString();
        choose_arguments = item->data(0, Qt::UserRole + 1).toBool();
        if (!chosen_command.isEmpty()) dialog.accept();
    });
    section("Visual Line", {
        {"↑ / ↓   k / j", "Extend or shrink the task selection"},
        {"y / Space y", "Copy selected tasks as Markdown"},
        {"d", "Delete selected tasks"},
        {"Enter", "Complete or reopen selected tasks"},
        {"Esc / V", "Return to Normal mode"},
    });
    section("Insert", {
        {"Enter", "Save the current title"},
        {"Esc", "Cancel and return to Normal"},
    });
#ifdef Q_OS_WIN
    const auto shortcut_label = [this](const QKeySequence& shortcut) {
        if (!windows_focus_handler_) return QStringLiteral("Disabled");
        return shortcut.isEmpty() ? QStringLiteral("Unavailable") : focus_shortcut_label(shortcut);
    };
#endif
    section("Window", {
#ifdef Q_OS_WIN
        {shortcut_label(windows_focus_shortcut_), "Show and focus UniTodo"},
        {shortcut_label(windows_quick_shortcut_), "Quick add"},
#else
        {preferences_.value("focusShortcutHint", focus_shortcut_label(default_focus_shortcut())).toString(), "Show and focus UniTodo"},
        {"Super+Shift+O", "Toggle always on top"},
        {"Super+Shift+A", "Quick add"},
#endif
        {"Ctrl+Shift+P", "Toggle always on top inside UniTodo"},
        {"Ctrl+Shift+arrow", "Move the window from the task list"},
        {"Ctrl+←/→   Ctrl+↑/↓", "Resize the right or bottom edge"},
        {"Alt+left drag", "Drag from anywhere in the window"},
    });
    TextDialogButtons buttons(QDialogButtonBox::Close, &dialog);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(&buttons);
    table.setCurrentItem(table.topLevelItem(0));
    table.setFocus();
    center_dialog(dialog, this);
    auto result = dialog.exec();
    if (input_mode_ == Input::none) list_->setFocus();
    else input_->setFocus();
    if (result == QDialog::Accepted && !chosen_command.isEmpty()) {
        if (choose_arguments) {
            prompt(Input::command);
            input_->setText(chosen_command.mid(1) + " ");
        } else guarded([&] { command(parse_command(u(chosen_command), desktop_commands)); });
    }
}

void Window::paintEvent(QPaintEvent*) {
    paint_window_frame(this, opacity_);
}

void Window::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::ActivationChange) {
        update();
        if (sync_soon_ && isVisible() && isActiveWindow()) sync_soon_->start(150);
    }
}

void Window::closeEvent(QCloseEvent* event) {
    hide();
    event->ignore();
}

#if defined(UNITODO_XCB) && QT_CONFIG(xcb)
void Window::set_tray_available(bool available) {
    tray_available_ = available;
    if (isVisible()) {
        set_x11_window_state(this, tray_available_, "_NET_WM_STATE_SKIP_TASKBAR", "_NET_WM_STATE_SKIP_PAGER");
    }
}
#endif

void Window::showEvent(QShowEvent* event) {
#if defined(UNITODO_XCB) && QT_CONFIG(xcb)
    if (auto* surface = windowHandle(); surface && x11_connection()) {
        set_transparent_x11_background(surface);
        // Let Qt map the window before asking the window manager to update its state.
        QTimer::singleShot(0, this, [this] { set_tray_available(tray_available_); });
    }
#endif
    QWidget::showEvent(event);
    poll_->start();
    periodic_sync_->start();
}

void Window::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    poll_->stop();
    periodic_sync_->stop();
    save_geometry_->stop();
    preferences_.setValue("geometry", saveGeometry());
}

void Window::moveEvent(QMoveEvent* event) {
    QWidget::moveEvent(event);
    if (isVisible()) save_geometry_->start();
}

void Window::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (isVisible()) save_geometry_->start();
}

bool Window::eventFilter(QObject* object, QEvent* event) {
    if (event->type() == QEvent::MouseButtonPress) {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() == Qt::LeftButton && windowHandle()) {
            const bool chrome = object == header_ || object == mode_ || object == status_ ||
                object == search_status_ || object == prompt_label_ || object == prompt_row_;
            if (chrome) return windowHandle()->startSystemMove();
            if (list_ && object == list_->viewport()) {
                auto* item = list_->itemAt(mouse->position().toPoint());
                if (!item || !item->data(completion_role).isValid()) {
                    return windowHandle()->startSystemMove();
                }
            }
        }
    }
    if (list_ && object == list_->viewport() && event->type() == QEvent::MouseButtonRelease) {
        auto* mouse = static_cast<QMouseEvent*>(event);
        auto at = mouse->position().toPoint();
        auto* item = list_->itemAt(at);
        if (item && item->data(completion_role).isValid() && mouse->button() == Qt::LeftButton &&
            at.x() <= list_->visualItemRect(item).left() + 33) {
            view_.select(list_->row(item));
            action(Action::toggle);
            return true;
        }
    }
    if (event->type() != QEvent::KeyPress) return QWidget::eventFilter(object, event);
    auto* key = static_cast<QKeyEvent*>(event);
    if (object == input_) {
        if (key->key() == Qt::Key_Escape) { cancel_prompt(); return true; }
        if (key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab) {
            if (input_mode_ == Input::command) {
                const bool backwards = key->key() == Qt::Key_Backtab || key->modifiers().testFlag(Qt::ShiftModifier);
                input_->setText(q(command_completion_.cycle(u(input_->text()), backwards, desktop_commands)));
            }
            return true;
        }
        return false;
    }
    if (object == list_) {
        const auto modifiers = key->modifiers() & ~Qt::KeypadModifier;
        if (modifiers == Qt::NoModifier) {
            switch (key->key()) {
                case Qt::Key_Up: action(Action::up); return true;
                case Qt::Key_Down: action(Action::down); return true;
                default: break;
            }
        }
        if ((key->key() == Qt::Key_Question || key->text() == "?") &&
            !modifiers.testAnyFlags(Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) {
            keyboard_help();
            return true;
        }
        auto name = key_name(*key);
        if (!name.isEmpty()) {
            action(keys_.feed(u(name)));
            return true;
        }
    }
    return QWidget::eventFilter(object, event);
}

void Window::select_filter(Filter filter) {
    guarded([&] {
        view_.query.filter = filter;
        view_.cancel_visual();
        keys_.reset();
        refresh();
    });
}

void Window::refresh(std::string_view prefer) {
    view_.reload(prefer);
    const QSignalBlocker block(list_);
    list_->clear();
    for (const auto& task : view_.tasks) {
        auto* item = new QListWidgetItem(q(task.title), list_);
        item->setData(completion_role, task.completed);
        QStringList tags;
        for (const auto& tag : task.tags) tags.push_back("#" + q(tag));
        item->setData(tags_role, tags.join("   "));
        if (!task.note.empty()) item->setToolTip(q(task.note).toHtmlEscaped());
    }
    if (view_.tasks.empty()) {
        QString label = "No tasks here";
        if (!view_.query.search.empty() || !view_.query.tag.empty()) label = "No matching tasks";
        else if (view_.query.filter == Filter::pending) label = "No pending tasks · L for All";
        auto* empty = new QLabel(label, list_);
        empty->setObjectName("empty");
        empty->setContentsMargins(12, 9, 0, 9);
        auto* item = new QListWidgetItem(list_);
        item->setFlags(Qt::NoItemFlags);
        item->setSizeHint({100, 39});
        list_->setItemWidget(item, empty);
    }
    pending_->setChecked(view_.query.filter == Filter::pending);
    all_->setChecked(view_.query.filter == Filter::all);
    completed_->setChecked(view_.query.filter == Filter::completed);
    QStringList active;
    if (!view_.query.search.empty()) active.push_back("/" + q(view_.query.search));
    if (!view_.query.tag.empty()) active.push_back("#" + q(view_.query.tag));
    search_status_->setText(active.join("  "));
    search_status_->setVisible(!active.empty());
    refresh_selection();
}

void Window::refresh_selection() {
    const QSignalBlocker block(list_);
    list_->setCurrentRow(view_.row());
    for (int index = 0; index < static_cast<int>(view_.tasks.size()); ++index) {
        list_->item(index)->setData(range_role, view_.visual() && view_.is_selected(index));
    }
    if (auto* item = list_->currentItem()) list_->scrollToItem(item);
    update_status();
}

void Window::update_status() {
    QString mode = view_.visual() ? "VISUAL LINE" : "NORMAL";
    if (input_mode_ == Input::search) mode = "SEARCH";
    else if (input_mode_ == Input::command) mode = "COMMAND";
    else if (input_mode_ != Input::none) mode = "INSERT";
    if (!keys_.prefix().empty()) mode += "  " + q(keys_.prefix());
    mode_->setText(mode);
    status_->setText(transient_);
    status_->setToolTip(transient_);
    auto state = SyncIndicator::idle;
    QString description = "Local";
    if (syncing_) {
        state = SyncIndicator::syncing;
        description = "Syncing…";
    } else if (!sync_error_.isEmpty()) {
        state = SyncIndicator::failed;
        description = "Sync failed\n" + sync_error_;
    } else if (std::filesystem::exists(directory_ / "sync.json") && !load_config(directory_).url.empty()) {
        auto info = store_.status();
        if (info.queued) {
            state = SyncIndicator::queued;
            description = QString("%1 queued").arg(info.queued);
        } else if (!info.synced_at.empty()) {
            state = SyncIndicator::synced;
            description = "Synced";
        } else description = "Ready to sync";
    }
    const auto& icon = sync_icon(state);
    if (sync_button_->icon().cacheKey() != icon.cacheKey()) sync_button_->setIcon(icon);
    sync_button_->setAccessibleDescription(description);
    sync_button_->setToolTip(description.toHtmlEscaped().replace('\n', "<br>") + "<br>Sync now (R)");
}

void Window::message(const QString& text) {
    transient_ = text;
    update_status();
    QTimer::singleShot(3600, this, [this, text] {
        if (transient_ == text) {
            transient_.clear();
            update_status();
        }
    });
}

void Window::guarded(const std::function<void()>& work) {
    try {
        work();
    } catch (const std::exception& error) {
        status_->setText(q(error.what()));
        status_->setToolTip(q(error.what()));
    }
}

void Window::prompt(Input mode) {
    input_mode_ = mode;
    command_completion_.reset();
    input_id_ = view_.current() ? view_.current()->id : std::string{};
    input_->clear();
    input_->setPlaceholderText({});
    switch (mode) {
        case Input::edit:
            if (!view_.current()) return cancel_prompt();
            prompt_label_->setText("Edit");
            input_->setText(q(view_.current()->title));
            input_->selectAll();
            break;
        case Input::search:
            prompt_label_->setText("/");
            input_->setText(q(view_.query.search));
            input_->selectAll();
            break;
        case Input::command:
            prompt_label_->setText(":");
            break;
        default:
            prompt_label_->setText("Add");
            input_->setPlaceholderText("Task title");
            break;
    }
    prompt_row_->show();
    input_->setFocus();
    update_status();
}

void Window::cancel_prompt() {
    input_mode_ = Input::none;
    prompt_row_->hide();
    list_->setFocus();
    keys_.reset();
    update_status();
}

void Window::accept_prompt() {
    guarded([&] {
        auto value = u(input_->text());
        auto mode = input_mode_;
        if (mode == Input::command) {
            auto parsed = parse_command(value, desktop_commands);
            cancel_prompt();
            command(parsed);
        } else if (mode == Input::search) {
            cancel_prompt();
            view_.search(value);
            refresh();
        } else if (mode == Input::edit) {
            store_.edit({input_id_}, {{"title", value}});
            cancel_prompt();
            changed(input_id_);
        } else if (mode != Input::none) {
            std::string_view anchor = (mode == Input::below || mode == Input::above)
                ? std::string_view(input_id_) : std::string_view{};
            auto task = store_.add({{value, false, {}, {}}}, anchor, mode == Input::above).front();
            if (view_.query.filter == Filter::completed) view_.query.filter = Filter::pending;
            cancel_prompt();
            changed(task.id);
        }
    });
}

void Window::action(Action action) {
    guarded([&] {
        if (view_.navigate(action, std::max(1, list_->height() / 78))) {
            refresh_selection();
            return;
        }
        if (view_.visual() && keys_.prefix() == "y") { keys_.reset(); action = Action::yank; }
        switch (action) {
            case Action::none: update_status(); return;
            case Action::previous_filter:
            case Action::next_filter:
                select_filter(cycle_filter(view_.query.filter, action == Action::previous_filter));
                return;
            case Action::edit: prompt(Input::edit); return;
            case Action::details: details(); return;
            case Action::add: prompt(Input::add); return;
            case Action::above: prompt(Input::above); return;
            case Action::below: prompt(Input::below); return;
            case Action::search: prompt(Input::search); return;
            case Action::command: prompt(Input::command); return;
            case Action::sync: start_sync(true); return;
            case Action::visual: view_.toggle_visual(); refresh_selection(); return;
            case Action::escape:
                if (view_.visual()) view_.cancel_visual();
                else if (!view_.query.search.empty()) view_.search({});
                refresh();
                return;
            case Action::toggle:
                if (view_.current()) store_.complete(view_.selected_ids());
                break;
            case Action::remove:
                if (view_.current()) store_.remove(view_.selected_ids());
                break;
            case Action::undo:
                if (!store_.undo()) { message("Nothing to undo"); return; }
                break;
            case Action::move_up:
            case Action::move_down: {
                if (view_.query.sort != Sort::manual) throw InputError("Use :sort manual before moving tasks");
                const int neighbor = view_.row() + (action == Action::move_up ? -1 : 1);
                if (!view_.current() || neighbor < 0 || neighbor >= static_cast<int>(view_.tasks.size())) return;
                store_.move(view_.current()->id, view_.tasks[neighbor].id);
                break;
            }
            case Action::yank:
            case Action::yank_view:
                if (action == Action::yank_view) copy_tasks(view_.tasks);
                else copy_tasks(view_.selected_tasks());
                view_.cancel_visual();
                refresh_selection();
                return;
            case Action::paste: {
                auto drafts = parse_markdown(u(QApplication::clipboard()->text()), true);
                if (drafts.empty()) { message("Clipboard is empty"); return; }
                auto tasks = store_.add(drafts, view_.current() ? view_.current()->id : "");
                changed(tasks.front().id);
                return;
            }
            default: return;
        }
        view_.cancel_visual();
        changed();
    });
}

void Window::command(const Command& command) {
    if (view_command(view_, command)) { refresh(); return; }
    if (command.name == "q") hide();
    else if (command.name == "w" || command.name == "sync") start_sync(true);
    else if (command.name == "pin" || command.name == "nopin") set_pinned(command.name == "pin");
    else if (command.name == "full") show_full();
    else if (command.name == "details") details();
    else if (command.name == "prefs") desktop_preferences();
    else if (command.name == "settings") settings();
    else if (command.name == "import") {
        if (command.argument == "text") import_markdown_text();
        else if (command.argument.empty() || command.argument == "file") import_file();
        else throw InputError("Use :import file or :import text");
    }
    else if (command.name == "backup") backup();
    else if (command.name == "quit") QApplication::quit();
    else if (command.name == "opacity") {
        std::size_t used = 0;
        double value = std::stod(command.argument, &used);
        if (used != command.argument.size() || !std::isfinite(value) || value < 0.5 || value > 1.0) {
            throw InputError("Opacity must be between 0.5 and 1.0");
        }
        opacity_ = value;
        preferences_.setValue("opacity", value);
        update();
    } else if (command.name == "yank" && command.argument == "all") {
        copy_tasks(store_.list({Filter::all, Sort::manual, {}, {}}));
    } else if (command.name == "yank" && command.argument.empty()) {
        copy_tasks(view_.selected_tasks());
    } else if (!command.name.empty()) {
        throw InputError("Unknown command: " + command.name);
    }
}

void Window::changed(std::string_view prefer) {
    refresh(prefer);
    sync_soon_->start(200);
}

void Window::start_sync(bool manual) {
    guarded([&] {
        if (syncing_) { queued_sync_ = true; return; }
        if (load_config(directory_).url.empty()) {
            if (manual) message("Set up sync with :settings");
            return;
        }
        syncing_ = true;
        update_status();
        auto result = std::make_shared<QString>();
        sync_worker_ = QThread::create([directory = directory_, result] {
            try { synchronize(directory); }
            catch (const std::exception& error) { *result = q(error.what()); }
        });
        connect(sync_worker_, &QThread::finished, this, [this, result] {
            sync_worker_->deleteLater();
            sync_worker_ = nullptr;
            syncing_ = false;
            sync_error_ = *result;
            guarded([&] { refresh(); });
            if (queued_sync_) {
                queued_sync_ = false;
                sync_soon_->start(200);
            }
        });
        sync_worker_->start();
    });
}

void Window::copy_tasks(const std::vector<Task>& tasks) {
    if (tasks.empty()) { message("No tasks to copy"); return; }
    QApplication::clipboard()->setText(q(markdown(tasks)));
    message(QString("Copied %1").arg(tasks.size()));
}

void Window::details() {
    if (!view_.current()) return;
    auto task = *view_.current();
    CardDialog dialog("Task details", this);
    dialog.resize(420, 310);
    auto* layout = dialog.body();
    QFormLayout form;
    form.setContentsMargins(0, 0, 0, 0);
    form.setSpacing(8);
    QLineEdit title(q(task.title), &dialog);
    QTextEdit note(q(task.note), &dialog);
    note.setAcceptRichText(false);
    note.setPlainText(q(task.note));
    QStringList words;
    for (const auto& tag : task.tags) words << q(tag);
    QLineEdit tags(words.join(", "), &dialog);
    tags.setPlaceholderText("Comma-separated tags");
    form.addRow("Title", &title);
    form.addRow("Note", &note);
    form.addRow("Tags", &tags);
    TextDialogButtons buttons(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    layout->addLayout(&form);
    layout->addWidget(&buttons);
    auto* save_shortcut = new QShortcut(&dialog);
    save_shortcut->setKeys({QKeySequence(Qt::CTRL | Qt::Key_Return), QKeySequence(Qt::CTRL | Qt::Key_Enter)});
    connect(save_shortcut, &QShortcut::activated, buttons.button(QDialogButtonBox::Save), &QPushButton::click);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        try {
            Json changes = Json::object();
            if (u(title.text()) != task.title) changes["title"] = u(title.text());
            if (u(note.toPlainText()) != task.note) changes["note"] = u(note.toPlainText());
            if (tags.text() != words.join(", ")) {
                std::vector<std::string> values;
                for (const auto& tag : tags.text().split(',')) {
                    auto value = trim(u(tag));
                    if (!value.empty()) values.push_back(std::move(value));
                }
                changes["tags"] = values;
            }
            if (!changes.empty()) store_.edit({task.id}, changes);
            dialog.accept();
            changed(task.id);
        } catch (const std::exception& error) {
            show_notice(&dialog, "Task details", q(error.what()));
        }
    });
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    note.setFocus();
    center_dialog(dialog, this);
    dialog.exec();
}

void Window::desktop_preferences() {
    const auto original_opacity = opacity_;
    const bool original_autostart = login_autostart_enabled();
    CardDialog dialog("Desktop preferences", this);
    auto* layout = dialog.body();
    SettingsForm form(dialog);
    QWidget transparency_controls(&dialog);
    auto* controls = new QHBoxLayout(&transparency_controls);
    controls->setContentsMargins(0, 0, 0, 0);
    controls->setSpacing(8);
    QSlider transparency(Qt::Horizontal, &transparency_controls);
    transparency.setAccessibleName("Background transparency");
    transparency.setRange(0, 50);
    transparency.setValue(qRound((1.0 - opacity_) * 100));
    QLabel percent(QString("%1%").arg(transparency.value()), &transparency_controls);
    percent.setMinimumWidth(percent.fontMetrics().horizontalAdvance("50%"));
    percent.setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    controls->addWidget(&transparency, 1);
    controls->addWidget(&percent);
    form.add_row("Transparency", transparency_controls, &transparency);
    connect(&transparency, &QSlider::valueChanged, &dialog, [&](int value) {
        percent.setText(QString("%1%").arg(value));
        opacity_ = 1.0 - value / 100.0;
        update();
    });

    CardCheckBox autostart("Start and show tasks at login", &dialog);
    autostart.setChecked(original_autostart);
    form.add_row("Login", autostart);

    ShortcutCapture focus(&dialog);
    QLabel feedback(&dialog);
    feedback.setTextFormat(Qt::PlainText);
    feedback.setWordWrap(true);
    feedback.hide();
    auto show_feedback = [&](const QString& text) {
        feedback.setText(text);
        feedback.show();
    };
    QKeySequence original_shortcut;
    try {
#ifdef Q_OS_WIN
        if (!windows_focus_handler_) throw InputError("Global shortcuts are disabled");
#endif
#ifdef Q_OS_WIN
        original_shortcut = windows_focus_shortcut_.isEmpty() ? configured_focus_shortcut() : windows_focus_shortcut_;
#else
        original_shortcut = configured_focus_shortcut();
#endif
        focus.set_shortcut(original_shortcut);
    } catch (const std::exception& error) {
        focus.setEnabled(false);
        show_feedback(q(error.what()));
    }
    form.add_row("Focus shortcut", focus);
    QLabel keys("j/k Move   h/l Adjust   R Reset   Ctrl+Enter Save", &dialog);
    keys.setObjectName("status");
    TextDialogButtons buttons(QDialogButtonBox::Save | QDialogButtonBox::Cancel | QDialogButtonBox::Reset, &dialog);
    layout->addWidget(&feedback);
    layout->addWidget(&keys);
    layout->addWidget(&buttons);
    auto* reset = buttons.button(QDialogButtonBox::Reset);
    connect(reset, &QPushButton::clicked, &dialog, [&] {
        transparency.setValue(default_transparency_percent);
        autostart.setChecked(default_login_autostart);
        if (focus.isEnabled()) focus.set_shortcut(default_focus_shortcut());
        show_feedback("Defaults selected. Save to apply.");
    });

    QList<QWidget*> options{&transparency, &autostart};
    if (focus.isEnabled()) options.append(&focus);
    auto move_focus = [&](bool backwards) {
        auto current = options.indexOf(dialog.focusWidget());
        if (current < 0) current = backwards ? 0 : options.size() - 1;
        auto step = backwards ? options.size() - 1 : 1;
        options[(current + step) % options.size()]->setFocus();
    };
    auto bind = [&](QWidget* parent, const QList<QKeySequence>& sequences, auto handler) {
        auto* shortcut = new QShortcut(parent);
        shortcut->setKeys(sequences);
        if (parent != &dialog) shortcut->setContext(Qt::WidgetShortcut);
        connect(shortcut, &QShortcut::activated, &dialog, handler);
    };
    bind(&dialog, {QKeySequence(Qt::Key_J), QKeySequence(Qt::Key_Down)}, [&] { move_focus(false); });
    bind(&dialog, {QKeySequence(Qt::Key_K), QKeySequence(Qt::Key_Up)}, [&] { move_focus(true); });
    bind(&transparency, {QKeySequence(Qt::Key_H)}, [&] { transparency.triggerAction(QAbstractSlider::SliderSingleStepSub); });
    bind(&transparency, {QKeySequence(Qt::Key_L)}, [&] { transparency.triggerAction(QAbstractSlider::SliderSingleStepAdd); });
    bind(&autostart, {QKeySequence(Qt::Key_Return), QKeySequence(Qt::Key_Enter)}, [&] { autostart.click(); });
    bind(&dialog, {QKeySequence(Qt::SHIFT | Qt::Key_R)}, [&] { reset->click(); });
    bind(&dialog, {QKeySequence(Qt::CTRL | Qt::Key_Return), QKeySequence(Qt::CTRL | Qt::Key_Enter)}, [&] {
        buttons.button(QDialogButtonBox::Save)->click();
    });
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        const bool autostart_changed = autostart.isChecked() != original_autostart;
        const auto shortcut = focus.shortcut();
        try {
            if (autostart_changed) set_login_autostart(autostart.isChecked());
            try {
                if (focus.isEnabled() && shortcut != original_shortcut) {
#ifdef Q_OS_WIN
                    windows_focus_handler_(shortcut);
#elif defined(Q_OS_LINUX)
                    set_gnome_focus_shortcut(shortcut);
                    preferences_.setValue("focusShortcutHint", focus_shortcut_label(shortcut));
#endif
                }
            } catch (...) {
                if (autostart_changed) set_login_autostart(original_autostart);
                throw;
            }
            preferences_.setValue("opacity", opacity_);
            dialog.accept();
        } catch (const std::exception& error) {
            show_feedback(q(error.what()));
        }
    });
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    transparency.setFocus();
    if (form.exec() != QDialog::Accepted) {
        opacity_ = original_opacity;
        update();
    }
}

void Window::settings() {
    auto config = load_config(directory_);
    CardDialog dialog("Sync settings", this);
    SettingsForm form(dialog);
    QLineEdit url(q(config.url), &dialog);
    url.setPlaceholderText("https://todo.example.com");
    QLineEdit token(q(config.token), &dialog);
    token.setEchoMode(QLineEdit::Password);
    QWidget certificate_controls(&dialog);
    auto* controls = new QHBoxLayout(&certificate_controls);
    controls->setContentsMargins(0, 0, 0, 0);
    controls->setSpacing(8);
    CardCheckBox use_ca("Use a private CA", &certificate_controls);
    use_ca.setChecked(!config.ca.empty());
    QPushButton choose_ca("Choose PEM…", &certificate_controls);
    choose_ca.setFixedHeight(settings_control_height(dialog));
    controls->addWidget(&use_ca);
    controls->addStretch(1);
    controls->addWidget(&choose_ca);
    form.add_row("Server URL", url);
    form.add_row("Token", token);
    form.add_row("Certificate", certificate_controls, &use_ca);
    TextDialogButtons buttons(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    dialog.body()->addWidget(&buttons);
    connect(&choose_ca, &QPushButton::clicked, &dialog, [&] {
        auto path = QFileDialog::getOpenFileName(&dialog, "Choose a CA certificate", {}, "PEM (*.pem *.crt);;All files (*)");
        if (path.isEmpty()) return;
        try {
            config.ca = read_file(fs_path(path), 128 * 1024);
            use_ca.setChecked(true);
        } catch (const std::exception& error) {
            show_notice(&dialog, "Certificate", q(error.what()));
        }
    });
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        try {
            auto endpoint = u(url.text());
            if (trim(endpoint).empty()) save_config(directory_, {});
            else {
                if (use_ca.isChecked() && config.ca.empty()) throw InputError("Choose the PEM CA certificate");
                save_config(directory_, {endpoint, u(token.text()), use_ca.isChecked() ? config.ca : ""});
            }
            sync_error_.clear();
            dialog.accept();
            update_status();
            sync_soon_->start(100);
        } catch (const std::exception& error) {
            show_notice(&dialog, "Sync settings", q(error.what()));
        }
    });
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form.exec();
}

void Window::import_file() {
    auto path = QFileDialog::getOpenFileName(this, "Import Markdown tasks", {}, "Markdown (*.md *.markdown);;All files (*)");
    if (path.isEmpty()) return;
    auto tasks = store_.add(parse_markdown(read_file(fs_path(path), sync_body_limit)));
    changed();
    message(QString("Imported %1").arg(tasks.size()));
}

void Window::import_markdown_text() {
    CardDialog dialog("Import Markdown text", this);
    dialog.resize(490, 320);
    auto* layout = dialog.body();
    QTextEdit editor(&dialog);
    editor.setAcceptRichText(false);
    editor.setAccessibleName("Markdown tasks");
    editor.setPlaceholderText("- [ ] Task\n- [x] Completed task");
    layout->addWidget(&editor, 1);

    QLabel feedback(&dialog);
    feedback.setTextFormat(Qt::PlainText);
    feedback.setWordWrap(true);
    feedback.hide();
    layout->addWidget(&feedback);
    auto error = [&](const QString& text) {
        feedback.setText(text);
        feedback.show();
    };

    TextDialogButtons buttons(QDialogButtonBox::Cancel, &dialog);
    auto* paste = buttons.addButton("Paste", QDialogButtonBox::ActionRole);
    auto* import = buttons.addButton("Import", QDialogButtonBox::AcceptRole);
    auto* submit = new QShortcut(QKeySequence("Ctrl+Return"), &dialog);
    connect(submit, &QShortcut::activated, import, &QPushButton::click);
    layout->addWidget(&buttons);
    connect(paste, &QPushButton::clicked, &dialog, [&] {
        const auto text = QApplication::clipboard()->text();
        if (text.isEmpty()) { error("The clipboard has no text"); return; }
        editor.insertPlainText(text);
        editor.setFocus();
    });
    connect(&editor, &QTextEdit::textChanged, &feedback, &QLabel::hide);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    std::string first;
    std::size_t count = 0;
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        try {
            auto text = u(editor.toPlainText());
            if (text.size() > sync_body_limit) throw InputError("Markdown is too large");
            auto drafts = parse_markdown(text);
            if (drafts.empty()) throw InputError("Enter Markdown task checkboxes such as - [ ] Task");
            auto tasks = store_.add(drafts);
            count = tasks.size();
            first = std::move(tasks.front().id);
            dialog.accept();
        } catch (const std::exception& issue) {
            error(q(issue.what()));
        }
    });
    editor.setFocus();
    center_dialog(dialog, this);
    if (dialog.exec() == QDialog::Accepted) {
        changed(first);
        message(QString("Imported %1").arg(count));
    }
}

void Window::backup() {
    auto path = QFileDialog::getSaveFileName(this, "Back up tasks", "unitodo-backup.sqlite3", "SQLite (*.sqlite3)",
                                             nullptr, QFileDialog::DontConfirmOverwrite);
    if (path.isEmpty()) return;
    store_.backup(fs_path(path));
    message("Backup saved");
}

void Window::quick_add() {
    if (quick_) { present(quick_); return; }
    auto* dialog = new CardDialog("Quick add", nullptr, Qt::Tool | Qt::WindowStaysOnTopHint);
    quick_ = dialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setMinimumWidth(360);
    auto* body = dialog->body();
    body->setSpacing(8);
    auto* title = new QLineEdit(dialog);
    title->setPlaceholderText("Task title");
    auto* hint = new QLabel("Enter to add  ·  Esc to cancel", dialog);
    hint->setObjectName("summary");
    hint->setTextFormat(Qt::PlainText);
    body->addWidget(title);
    body->addWidget(hint);
    connect(dialog, &QObject::destroyed, this, [this] { quick_ = nullptr; });
    connect(title, &QLineEdit::returnPressed, dialog, [this, title, hint, dialog] {
        try {
            auto task = store_.add({{u(title->text()), false, {}, {}}}).front();
            dialog->accept();
            guarded([&] { changed(task.id); });
        } catch (const std::exception& error) {
            hint->setText(q(error.what()));
        }
    });
    center_dialog(*dialog, nullptr, true);
    present(dialog);
    title->setFocus();
}

}
