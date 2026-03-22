#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "config/backend.hpp"
#include "config/littlefs_recovery_policy.hpp"

extern "C" {
#include "lfs.h"
}

namespace prf::config {

/// PicoSDK flash backend that stores config section files in LittleFS.
/// It provides power-loss-tolerant persistence, wear leveling, and atomic rename
/// while keeping `ConfigStore` independent from hardware details.
/// Partition is always placed at the end of on-chip flash and its size is
/// controlled by `CONFIG_LFS_PARTITION_SIZE_BYTES` at build time.
class PicoLittleFsConfigBackend final : public IConfigBackend {
public:
    struct FilesystemUsage final {
        bool mounted = false;
        uint32_t block_size_bytes = 0u;
        uint32_t block_count = 0u;
        uint32_t used_blocks = 0u;
        uint32_t free_blocks = 0u;
        uint32_t total_bytes = 0u;
        uint32_t used_bytes = 0u;
        uint32_t free_bytes = 0u;
    };

    /// Backend setup options.
    /// Zero values select safe defaults derived from board flash geometry.
    struct Options final {
        /// Partition size in bytes.
        /// `0` means default from `CONFIG_LFS_PARTITION_SIZE_BYTES`.
        uint32_t partition_size_bytes = 0u;
        /// When true, auto-format is allowed only for explicitly classified
        /// unrecoverable mount failures. Default-enabled so first boot after a
        /// full flash erase formats an empty/corrupted LittleFS partition.
        bool format_if_mount_fails = true;
        /// Top-level directory that stores section files, for example `cfg`.
        const char* root_dir = "cfg";
    };

    /// Constructs backend with default options.
    PicoLittleFsConfigBackend();
    /// Constructs backend with explicit flash-layout options.
    explicit PicoLittleFsConfigBackend(const Options& options);
    /// Unmounts filesystem when mounted.
    ~PicoLittleFsConfigBackend() override;

    /// Returns `true` when flash layout was validated and backend can mount.
    bool valid() const { return initialized_; }
    /// Returns configured flash partition offset from start of XIP flash.
    uint32_t storage_offset_bytes() const { return storage_offset_bytes_; }
    /// Returns configured flash partition size in bytes.
    uint32_t partition_size_bytes() const { return partition_size_bytes_; }
    /// Returns current LittleFS usage counters for configured partition.
    bool filesystem_usage(FilesystemUsage* out_usage);

    /// Reads one section payload file from LittleFS.
    ConfigReadStatus read_file(std::string_view relative_path, std::vector<uint8_t>* out_bytes) override;
    /// Writes one section payload file with temp-file + rename semantics.
    bool write_file_atomic(std::string_view relative_path, const std::vector<uint8_t>& bytes) override;
    /// Removes one section payload file.
    bool remove_file(std::string_view relative_path) override;

    /// Returns last LittleFS error code observed by backend operations.
    int last_lfs_error() const { return last_lfs_error_.load(); }
    /// Returns last `flash_safe_execute` return code observed by callbacks.
    int last_flash_error() const { return last_flash_error_.load(); }
    /// Returns short identifier of operation that produced last error.
    const char* last_error_op() const;
    /// Returns last mount-recovery action selected by backend policy.
    /// The value is reset to `none` after a later fully successful mount path.
    const char* last_mount_recovery_action() const;

private:
    static constexpr uint32_t kReadSizeBytes = 16u;
    static constexpr uint32_t kProgSizeBytes = 256u;
    static constexpr uint32_t kCacheSizeBytes = 256u;
    static constexpr uint32_t kBlockSizeBytes = 4096u;
    static constexpr uint32_t kLookaheadSizeBytes = 128u;

    /// Validates options and computes effective flash partition coordinates.
    bool setup_flash_layout(Options options);
    /// Mounts filesystem lazily on first access, with optional auto-format.
    bool ensure_mounted();
    /// Ensures root directory exists inside mounted LittleFS.
    bool ensure_root_dir();

    /// Prepends root directory to relative file path.
    std::string make_backend_path(std::string_view relative_path) const;
    /// Rejects absolute paths and traversal attempts.
    static bool is_valid_relative_path(std::string_view relative_path);

    /// LittleFS block-device read callback mapped to XIP flash reads.
    static int lfs_read_cb(const struct lfs_config* cfg, lfs_block_t block, lfs_off_t off, void* buffer, lfs_size_t size);
    /// LittleFS block-device program callback using `flash_safe_execute`.
    static int lfs_prog_cb(
        const struct lfs_config* cfg,
        lfs_block_t block,
        lfs_off_t off,
        const void* buffer,
        lfs_size_t size
    );
    /// LittleFS block-device erase callback using `flash_safe_execute`.
    static int lfs_erase_cb(const struct lfs_config* cfg, lfs_block_t block);
    /// LittleFS sync callback. Flash operations are already synchronous.
    static int lfs_sync_cb(const struct lfs_config* cfg);

    enum class DiagOp : uint8_t {
        None = 0,
        Mount,
        Format,
        Mkdir,
        ReadOpen,
        ReadSize,
        ReadData,
        ReadClose,
        WriteOpen,
        WriteData,
        WriteSyncClose,
        WriteRemoveFinal,
        WriteRename,
        Remove,
        ProgInvalid,
        ProgVerify,
        EraseVerify,
        ProgSafeExec,
        EraseSafeExec,
    };

    static const char* diag_op_name(DiagOp op);
    void set_diag_error(DiagOp op, int lfs_error, int flash_error = 0);
    void clear_diag_error();

    lfs_t fs_{};
    lfs_config fs_cfg_{};

    bool initialized_ = false;
    bool mounted_ = false;
    bool format_if_mount_fails_ = true;
    uint32_t storage_offset_bytes_ = 0u;
    uint32_t partition_size_bytes_ = 0u;
    std::string root_dir_ = "cfg";

    std::array<uint8_t, kCacheSizeBytes> read_cache_{};
    std::array<uint8_t, kCacheSizeBytes> prog_cache_{};
    std::array<uint8_t, kLookaheadSizeBytes> lookahead_cache_{};
    std::array<uint8_t, kProgSizeBytes> file_buffer_{};
    std::atomic<int> last_lfs_error_{0};
    std::atomic<int> last_flash_error_{0};
    std::atomic<uint8_t> last_error_op_{static_cast<uint8_t>(DiagOp::None)};
    std::atomic<uint8_t> last_mount_recovery_action_{static_cast<uint8_t>(LittleFsMountRecoveryAction::None)};
};

}  // namespace prf::config
