#pragma once

#include <string>
#include <string_view>

namespace todo {

void clipboard_write(std::string_view text);
std::string clipboard_read();

}
