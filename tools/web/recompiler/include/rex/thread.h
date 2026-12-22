// The one thing sdk/src/core/logging.cpp takes from the real one
#pragma once
#include <string_view>
namespace rex::thread {
void set_current_thread_name(std::string_view name);
}
