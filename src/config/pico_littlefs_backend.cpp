#include "config/pico_littlefs_backend.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <utility>

#include "hardware/address_mapped.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "logger/logger.hpp"
#include "pico/flash.h"
#include "pico/platform.h"
#include "FreeRTOS.h"
#include "task.h"

namespace prf::config {

namespace {

struct FlashMutation final {
    bool erase = false;
    uint32_t offset = 0u;
    const uint8_t* data = nullptr;
    size_t size = 0u;
};

void __no_inline_not_in_flash_func(perform_flash_mutation)(void* const param) {
    auto* const mutation = static_cast<FlashMutation*>(param);
    if (mutation == nullptr || mutation->size == 0u) {
        return;
    }
    if (mutation->erase) {
        flash_range_erase(mutation->offset, mutation->size);
    } else {
        flash_range_program(mutation->offset, mutation->data, mutation->size);
    }
}

bool is_ascii_path_char(const char ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' ||
           ch == '.' || ch == '/';
}

bool scheduler_started() {
    return xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED;
}

int execute_flash_mutation(FlashMutation* const mutation) {
    if (mutation == nullptr) {
        return PICO_ERROR_INVALID_ARG;
    }

    // Before the scheduler starts there is no task running on the second core,
    // so a local IRQ-off mutation is sufficient and avoids the FreeRTOS SMP
    // flash_safe_execute path, which expects a live scheduler.
    if (!scheduler_started()) {
        const uint32_t irq_state = save_and_disable_interrupts();
        perform_flash_mutation(mutation);
        restore_interrupts(irq_state);
        return PICO_OK;
    }

    return flash_safe_execute(perform_flash_mutation, mutation, UINT32_MAX);
}

#ifndef CONFIG_LFS_PARTITION_SIZE_BYTES
#define CONFIG_LFS_PARTITION_SIZE_BYTES (128u * 1024u)
#endif

}  // namespace

const char* PicoLittleFsConfigBackend::diag_op_name(const DiagOp op) {
    switch (op) {
        case DiagOp::None:
            return "none";
        case DiagOp::Mount:
            return "mount";
        case DiagOp::Format:
            return "format";
        case DiagOp::Mkdir:
            return "mkdir";
        case DiagOp::ReadOpen:
            return "read_open";
        case DiagOp::ReadSize:
            return "read_size";
        case DiagOp::ReadData:
            return "read_data";
        case DiagOp::ReadClose:
            return "read_close";
        case DiagOp::WriteOpen:
            return "write_open";
        case DiagOp::WriteData:
            return "write_data";
        case DiagOp::WriteSyncClose:
            return "write_sync_close";
        case DiagOp::WriteRemoveFinal:
            return "write_remove_final";
        case DiagOp::WriteRename:
            return "write_rename";
        case DiagOp::Remove:
            return "remove";
        case DiagOp::ProgInvalid:
            return "prog_invalid";
        case DiagOp::ProgVerify:
            return "prog_verify";
        case DiagOp::EraseVerify:
            return "erase_verify";
        case DiagOp::ProgSafeExec:
            return "prog_safe_exec";
        case DiagOp::EraseSafeExec:
            return "erase_safe_exec";
        default:
            return "unknown";
    }
}

void PicoLittleFsConfigBackend::set_diag_error(const DiagOp op, const int lfs_error, const int flash_error) {
    last_error_op_.store(static_cast<uint8_t>(op));
    last_lfs_error_.store(lfs_error);
    last_flash_error_.store(flash_error);
}

void PicoLittleFsConfigBackend::clear_diag_error() {
    last_error_op_.store(static_cast<uint8_t>(DiagOp::None));
    last_lfs_error_.store(0);
    last_flash_error_.store(0);
    last_mount_recovery_action_.store(static_cast<uint8_t>(LittleFsMountRecoveryAction::None));
}

const char* PicoLittleFsConfigBackend::last_error_op() const {
    return diag_op_name(static_cast<DiagOp>(last_error_op_.load()));
}

const char* PicoLittleFsConfigBackend::last_mount_recovery_action() const {
    return prf::config::to_string(static_cast<LittleFsMountRecoveryAction>(last_mount_recovery_action_.load()));
}

PicoLittleFsConfigBackend::PicoLittleFsConfigBackend() : PicoLittleFsConfigBackend(Options{}) {}

PicoLittleFsConfigBackend::PicoLittleFsConfigBackend(const Options& options) {
    if (!setup_flash_layout(options)) {
        return;
    }

    format_if_mount_fails_ = options.format_if_mount_fails;
    root_dir_ = (options.root_dir != nullptr && options.root_dir[0] != '\0') ? options.root_dir : "cfg";

    fs_cfg_.context = this;
    fs_cfg_.read = &PicoLittleFsConfigBackend::lfs_read_cb;
    fs_cfg_.prog = &PicoLittleFsConfigBackend::lfs_prog_cb;
    fs_cfg_.erase = &PicoLittleFsConfigBackend::lfs_erase_cb;
    fs_cfg_.sync = &PicoLittleFsConfigBackend::lfs_sync_cb;
    fs_cfg_.read_size = kReadSizeBytes;
    fs_cfg_.prog_size = kProgSizeBytes;
    fs_cfg_.block_size = kBlockSizeBytes;
    fs_cfg_.block_count = partition_size_bytes_ / kBlockSizeBytes;
    fs_cfg_.block_cycles = 512;
    fs_cfg_.cache_size = kCacheSizeBytes;
    fs_cfg_.lookahead_size = kLookaheadSizeBytes;
    fs_cfg_.read_buffer = read_cache_.data();
    fs_cfg_.prog_buffer = prog_cache_.data();
    fs_cfg_.lookahead_buffer = lookahead_cache_.data();
    fs_cfg_.name_max = 63;
    fs_cfg_.file_max = static_cast<lfs_size_t>(partition_size_bytes_);
    fs_cfg_.attr_max = 0;

    initialized_ = true;
}

PicoLittleFsConfigBackend::~PicoLittleFsConfigBackend() {
    if (mounted_) {
        (void)lfs_unmount(&fs_);
        mounted_ = false;
    }
}

bool PicoLittleFsConfigBackend::filesystem_usage(FilesystemUsage* const out_usage) {
    if (out_usage == nullptr || !initialized_) {
        return false;
    }

    *out_usage = FilesystemUsage{};
    out_usage->block_size_bytes = kBlockSizeBytes;
    out_usage->block_count = fs_cfg_.block_count;

    if (!ensure_mounted()) {
        return false;
    }

    const lfs_ssize_t fs_size_blocks = lfs_fs_size(&fs_);
    if (fs_size_blocks < 0) {
        set_diag_error(DiagOp::ReadSize, static_cast<int>(fs_size_blocks));
        return false;
    }

    out_usage->mounted = true;
    out_usage->used_blocks = static_cast<uint32_t>(fs_size_blocks);
    if (out_usage->used_blocks > out_usage->block_count) {
        out_usage->used_blocks = out_usage->block_count;
    }
    out_usage->free_blocks = out_usage->block_count - out_usage->used_blocks;
    out_usage->total_bytes = out_usage->block_count * out_usage->block_size_bytes;
    out_usage->used_bytes = out_usage->used_blocks * out_usage->block_size_bytes;
    out_usage->free_bytes = out_usage->free_blocks * out_usage->block_size_bytes;
    return true;
}

ConfigReadStatus PicoLittleFsConfigBackend::read_file(
    const std::string_view relative_path,
    std::vector<uint8_t>* const out_bytes
) {
    if (out_bytes == nullptr || !is_valid_relative_path(relative_path) || !ensure_mounted()) {
        return ConfigReadStatus::Error;
    }

    const std::string path = make_backend_path(relative_path);
    lfs_file_t file{};
    const int open_rc = lfs_file_open(&fs_, &file, path.c_str(), LFS_O_RDONLY);
    if (open_rc == LFS_ERR_NOENT) {
        return ConfigReadStatus::NotFound;
    }
    if (open_rc < 0) {
        set_diag_error(DiagOp::ReadOpen, open_rc);
        return ConfigReadStatus::Error;
    }

    const lfs_soff_t file_size = lfs_file_size(&fs_, &file);
    if (file_size < 0) {
        set_diag_error(DiagOp::ReadSize, static_cast<int>(file_size));
        (void)lfs_file_close(&fs_, &file);
        return ConfigReadStatus::Error;
    }

    out_bytes->assign(static_cast<size_t>(file_size), 0u);
    size_t read_pos = 0u;
    while (read_pos < out_bytes->size()) {
        const size_t to_read = std::min(file_buffer_.size(), out_bytes->size() - read_pos);
        const lfs_ssize_t read_now = lfs_file_read(&fs_, &file, file_buffer_.data(), static_cast<lfs_size_t>(to_read));
        if (read_now <= 0) {
            set_diag_error(DiagOp::ReadData, static_cast<int>(read_now));
            (void)lfs_file_close(&fs_, &file);
            return ConfigReadStatus::Error;
        }
        std::memcpy(out_bytes->data() + read_pos, file_buffer_.data(), static_cast<size_t>(read_now));
        read_pos += static_cast<size_t>(read_now);
    }

    const int close_rc = lfs_file_close(&fs_, &file);
    if (close_rc < 0) {
        set_diag_error(DiagOp::ReadClose, close_rc);
        return ConfigReadStatus::Error;
    }
    clear_diag_error();
    return ConfigReadStatus::Ok;
}

bool PicoLittleFsConfigBackend::write_file_atomic(
    const std::string_view relative_path,
    const std::vector<uint8_t>& bytes
) {
    if (!is_valid_relative_path(relative_path) || !ensure_mounted()) {
        return false;
    }

    const std::string final_path = make_backend_path(relative_path);
    const std::string tmp_path = final_path + ".tmp";

    (void)lfs_remove(&fs_, tmp_path.c_str());

    lfs_file_t file{};
    const int open_rc = lfs_file_open(&fs_, &file, tmp_path.c_str(), LFS_O_WRONLY | LFS_O_CREAT | LFS_O_TRUNC);
    if (open_rc < 0) {
        set_diag_error(DiagOp::WriteOpen, open_rc);
        return false;
    }

    size_t write_pos = 0u;
    while (write_pos < bytes.size()) {
        const size_t chunk = std::min(file_buffer_.size(), bytes.size() - write_pos);
        std::memcpy(file_buffer_.data(), bytes.data() + write_pos, chunk);
        const lfs_ssize_t wrote =
            lfs_file_write(&fs_, &file, file_buffer_.data(), static_cast<lfs_size_t>(chunk));
        if (wrote != static_cast<lfs_ssize_t>(chunk)) {
            set_diag_error(DiagOp::WriteData, static_cast<int>(wrote));
            (void)lfs_file_close(&fs_, &file);
            (void)lfs_remove(&fs_, tmp_path.c_str());
            return false;
        }
        write_pos += chunk;
    }

    const int sync_rc = lfs_file_sync(&fs_, &file);
    const int close_rc = lfs_file_close(&fs_, &file);
    if (sync_rc < 0 || close_rc < 0) {
        set_diag_error(DiagOp::WriteSyncClose, (sync_rc < 0) ? sync_rc : close_rc);
        (void)lfs_remove(&fs_, tmp_path.c_str());
        return false;
    }

    const int remove_rc = lfs_remove(&fs_, final_path.c_str());
    if (remove_rc < 0 && remove_rc != LFS_ERR_NOENT) {
        set_diag_error(DiagOp::WriteRemoveFinal, remove_rc);
        (void)lfs_remove(&fs_, tmp_path.c_str());
        return false;
    }
    const int rename_rc = lfs_rename(&fs_, tmp_path.c_str(), final_path.c_str());
    if (rename_rc < 0) {
        set_diag_error(DiagOp::WriteRename, rename_rc);
        (void)lfs_remove(&fs_, tmp_path.c_str());
        return false;
    }
    clear_diag_error();
    return true;
}

bool PicoLittleFsConfigBackend::remove_file(const std::string_view relative_path) {
    if (!is_valid_relative_path(relative_path) || !ensure_mounted()) {
        return false;
    }
    const int rc = lfs_remove(&fs_, make_backend_path(relative_path).c_str());
    if (!(rc == 0 || rc == LFS_ERR_NOENT)) {
        set_diag_error(DiagOp::Remove, rc);
    }
    return rc == 0 || rc == LFS_ERR_NOENT;
}

bool PicoLittleFsConfigBackend::setup_flash_layout(const Options options) {
    constexpr uint32_t flash_size = PICO_FLASH_SIZE_BYTES;

    const uint32_t partition_size =
        (options.partition_size_bytes != 0u) ? options.partition_size_bytes : static_cast<uint32_t>(CONFIG_LFS_PARTITION_SIZE_BYTES);
    if (partition_size == 0u || (partition_size % kBlockSizeBytes) != 0u || partition_size > flash_size) {
        return false;
    }

    const uint32_t storage_offset = flash_size - partition_size;
    if ((storage_offset % kBlockSizeBytes) != 0u || storage_offset > flash_size ||
        storage_offset + partition_size > flash_size) {
        return false;
    }

    storage_offset_bytes_ = storage_offset;
    partition_size_bytes_ = partition_size;
    return true;
}

bool PicoLittleFsConfigBackend::ensure_mounted() {
    if (!initialized_) {
        return false;
    }
    if (mounted_) {
        return true;
    }

    clear_diag_error();
    int mount_rc = lfs_mount(&fs_, &fs_cfg_);
    const LittleFsMountRecoveryDecision recovery = decide_littlefs_mount_recovery(mount_rc, format_if_mount_fails_);
    if (mount_rc < 0) {
        set_diag_error(DiagOp::Mount, mount_rc);
        last_mount_recovery_action_.store(static_cast<uint8_t>(recovery.action));
    }
    if (mount_rc < 0 && recovery.action == LittleFsMountRecoveryAction::FormatAndRetryMount) {
        PRF_LOG_WARNING(
            "config: littlefs auto-format after mount failure rc=%d class=%s action=%s",
            mount_rc,
            prf::config::to_string(recovery.failure_class),
            prf::config::to_string(recovery.action)
        );
        const int format_rc = lfs_format(&fs_, &fs_cfg_);
        if (format_rc < 0) {
            set_diag_error(DiagOp::Format, format_rc);
            last_mount_recovery_action_.store(static_cast<uint8_t>(recovery.action));
            return false;
        }
        mount_rc = lfs_mount(&fs_, &fs_cfg_);
    }

    if (mount_rc < 0) {
        set_diag_error(DiagOp::Mount, mount_rc);
        last_mount_recovery_action_.store(static_cast<uint8_t>(recovery.action));
        return false;
    }
    mounted_ = true;

    if (!ensure_root_dir()) {
        (void)lfs_unmount(&fs_);
        mounted_ = false;
        return false;
    }
    clear_diag_error();
    return true;
}

bool PicoLittleFsConfigBackend::ensure_root_dir() {
    const int rc = lfs_mkdir(&fs_, root_dir_.c_str());
    if (!(rc == 0 || rc == LFS_ERR_EXIST)) {
        set_diag_error(DiagOp::Mkdir, rc);
    }
    return rc == 0 || rc == LFS_ERR_EXIST;
}

std::string PicoLittleFsConfigBackend::make_backend_path(const std::string_view relative_path) const {
    std::string path = root_dir_;
    if (!path.empty()) {
        path.push_back('/');
    }
    path.append(relative_path.data(), relative_path.size());
    return path;
}

bool PicoLittleFsConfigBackend::is_valid_relative_path(const std::string_view relative_path) {
    if (relative_path.empty() || relative_path.front() == '/' || relative_path.back() == '/') {
        return false;
    }
    if (relative_path.find("..") != std::string_view::npos || relative_path.find("//") != std::string_view::npos) {
        return false;
    }
    return std::all_of(relative_path.begin(), relative_path.end(), [](const char ch) { return is_ascii_path_char(ch); });
}

int PicoLittleFsConfigBackend::lfs_read_cb(
    const lfs_config* const cfg,
    const lfs_block_t block,
    const lfs_off_t off,
    void* const buffer,
    const lfs_size_t size
) {
    if (cfg == nullptr || cfg->context == nullptr || buffer == nullptr) {
        return LFS_ERR_INVAL;
    }
    auto* const self = static_cast<PicoLittleFsConfigBackend*>(cfg->context);
    if (block >= cfg->block_count || off + size > cfg->block_size) {
        return LFS_ERR_INVAL;
    }
    const uint32_t flash_offset = self->storage_offset_bytes_ + (block * cfg->block_size) + off;
    std::memcpy(buffer, reinterpret_cast<const void*>(XIP_NOCACHE_NOALLOC_BASE + flash_offset), size);
    return 0;
}

int PicoLittleFsConfigBackend::lfs_prog_cb(
    const lfs_config* const cfg,
    const lfs_block_t block,
    const lfs_off_t off,
    const void* const buffer,
    const lfs_size_t size
) {
    if (cfg == nullptr || cfg->context == nullptr || buffer == nullptr) {
        return LFS_ERR_INVAL;
    }
    auto* const self = static_cast<PicoLittleFsConfigBackend*>(cfg->context);
    if (block >= cfg->block_count || off + size > cfg->block_size) {
        self->set_diag_error(DiagOp::ProgInvalid, LFS_ERR_INVAL);
        return LFS_ERR_INVAL;
    }
    if ((size % FLASH_PAGE_SIZE) != 0u || ((off + block * cfg->block_size) % FLASH_PAGE_SIZE) != 0u) {
        self->set_diag_error(DiagOp::ProgInvalid, LFS_ERR_INVAL);
        return LFS_ERR_INVAL;
    }

    FlashMutation mutation{};
    mutation.erase = false;
    mutation.offset = self->storage_offset_bytes_ + (block * cfg->block_size) + off;
    mutation.data = static_cast<const uint8_t*>(buffer);
    mutation.size = static_cast<size_t>(size);
    const int rc = execute_flash_mutation(&mutation);
    if (rc != 0) {
        self->set_diag_error(DiagOp::ProgSafeExec, LFS_ERR_IO, rc);
        return LFS_ERR_IO;
    }

    const auto* const written =
        reinterpret_cast<const uint8_t*>(XIP_NOCACHE_NOALLOC_BASE + mutation.offset);
    if (std::memcmp(written, buffer, size) != 0) {
        self->set_diag_error(DiagOp::ProgVerify, LFS_ERR_IO);
        return LFS_ERR_IO;
    }
    return 0;
}

int PicoLittleFsConfigBackend::lfs_erase_cb(const lfs_config* const cfg, const lfs_block_t block) {
    if (cfg == nullptr || cfg->context == nullptr) {
        return LFS_ERR_INVAL;
    }
    auto* const self = static_cast<PicoLittleFsConfigBackend*>(cfg->context);
    if (block >= cfg->block_count || (cfg->block_size % FLASH_SECTOR_SIZE) != 0u) {
        return LFS_ERR_INVAL;
    }

    FlashMutation mutation{};
    mutation.erase = true;
    mutation.offset = self->storage_offset_bytes_ + (block * cfg->block_size);
    mutation.size = cfg->block_size;
    const int rc = execute_flash_mutation(&mutation);
    if (rc != 0) {
        self->set_diag_error(DiagOp::EraseSafeExec, LFS_ERR_IO, rc);
        return LFS_ERR_IO;
    }

    const auto* const erased =
        reinterpret_cast<const uint8_t*>(XIP_NOCACHE_NOALLOC_BASE + mutation.offset);
    for (size_t i = 0; i < mutation.size; ++i) {
        if (erased[i] != 0xFFu) {
            self->set_diag_error(DiagOp::EraseVerify, LFS_ERR_IO, static_cast<int>(i));
            return LFS_ERR_IO;
        }
    }
    return 0;
}

int PicoLittleFsConfigBackend::lfs_sync_cb(const lfs_config* const /*cfg*/) {
    return 0;
}

}  // namespace prf::config
