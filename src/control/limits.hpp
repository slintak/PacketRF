#pragma once

#include <cstddef>

namespace prf::control {

/// Maximum number of bytes for one inner control payload.
inline constexpr size_t kControlMaxWireBytes = 1400u;
/// Maximum number of decoded request arguments accepted by parser.
inline constexpr size_t kControlMaxRequestFields = 16u;
/// Maximum UTF-8 bytes in `path` field.
inline constexpr size_t kControlMaxPathBytes = 96u;
/// Maximum UTF-8 bytes in one argument key.
inline constexpr size_t kControlMaxKeyBytes = 64u;
/// Hard safety cap for array-like response collections (schema/list payloads).
inline constexpr size_t kControlMaxCollectionCount = 64u;
/// Maximum schema descriptor count in one schema catalog response.
inline constexpr size_t kControlMaxSchemaDescriptorCount = kControlMaxCollectionCount;
/// Maximum schema field count in one schema target response.
inline constexpr size_t kControlMaxSchemaFieldCount = kControlMaxCollectionCount;
/// Maximum list item count in one list response.
inline constexpr size_t kControlMaxListItemCount = kControlMaxCollectionCount;
/// Generic scratch budget for short formatted keys/text in handlers.
inline constexpr size_t kControlMaxTextScratchBytes = 96u;

static_assert(kControlMaxWireBytes <= 1400u);

}  // namespace prf::control
