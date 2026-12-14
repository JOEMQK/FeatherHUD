#pragma once
#include "hud.hpp"
namespace hud::sm2 {
// Allows tests to exercise the reader against a private Windows mapping.
CpuHeat read(const wchar_t* mapping, const wchar_t* mutex);
}
