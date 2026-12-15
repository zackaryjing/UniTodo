#pragma once

#include <QKeySequence>

namespace todo {

inline constexpr int default_transparency_percent = 11;
inline constexpr double default_background_opacity = 1.0 - default_transparency_percent / 100.0;
#ifdef Q_OS_WIN
inline constexpr bool default_login_autostart = false;
#else
inline constexpr bool default_login_autostart = true;
#endif

bool login_autostart_enabled();
void set_login_autostart(bool enabled);
void migrate_login_autostart();
QKeySequence default_focus_shortcut();
QKeySequence configured_focus_shortcut();
QString focus_shortcut_label(const QKeySequence& shortcut);
bool valid_focus_shortcut(const QKeySequence& shortcut);

#ifdef Q_OS_LINUX
void set_gnome_focus_shortcut(const QKeySequence& shortcut);
#endif

}
