#include "window.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QMouseEvent>
#include <QFrame>
#include <QSizeGrip>
#include <QStyledItemDelegate>
#include <QTextEdit>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <memory>

namespace todo {
namespace {

constexpr int completion_role = Qt::UserRole + 1;
constexpr int tags_role = Qt::UserRole + 2;
constexpr int range_role = Qt::UserRole + 3;

const QString window_style = QStringLiteral(R"css(
    QWidget { color: #e3ece8; }
    QLabel#brand { font-size: 20px; font-weight: 650; color: #ebf5ef; }
    QLabel#summary { color: #a4b6b0; }
    QLabel#mode { color: #8be0ba; }
    QLabel#sync { color: #abbbb4; }
    QLabel#empty { color: #92a49d; }
    QDialog { background: #182220; }
    QToolButton, QPushButton {
        color: #dfede6; background: rgba(55, 74, 67, 105);
        padding: 6px 10px; border: 1px solid transparent; border-radius: 6px;
    }
    QToolButton:hover, QPushButton:hover { background: #31433d; }
    QToolButton:checked { color: #adf3d2; background: #263e35; }
    QToolButton#add, QPushButton#primary { color: #0b2118; background: #90e0bb; font-weight: 600; }
    QToolButton#add:hover, QPushButton#primary:hover { background: #b1f0d3; }
    QToolButton#chrome {
        background: transparent; padding: 4px 8px; font-size: 15px;
    }
    QToolButton#chrome:hover { background: #32413b; }
    QLineEdit, QTextEdit {
        color: #eef7f2; background: #182924; selection-background-color: #4e7867;
        border: 1px solid #48685a; border-radius: 6px; padding: 7px 9px;
    }
    QListWidget { background: transparent; border: 0; outline: 0; padding: 0; }
    QScrollBar:vertical { background: transparent; width: 7px; margin: 0; }
    QScrollBar::handle:vertical { background: #536961; border-radius: 3px; min-height: 25px; }
    QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
    QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
    QMenu { background: #1e2b26; border: 1px solid #43564d; padding: 4px; }
    QMenu::item { padding: 6px 24px 6px 10px; }
    QMenu::item:selected { background: #334b40; }
    QMenu::separator { height: 1px; background: #3b5147; margin: 3px 8px; }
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

QFrame* rule(QWidget* parent) {
    auto* line = new QFrame(parent);
    line->setFixedHeight(1);
    line->setStyleSheet("background: rgba(132, 175, 157, 58);");
    return line;
}

class TaskDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex& index) const override {
        return {100, index.data(tags_role).toString().isEmpty() ? 39 : 53};
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& item, const QModelIndex& index) const override {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const auto rect = item.rect.adjusted(1, 2, -2, -2);
        const bool cursor = item.state.testFlag(QStyle::State_Selected);
        const bool selected = index.data(range_role).toBool();
        const bool done = index.data(completion_role).toBool();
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
        if (done) {
            painter->setPen(QPen(QColor("#bdf2d5"), 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            QPolygon check;
            check << checkbox.topLeft() + QPoint(3, 7) << checkbox.topLeft() + QPoint(6, 10)
                  << checkbox.topLeft() + QPoint(11, 4);
            painter->drawPolyline(check);
        }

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
        case Qt::Key_Up: return "Up";
        case Qt::Key_Down: return "Down";
        case Qt::Key_Home: return "Home";
        case Qt::Key_End: return "End";
        case Qt::Key_PageUp: return "PageUp";
        case Qt::Key_PageDown: return "PageDown";
        case Qt::Key_Delete: return "Delete";
        default: return event.text();
    }
}

}

Window::Window(std::filesystem::path directory)
    : directory_(std::move(directory)), store_(directory_), view_(store_) {
    setWindowTitle("UniTodo");
    setMinimumSize(340, 250);
    setAttribute(Qt::WA_TranslucentBackground);
    setStyleSheet(window_style);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(17, 13, 17, 10);
    layout->setSpacing(9);
    header_ = new QWidget(this);
    header_->installEventFilter(this);
    auto* header = new QHBoxLayout(header_);
    header->setContentsMargins(2, 0, 0, 0);
    auto* brand = new QLabel("UniTodo", header_);
    brand->setObjectName("brand");
    brand->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto* sync_now = button("↻", "Sync now (:w)", header_);
    sync_now->setObjectName("chrome");
    pin_button_ = button("◫", "Toggle floating window (:pin)", header_);
    pin_button_->setObjectName("chrome");
    auto* hide_button = button("×", "Hide window (:q)", header_);
    hide_button->setObjectName("chrome");
    header->addWidget(brand);
    header->addStretch();
    header->addWidget(sync_now);
    header->addWidget(pin_button_);
    header->addWidget(hide_button);
    layout->addWidget(header_);

    auto* filters = new QHBoxLayout;
    filters->setSpacing(5);
    pending_ = button("Pending", "Pending tasks", this);
    all_ = button("All", "All tasks", this);
    completed_ = button("Done", "Completed tasks", this);
    for (auto* control : {pending_, all_, completed_}) control->setCheckable(true);
    auto set_filter = [this](Filter filter) {
        view_.query.filter = filter;
        view_.cancel_visual();
        guarded([&] { refresh(); });
    };
    connect(pending_, &QToolButton::clicked, this, [=] { set_filter(Filter::pending); });
    connect(all_, &QToolButton::clicked, this, [=] { set_filter(Filter::all); });
    connect(completed_, &QToolButton::clicked, this, [=] { set_filter(Filter::completed); });
    auto* add = button("+ Add", "New task (a / o / O)", this);
    add->setObjectName("add");
    filters->addWidget(pending_);
    filters->addWidget(all_);
    filters->addWidget(completed_);
    filters->addStretch();
    filters->addWidget(add);
    layout->addLayout(filters);

    search_status_ = new QLabel(this);
    search_status_->setTextFormat(Qt::PlainText);
    search_status_->setObjectName("summary");
    search_status_->hide();
    layout->addWidget(search_status_);
    layout->addWidget(rule(this));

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

    prompt_row_ = new QWidget(this);
    auto* composer = new QHBoxLayout(prompt_row_);
    composer->setContentsMargins(0, 0, 0, 0);
    prompt_label_ = new QLabel(prompt_row_);
    input_ = new QLineEdit(prompt_row_);
    input_->installEventFilter(this);
    auto* enter = button("↵", "Save or confirm (Enter)", prompt_row_);
    composer->addWidget(prompt_label_);
    composer->addWidget(input_, 1);
    composer->addWidget(enter);
    prompt_row_->hide();
    layout->addWidget(prompt_row_);
    layout->addWidget(rule(this));

    auto* footer = new QHBoxLayout;
    footer->setSpacing(6);
    mode_ = new QLabel(this);
    mode_->setObjectName("mode");
    auto mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPointSize(9);
    mode_->setFont(mono);
    status_ = new QLabel(this);
    status_->setObjectName("sync");
    status_->setTextFormat(Qt::PlainText);
    status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    status_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    auto* copy = button("Copy", "Copy all tasks as Markdown", this);
    auto* menu_button = button("⋯", "Task and application actions", this);
    auto* menu = new QMenu(menu_button);
    menu->addAction("Edit details…", this, [this] { guarded([this] { details(); }); });
    menu->addAction("Undo", this, [this] { action(Action::undo); });
    menu->addAction("Import Markdown…", this, [this] { guarded([this] { import_file(); }); });
    menu->addAction("Back up SQLite…", this, [this] { guarded([this] { backup(); }); });
    menu->addSeparator();
    menu->addAction("Sync settings…", this, [this] { guarded([this] { settings(); }); });
    menu->addAction("Vim key bindings", this, [this] {
        QMessageBox::information(this, "Vim key bindings",
            "j / k  Select  ·  gg / G  First / last\n"
            "Ctrl+d / Ctrl+u  Half page  ·  v  Select a range\n"
            "o / O  Add below / above  ·  i  Edit title  ·  a  Add at end\n"
            "x  Toggle  ·  dd  Delete  ·  u  Undo  ·  J / K  Move\n"
            "yy  Copy Markdown  ·  p  Import from clipboard\n"
            "/  Search  ·  n / N  Next / previous result  ·  Esc  Clear\n"
            ":w  Sync  ·  :pin  Floating mode  ·  :q  Hide\n"
            ":filter all  ·  :sort created  ·  :tag work  ·  :yank all");
    });
    menu->addAction("Quit UniTodo", qApp, &QApplication::quit);
    menu_button->setMenu(menu);
    menu_button->setPopupMode(QToolButton::InstantPopup);
    footer->addWidget(mode_);
    footer->addWidget(status_, 1);
    footer->addWidget(copy);
    footer->addWidget(menu_button);
    footer->addWidget(new QSizeGrip(this), 0, Qt::AlignBottom);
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
    connect(copy, &QToolButton::clicked, this, [this] { guarded([this] { command({"yank", "all"}); }); });
    connect(sync_now, &QToolButton::clicked, this, [this] { start_sync(true); });
    connect(pin_button_, &QToolButton::clicked, this, [this] { set_pinned(!pinned_); });
    connect(hide_button, &QToolButton::clicked, this, [this] { hide(); });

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
    poll_->start();
    auto* periodic = new QTimer(this);
    periodic->setInterval(10000);
    connect(periodic, &QTimer::timeout, this, [this] {
        if (isVisible()) start_sync();
    });
    periodic->start();

    opacity_ = std::clamp(preferences_.value("opacity", 0.89).toDouble(), 0.35, 1.0);
    set_pinned(preferences_.value("pinned", true).toBool());
    data_version_ = store_.data_version();
    refresh();
}

Window::~Window() {
    if (sync_worker_) {
        sync_worker_->wait();
        delete sync_worker_;
    }
    delete quick_;
}

void Window::dispatch(const QString& command) {
    guarded([&] {
        if (command == "quick") quick_add();
        else if (command == "toggle") {
            if (isVisible() && pinned_) hide();
            else {
                set_pinned(true);
                refresh();
                present(this);
            }
        } else if (command != "background") {
            if (command == "full") set_pinned(false);
            refresh();
            present(this);
        }
    });
}

void Window::set_pinned(bool pinned) {
    if (windowFlags().testFlag(Qt::FramelessWindowHint) && pinned_ == pinned) return;
    const bool visible = isVisible();
    if (windowFlags().testFlag(Qt::FramelessWindowHint)) {
        preferences_.setValue(pinned_ ? "overlayGeometry" : "windowGeometry", saveGeometry());
    }
    pinned_ = pinned;
    preferences_.setValue("pinned", pinned_);
    auto flags = Qt::WindowFlags(pinned_ ? Qt::Tool : Qt::Window) | Qt::FramelessWindowHint;
    if (pinned_) flags |= Qt::WindowStaysOnTopHint;
    setWindowFlags(flags);
    pin_button_->setText(pinned_ ? "□" : "◫");
    pin_button_->setToolTip(pinned_ ? "Full window (:pin)" : "Floating window (:pin)");
    auto saved = preferences_.value(pinned_ ? "overlayGeometry" : "windowGeometry").toByteArray();
    if (saved.isEmpty() || !restoreGeometry(saved)) resize(pinned_ ? QSize(438, 362) : QSize(710, 525));
    if (visible) present(this);
    update();
}

void Window::present(QWidget* window) {
    window->showNormal();
    window->raise();
    window->activateWindow();
    if (window->windowHandle()) window->windowHandle()->requestActivate();
    if (window == this) {
        if (input_mode_ == Input::none) list_->setFocus();
        else input_->setFocus();
        sync_soon_->start(150);
    }
}

void Window::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    auto body = QColor("#17211e");
    if (pinned_) body.setAlphaF(std::clamp(opacity_ - (isActiveWindow() ? 0.0 : 0.11), 0.22, 1.0));
    painter.setBrush(body);
    painter.setPen(QPen(QColor(129, 172, 153, 128)));
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);
}

void Window::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::ActivationChange) {
        update();
        if (sync_soon_ && isVisible() && isActiveWindow()) sync_soon_->start(150);
    }
}

void Window::closeEvent(QCloseEvent* event) {
    preferences_.setValue(pinned_ ? "overlayGeometry" : "windowGeometry", saveGeometry());
    hide();
    event->ignore();
}

bool Window::eventFilter(QObject* object, QEvent* event) {
    if (object == header_ && event->type() == QEvent::MouseButtonPress) {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() == Qt::LeftButton && windowHandle()) return windowHandle()->startSystemMove();
    }
    if (list_ && object == list_->viewport() && event->type() == QEvent::MouseButtonRelease) {
        auto* mouse = static_cast<QMouseEvent*>(event);
        auto at = mouse->position().toPoint();
        auto* item = list_->itemAt(at);
        if (item && mouse->button() == Qt::LeftButton && at.x() <= list_->visualItemRect(item).left() + 33) {
            view_.select(list_->row(item));
            action(Action::toggle);
            return true;
        }
    }
    if (event->type() != QEvent::KeyPress) return QWidget::eventFilter(object, event);
    auto* key = static_cast<QKeyEvent*>(event);
    if (object == input_) {
        if (key->key() == Qt::Key_Escape) { cancel_prompt(); return true; }
        return false;
    }
    if (object == list_) {
        auto name = key_name(*key);
        if (!name.isEmpty()) {
            action(keys_.feed(u(name)));
            return true;
        }
    }
    return QWidget::eventFilter(object, event);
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
        auto* empty = new QLabel(view_.query.search.empty() ? "No tasks here" : "No matching tasks", list_);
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
    QString mode = view_.visual() ? "VISUAL" : "NORMAL";
    if (input_mode_ == Input::search) mode = "SEARCH";
    else if (input_mode_ == Input::command) mode = "COMMAND";
    else if (input_mode_ != Input::none) mode = "INSERT";
    if (auto prefix = keys_.prefix()) mode += QString("  %1").arg(QChar(prefix));
    mode_->setText(mode);
    if (!status_) return;
    auto info = store_.status();
    QString short_status;
    if (syncing_) short_status = "Syncing…";
    else if (!transient_.isEmpty()) short_status = transient_;
    else if (!sync_error_.isEmpty()) short_status = "Sync failed";
    else if (!std::filesystem::exists(directory_ / "sync.json") || load_config(directory_).url.empty()) {
        short_status = "Local";
    } else if (info.queued) short_status = QString("%1 queued").arg(info.queued);
    else short_status = info.synced_at.empty() ? "Ready to sync" : "Synced";
    status_->setText(short_status);
    status_->setToolTip(sync_error_.isEmpty() ? short_status : sync_error_);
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
        if (mode == Input::search || mode == Input::command) {
            cancel_prompt();
            if (mode == Input::search) { view_.search(value); refresh(); }
            else command(parse_command(value));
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
        if (view_.visual() && keys_.prefix() == 'd') { keys_.reset(); action = Action::remove; }
        if (view_.visual() && keys_.prefix() == 'y') { keys_.reset(); action = Action::yank; }
        switch (action) {
            case Action::none: update_status(); return;
            case Action::edit: prompt(Input::edit); return;
            case Action::add: prompt(Input::add); return;
            case Action::above: prompt(Input::above); return;
            case Action::below: prompt(Input::below); return;
            case Action::search: prompt(Input::search); return;
            case Action::command: prompt(Input::command); return;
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
                copy_tasks(view_.selected_tasks());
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
    else if (command.name == "pin") set_pinned(!pinned_);
    else if (command.name == "full") set_pinned(false);
    else if (command.name == "settings") settings();
    else if (command.name == "opacity") {
        std::size_t used = 0;
        double value = std::stod(command.argument, &used);
        if (used != command.argument.size() || !std::isfinite(value) || value < 0.35 || value > 1.0) {
            throw InputError("Opacity must be between 0.35 and 1.0");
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
            if (manual) message("Set up sync in the ⋯ menu");
            return;
        }
        syncing_ = true;
        transient_.clear();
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
    QDialog dialog(this);
    dialog.setWindowTitle("Task details");
    dialog.resize(420, 280);
    QFormLayout form(&dialog);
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
    QDialogButtonBox buttons(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    form.addRow(&buttons);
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
            QMessageBox::warning(&dialog, "Task details", q(error.what()));
        }
    });
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.exec();
}

void Window::settings() {
    auto config = load_config(directory_);
    QDialog dialog(this);
    dialog.setWindowTitle("Sync settings");
    dialog.resize(460, 180);
    QFormLayout form(&dialog);
    QLineEdit url(q(config.url), &dialog);
    url.setPlaceholderText("https://todo.example.com");
    QLineEdit token(q(config.token), &dialog);
    token.setEchoMode(QLineEdit::Password);
    QCheckBox use_ca("Use a private CA", &dialog);
    use_ca.setChecked(!config.ca.empty());
    QPushButton choose_ca("Choose PEM…", &dialog);
    form.addRow("Server URL", &url);
    form.addRow("Token", &token);
    form.addRow(&use_ca, &choose_ca);
    QDialogButtonBox buttons(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    form.addRow(&buttons);
    connect(&choose_ca, &QPushButton::clicked, &dialog, [&] {
        auto path = QFileDialog::getOpenFileName(&dialog, "Choose a CA certificate", {}, "PEM (*.pem *.crt);;All files (*)");
        if (path.isEmpty()) return;
        try {
            config.ca = read_file(fs_path(path), 128 * 1024);
            use_ca.setChecked(true);
        } catch (const std::exception& error) {
            QMessageBox::warning(&dialog, "Certificate", q(error.what()));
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
            QMessageBox::warning(&dialog, "Sync settings", q(error.what()));
        }
    });
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.exec();
}

void Window::import_file() {
    auto path = QFileDialog::getOpenFileName(this, "Import Markdown tasks", {}, "Markdown (*.md *.markdown);;All files (*)");
    if (path.isEmpty()) return;
    auto tasks = store_.add(parse_markdown(read_file(fs_path(path), sync_body_limit)));
    changed();
    message(QString("Imported %1").arg(tasks.size()));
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
    auto* dialog = new QDialog(nullptr, Qt::Tool | Qt::WindowStaysOnTopHint | Qt::FramelessWindowHint);
    quick_ = dialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setStyleSheet(window_style);
    dialog->setWindowTitle("UniTodo Quick Add");
    dialog->setMinimumWidth(410);
    auto* body = new QVBoxLayout(dialog);
    body->setContentsMargins(17, 15, 17, 14);
    auto* label = new QLabel("Quick add", dialog);
    label->setObjectName("brand");
    auto* title = new QLineEdit(dialog);
    title->setPlaceholderText("Task title");
    auto* hint = new QLabel("Enter to add  ·  Esc to cancel", dialog);
    hint->setObjectName("summary");
    hint->setTextFormat(Qt::PlainText);
    body->addWidget(label);
    body->addWidget(title);
    body->addWidget(hint);
    connect(dialog, &QObject::destroyed, this, [this] { quick_ = nullptr; });
    connect(title, &QLineEdit::returnPressed, dialog, [this, title, hint, dialog] {
        try {
            auto task = store_.add({{u(title->text()), false, {}, {}}}).front();
            changed(task.id);
            dialog->accept();
        } catch (const std::exception& error) {
            hint->setText(q(error.what()));
        }
    });
    present(dialog);
    title->setFocus();
}

}
