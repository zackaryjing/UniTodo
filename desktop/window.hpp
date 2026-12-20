#pragma once

#include "network.hpp"
#include "vim.hpp"

#include <QDialog>
#include <QKeySequence>
#include <QSettings>
#include <QWidget>

#include <functional>

class QLabel;
class QLineEdit;
class QListWidget;
class QHideEvent;
class QMouseEvent;
class QMoveEvent;
class QResizeEvent;
class QShowEvent;
class QThread;
class QTimer;
class QToolButton;

namespace todo {

class Window : public QWidget {
public:
    explicit Window(std::filesystem::path directory);
    ~Window() override;

    void dispatch(const QString& command);
#ifdef UNITODO_XCB
    void set_tray_available(bool available);
#endif
#ifdef Q_OS_WIN
    void set_windows_focus_handler(std::function<void(const QKeySequence&)> handler);
    void set_windows_shortcuts(const QKeySequence& focus, const QKeySequence& quick);
    bool capture_windows_shortcut(const QKeySequence& shortcut);
#endif
    bool eventFilter(QObject* object, QEvent* event) override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void changeEvent(QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    enum class Input { none, add, below, above, edit, search, command };

    void refresh(std::string_view prefer = {});
    void refresh_selection();
    void select_filter(Filter filter);
    void update_status();
    void message(const QString& text);
    void set_pinned(bool pinned);
    void show_full();
    void move_window(const QPoint& offset);
    void resize_window(const QPoint& offset);
    Qt::Edges edges_at(const QPoint& position) const;
    void present(QWidget* window);
    void keyboard_help();
    void quick_add();
    void prompt(Input input);
    void cancel_prompt();
    void accept_prompt();
    void action(Action action);
    void command(const Command& command);
    void changed(std::string_view prefer = {});
    void start_sync(bool manual = false);
    void details();
    void desktop_preferences();
    void settings();
    void import_file();
    void import_markdown_text();
    void backup();
    void copy_tasks(const std::vector<Task>& tasks);
    void guarded(const std::function<void()>& work);

    std::filesystem::path directory_;
    Store store_;
    TaskView view_;
    Keymap keys_;
    CommandCompletion command_completion_;
    QSettings preferences_;
#ifdef Q_OS_WIN
    std::function<void(const QKeySequence&)> windows_focus_handler_;
    QKeySequence windows_focus_shortcut_;
    QKeySequence windows_quick_shortcut_;
#endif
    QListWidget* list_ = nullptr;
    QWidget* header_ = nullptr;
    QWidget* prompt_row_ = nullptr;
    QLabel* prompt_label_ = nullptr;
    QLineEdit* input_ = nullptr;
    QLabel* mode_ = nullptr;
    QLabel* status_ = nullptr;
    QLabel* search_status_ = nullptr;
    QToolButton* pending_ = nullptr;
    QToolButton* all_ = nullptr;
    QToolButton* completed_ = nullptr;
    QToolButton* pin_button_ = nullptr;
    QToolButton* sync_button_ = nullptr;
    QTimer* poll_ = nullptr;
    QTimer* periodic_sync_ = nullptr;
    QTimer* sync_soon_ = nullptr;
    QTimer* save_geometry_ = nullptr;
    QThread* sync_worker_ = nullptr;
    QDialog* quick_ = nullptr;
    std::int64_t data_version_ = 0;

    Input input_mode_ = Input::none;
    std::string input_id_;
    QString transient_;
    QString sync_error_;
    bool pinned_ = false;
    bool syncing_ = false;
    bool queued_sync_ = false;
#ifdef UNITODO_XCB
    bool tray_available_ = false;
#endif
    double opacity_ = 1.0;
};

}
