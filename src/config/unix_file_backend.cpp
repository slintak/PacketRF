#include "config/unix_file_backend.hpp"

#include <fstream>
#include <iterator>
#include <utility>

namespace prf::config {

UnixFileConfigBackend::UnixFileConfigBackend(std::filesystem::path root_dir) : root_dir_(std::move(root_dir)) {}

ConfigReadStatus UnixFileConfigBackend::read_file(std::string_view relative_path, std::vector<uint8_t>* const out_bytes) {
    if (out_bytes == nullptr) {
        return ConfigReadStatus::Error;
    }

    const std::filesystem::path full_path = to_full_path(relative_path);
    std::error_code ec{};
    if (!std::filesystem::exists(full_path, ec) || ec) {
        return ConfigReadStatus::NotFound;
    }
    if (!std::filesystem::is_regular_file(full_path, ec) || ec) {
        return ConfigReadStatus::Error;
    }

    std::ifstream input(full_path, std::ios::binary);
    if (!input.is_open()) {
        return ConfigReadStatus::Error;
    }

    out_bytes->assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    if (input.bad()) {
        return ConfigReadStatus::Error;
    }
    return ConfigReadStatus::Ok;
}

bool UnixFileConfigBackend::write_file_atomic(std::string_view relative_path, const std::vector<uint8_t>& bytes) {
    const std::filesystem::path full_path = to_full_path(relative_path);
    const std::filesystem::path tmp_path = full_path.string() + ".tmp";

    std::error_code ec{};
    const auto parent = full_path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            return false;
        }
    }

    {
        std::ofstream output(tmp_path, std::ios::binary | std::ios::trunc);
        if (!output.is_open()) {
            return false;
        }
        output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        output.flush();
        if (!output.good()) {
            return false;
        }
    }

    std::filesystem::remove(full_path, ec);
    ec.clear();
    std::filesystem::rename(tmp_path, full_path, ec);
    if (ec) {
        std::filesystem::remove(tmp_path, ec);
        return false;
    }
    return true;
}

bool UnixFileConfigBackend::remove_file(std::string_view relative_path) {
    std::error_code ec{};
    (void)std::filesystem::remove(to_full_path(relative_path), ec);
    return !ec;
}

std::filesystem::path UnixFileConfigBackend::to_full_path(const std::string_view relative_path) const {
    return root_dir_ / std::filesystem::path(relative_path);
}

}  // namespace prf::config
