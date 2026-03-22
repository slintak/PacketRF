#pragma once

#include <filesystem>

#include "config/backend.hpp"

#ifndef CONFIG_ENABLE_UNIX_FILE_BACKEND
#error "UnixFileConfigBackend is Unix-host-only. Define CONFIG_ENABLE_UNIX_FILE_BACKEND for host builds."
#endif

namespace prf::config {

class UnixFileConfigBackend final : public IConfigBackend {
public:
    explicit UnixFileConfigBackend(std::filesystem::path root_dir);

    ConfigReadStatus read_file(std::string_view relative_path, std::vector<uint8_t>* out_bytes) override;
    bool write_file_atomic(std::string_view relative_path, const std::vector<uint8_t>& bytes) override;
    bool remove_file(std::string_view relative_path) override;

private:
    std::filesystem::path to_full_path(std::string_view relative_path) const;

    std::filesystem::path root_dir_;
};

}  // namespace prf::config
