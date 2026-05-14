#include "crypto/keyring_store.hpp"

#include <algorithm>
#include <array>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "tinycbor/tinycbor_helpers.hpp"
#include "crypto/ed25519.hpp"

namespace prf::crypto {

namespace {

constexpr std::string_view kEntryCount = "entry_count";
constexpr std::string_view kKeyIdSuffix = ".key_id";
constexpr std::string_view kPublicKeySuffix = ".public_key";
constexpr std::string_view kFlagsSuffix = ".flags";

const prf::tinycbor_helpers::ScalarValue* find_key(
    const std::unordered_map<std::string, prf::tinycbor_helpers::ScalarValue>& map,
    std::string_view key
) {
    const auto it = map.find(std::string(key));
    if (it == map.end()) {
        return nullptr;
    }
    return &it->second;
}

std::string make_entry_key(const size_t idx, const std::string_view suffix) {
    return std::string("entry") + std::to_string(idx) + std::string(suffix);
}

bool parse_key_id_value(const prf::tinycbor_helpers::ScalarValue& value, KeyId* const out) {
    if (out == nullptr) {
        return false;
    }
    const auto* bytes = std::get_if<std::vector<uint8_t>>(&value);
    if (bytes == nullptr || bytes->size() != out->size()) {
        return false;
    }
    for (size_t i = 0; i < out->size(); ++i) {
        (*out)[i] = (*bytes)[i];
    }
    return true;
}

bool parse_public_key_value(const prf::tinycbor_helpers::ScalarValue& value, Ed25519PublicKey* const out) {
    if (out == nullptr) {
        return false;
    }
    const auto* bytes = std::get_if<std::vector<uint8_t>>(&value);
    if (bytes == nullptr || bytes->size() != out->size()) {
        return false;
    }
    for (size_t i = 0; i < out->size(); ++i) {
        (*out)[i] = (*bytes)[i];
    }
    return true;
}

}  // namespace

KeyringStore::KeyringStore(std::shared_ptr<prf::config::IConfigBackend> backend)
    : KeyringStore(std::move(backend), Paths{}) {}

KeyringStore::KeyringStore(std::shared_ptr<prf::config::IConfigBackend> backend, const Paths paths)
    : backend_(std::move(backend)), paths_(paths) {}

bool KeyringStore::for_each(const TrustedKeyVisitor visitor, void* const user_ctx, size_t* const out_count) const {
    if (visitor == nullptr) {
        return false;
    }
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    if (!ensure_loaded_locked()) {
        return false;
    }
    size_t count = 0u;
    for (const auto& record : records_) {
        if (!visitor(record, user_ctx)) {
            return false;
        }
        ++count;
    }
    if (out_count != nullptr) {
        *out_count = count;
    }
    return true;
}

bool KeyringStore::add(
    const Ed25519PublicKey& public_key,
    const KeyFlags flags,
    KeyId* const out_key_id
) {
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    if (!ensure_loaded_locked()) {
        return false;
    }

    KeyId key_id{};
    if (!Ed25519::key_id(public_key, &key_id)) {
        return false;
    }

    for (const TrustedKeyRecord& rec : records_) {
        if (rec.key_id == key_id) {
            return false;
        }
    }

    TrustedKeyRecord rec{};
    rec.key_id = key_id;
    rec.public_key = public_key;
    rec.flags = flags & KeyFlags::ALL;
    records_.push_back(rec);

    if (!commit_locked()) {
        records_.pop_back();
        return false;
    }

    if (out_key_id != nullptr) {
        *out_key_id = key_id;
    }
    return true;
}

bool KeyringStore::remove(const std::span<const uint8_t> key_id) {
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    if (!ensure_loaded_locked()) {
        return false;
    }

    KeyId wanted{};
    if (!key_id_from_span(key_id, &wanted)) {
        return false;
    }

    const auto it = std::find_if(records_.begin(), records_.end(), [&](const TrustedKeyRecord& rec) {
        return rec.key_id == wanted;
    });
    if (it == records_.end()) {
        return false;
    }

    const TrustedKeyRecord removed = *it;
    records_.erase(it);
    if (!commit_locked()) {
        records_.push_back(removed);
        return false;
    }
    return true;
}

bool KeyringStore::update_flags(
    const std::span<const uint8_t> key_id,
    const KeyFlags mask,
    const KeyFlags values
) {
    const KeyFlags effective_mask = mask & KeyFlags::ALL;
    if (effective_mask == KeyFlags::NONE) {
        return false;
    }

    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    if (!ensure_loaded_locked()) {
        return false;
    }

    KeyId wanted{};
    if (!key_id_from_span(key_id, &wanted)) {
        return false;
    }

    for (TrustedKeyRecord& rec : records_) {
        if (rec.key_id != wanted) {
            continue;
        }
        const KeyFlags old_flags = rec.flags;
        rec.flags = static_cast<KeyFlags>(
            (static_cast<uint32_t>(rec.flags) & ~static_cast<uint32_t>(effective_mask)) |
            (static_cast<uint32_t>(values & effective_mask))
        );
        if (!commit_locked()) {
            rec.flags = old_flags;
            return false;
        }
        return true;
    }

    return false;
}

bool KeyringStore::is_admin_key(const std::span<const uint8_t> key_id) const {
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    if (!ensure_loaded_locked()) {
        return false;
    }

    KeyId wanted{};
    if (!key_id_from_span(key_id, &wanted)) {
        return false;
    }

    for (const TrustedKeyRecord& rec : records_) {
        if (rec.key_id == wanted) {
            return has_flag(rec.flags, KeyFlags::TRUSTED) && has_flag(rec.flags, KeyFlags::ADMIN);
        }
    }
    return false;
}

bool KeyringStore::public_key(const std::span<const uint8_t> key_id, Ed25519PublicKey* const out_public_key) const {
    if (out_public_key == nullptr) {
        return false;
    }

    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    if (!ensure_loaded_locked()) {
        return false;
    }

    KeyId wanted{};
    if (!key_id_from_span(key_id, &wanted)) {
        return false;
    }

    for (const TrustedKeyRecord& rec : records_) {
        if (rec.key_id == wanted) {
            *out_public_key = rec.public_key;
            return true;
        }
    }
    return false;
}

bool KeyringStore::has_admin_trusted_key() const {
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    if (!ensure_loaded_locked()) {
        return false;
    }
    for (const TrustedKeyRecord& rec : records_) {
        if (has_flag(rec.flags, KeyFlags::TRUSTED) && has_flag(rec.flags, KeyFlags::ADMIN)) {
            return true;
        }
    }
    return false;
}

bool KeyringStore::ensure_loaded_locked() const {
    if (loaded_) {
        return true;
    }
    loaded_ = true;
    records_.clear();

    if (backend_ == nullptr || paths_.keyring_file == nullptr) {
        return false;
    }

    std::vector<uint8_t> bytes{};
    const auto status = backend_->read_file(paths_.keyring_file, &bytes);
    if (status == prf::config::ConfigReadStatus::NotFound) {
        return true;
    }
    if (status != prf::config::ConfigReadStatus::Ok) {
        return false;
    }

    std::unordered_map<std::string, prf::tinycbor_helpers::ScalarValue> map{};
    prf::tinycbor_helpers::TextKeyedEntries decoded_entries{};
    if (!prf::tinycbor_helpers::decode_text_keyed_map(bytes, &decoded_entries, true)) {
        records_.clear();
        return false;
    }
    for (auto& [k, v] : decoded_entries) {
        map.insert_or_assign(std::move(k), std::move(v));
    }

    const prf::tinycbor_helpers::ScalarValue* const count_value = find_key(map, kEntryCount);
    uint64_t entry_count = 0u;
    if (count_value == nullptr) {
        return false;
    }
    const auto* count_u64 = std::get_if<uint64_t>(count_value);
    if (count_u64 == nullptr) {
        return false;
    }
    entry_count = *count_u64;

    for (size_t i = 0u; i < static_cast<size_t>(entry_count); ++i) {
        const prf::tinycbor_helpers::ScalarValue* const id_value = find_key(map, make_entry_key(i, kKeyIdSuffix));
        const prf::tinycbor_helpers::ScalarValue* const public_key_value = find_key(map, make_entry_key(i, kPublicKeySuffix));
        const prf::tinycbor_helpers::ScalarValue* const flags_value = find_key(map, make_entry_key(i, kFlagsSuffix));
        if (id_value == nullptr || public_key_value == nullptr) {
            return false;
        }

        TrustedKeyRecord rec{};
        if (!parse_key_id_value(*id_value, &rec.key_id)) {
            return false;
        }
        if (!parse_public_key_value(*public_key_value, &rec.public_key)) {
            return false;
        }
        if (flags_value != nullptr) {
            const auto* flags_u64 = std::get_if<uint64_t>(flags_value);
            if (flags_u64 == nullptr) {
                return false;
            }
            const uint64_t flags_raw = *flags_u64;
            rec.flags = static_cast<KeyFlags>(static_cast<uint32_t>(flags_raw) & static_cast<uint32_t>(KeyFlags::ALL));
        } else {
            // Backward-compatible load path for earlier boolean-based keyring records.
            const prf::tinycbor_helpers::ScalarValue* const trusted_value = find_key(map, make_entry_key(i, ".trusted"));
            const prf::tinycbor_helpers::ScalarValue* const admin_value = find_key(map, make_entry_key(i, ".admin"));
            const prf::tinycbor_helpers::ScalarValue* const npr_peer_value = find_key(map, make_entry_key(i, ".npr_peer"));
            bool trusted = false;
            bool admin = false;
            bool npr_peer = false;
            if (
                trusted_value == nullptr || admin_value == nullptr || npr_peer_value == nullptr ||
                !std::holds_alternative<bool>(*trusted_value) || !std::holds_alternative<bool>(*admin_value) ||
                !std::holds_alternative<bool>(*npr_peer_value)
            ) {
                return false;
            }
            trusted = std::get<bool>(*trusted_value);
            admin = std::get<bool>(*admin_value);
            npr_peer = std::get<bool>(*npr_peer_value);
            rec.flags = KeyFlags::NONE;
            if (trusted) {
                rec.flags |= KeyFlags::TRUSTED;
            }
            if (admin) {
                rec.flags |= KeyFlags::ADMIN;
            }
            if (npr_peer) {
                rec.flags |= KeyFlags::NPR_PEER;
            }
        }

        KeyId computed{};
        if (!Ed25519::key_id(rec.public_key, &computed) || computed != rec.key_id) {
            return false;
        }

        records_.push_back(rec);
    }

    return true;
}

bool KeyringStore::commit_locked() {
    if (backend_ == nullptr || paths_.keyring_file == nullptr) {
        return false;
    }

    prf::tinycbor_helpers::TextKeyedEntries map{};
    map.reserve(1u + records_.size() * 3u);
    map.emplace_back(std::string(kEntryCount), static_cast<uint64_t>(records_.size()));
    for (size_t i = 0u; i < records_.size(); ++i) {
        const TrustedKeyRecord& rec = records_[i];
        map.emplace_back(make_entry_key(i, kKeyIdSuffix), std::vector<uint8_t>(rec.key_id.begin(), rec.key_id.end()));
        map.emplace_back(
            make_entry_key(i, kPublicKeySuffix),
            std::vector<uint8_t>(rec.public_key.begin(), rec.public_key.end())
        );
        map.emplace_back(
            make_entry_key(i, kFlagsSuffix),
            static_cast<uint64_t>(static_cast<uint32_t>(rec.flags & KeyFlags::ALL))
        );
    }

    std::vector<uint8_t> bytes{};
    if (!prf::tinycbor_helpers::encode_text_keyed_map(map, &bytes)) {
        return false;
    }

    return backend_->write_file_atomic(paths_.keyring_file, bytes);
}

bool KeyringStore::key_id_from_span(const std::span<const uint8_t> in, KeyId* const out_key_id) {
    if (out_key_id == nullptr || in.size() != out_key_id->size()) {
        return false;
    }
    for (size_t i = 0; i < out_key_id->size(); ++i) {
        (*out_key_id)[i] = in[i];
    }
    return true;
}

}  // namespace prf::crypto
