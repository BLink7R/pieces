#pragma once

#include "../src/text.hpp"
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

// Owned snapshots suitable for an FFI adapter. No JS runtime handles are stored.
// Adapters map external names to stable integer keys and encode/decode values.
// Variant indices are implementation details, NOT wire-format type identifiers.
using WasmStyleValue = std::variant<bool, int64_t, double, std::string, std::vector<uint8_t>>;
using WasmRichText = RichText<WasmStyleValue, char16_t>;
