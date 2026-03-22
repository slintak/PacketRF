#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

namespace prf::config {

/// Result of a backend read operation.
/// Distinguishes "missing file" from hard I/O errors so callers can apply defaults.
enum class ConfigReadStatus : uint8_t {
    Ok = 0,
    NotFound = 1,
    Error = 2,
};

/// Abstract storage backend used by `ConfigStore`.
/// The backend owns persistence details, while `ConfigStore` owns schema validation,
/// defaults, and dirty-state logic.
class IConfigBackend {
public:
    virtual ~IConfigBackend() = default;

    /// Reads raw section payload bytes.
    /// @param relative_path Backend-relative file path, for example `npr1.cbor`.
    /// @param out_bytes Output byte buffer that receives file contents.
    /// @return `Ok` when file was read, `NotFound` when file does not exist,
    /// or `Error` on storage failure.
    virtual ConfigReadStatus read_file(std::string_view relative_path, std::vector<uint8_t>* out_bytes) = 0;
    /// Writes bytes using backend-specific atomic replacement.
    /// The old content must remain intact when this method fails.
    virtual bool write_file_atomic(std::string_view relative_path, const std::vector<uint8_t>& bytes) = 0;
    /// Removes one persisted file.
    /// Missing files should be treated as success by concrete backends.
    virtual bool remove_file(std::string_view relative_path) = 0;
};

}  // namespace prf::config
