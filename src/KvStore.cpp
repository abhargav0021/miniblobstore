#include "miniblobstore/KvStore.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace miniblobstore {
namespace {

constexpr std::uint32_t tombstone_value_size = std::numeric_limits<std::uint32_t>::max();
constexpr std::size_t header_size = 20;

std::runtime_error system_error(const std::string& action, const std::string& path)
{
    return std::runtime_error(action + " '" + path + "': " + std::strerror(errno));
}

void append_u32_le(std::vector<char>& bytes, std::uint32_t value)
{
    for (int shift = 0; shift < 32; shift += 8) {
        bytes.push_back(static_cast<char>((value >> shift) & 0xffU));
    }
}

void append_u64_le(std::vector<char>& bytes, std::uint64_t value)
{
    for (int shift = 0; shift < 64; shift += 8) {
        bytes.push_back(static_cast<char>((value >> shift) & 0xffU));
    }
}

std::uint32_t read_u32_le(const char* bytes)
{
    return static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[0]))
        | (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[1])) << 8U)
        | (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[2])) << 16U)
        | (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[3])) << 24U);
}

std::uint64_t read_u64_le(const char* bytes)
{
    std::uint64_t value = 0;
    for (int index = 7; index >= 0; --index) {
        value = (value << 8U) | static_cast<unsigned char>(bytes[index]);
    }
    return value;
}

std::uint32_t crc32(const std::vector<char>& bytes)
{
    std::uint32_t crc = 0xffffffffU;
    for (const char byte : bytes) {
        crc ^= static_cast<unsigned char>(byte);
        for (int bit = 0; bit < 8; ++bit) {
            const std::uint32_t mask = static_cast<std::uint32_t>(0U - (crc & 1U));
            crc = (crc >> 1U) ^ (0xedb88320U & mask);
        }
    }

    return crc ^ 0xffffffffU;
}

std::uint64_t file_size(int fd, const std::string& path)
{
    struct stat file_stat = {};
    if (::fstat(fd, &file_stat) != 0) {
        throw system_error("stat", path);
    }
    return static_cast<std::uint64_t>(file_stat.st_size);
}

bool read_exact(int fd, std::uint64_t offset, char* buffer, std::size_t size)
{
    std::size_t total = 0;
    while (total < size) {
        const auto result = ::pread(
            fd,
            buffer + total,
            size - total,
            static_cast<off_t>(offset + total));
        if (result == 0) {
            return false;
        }
        if (result < 0) {
            if (errno == EINTR) {
                continue;
            }
            throw std::runtime_error(std::string("read failed: ") + std::strerror(errno));
        }
        total += static_cast<std::size_t>(result);
    }

    return true;
}

void write_all(int fd, const std::vector<char>& bytes)
{
    std::size_t total = 0;
    while (total < bytes.size()) {
        const auto result = ::write(fd, bytes.data() + total, bytes.size() - total);
        if (result < 0) {
            if (errno == EINTR) {
                continue;
            }
            throw std::runtime_error(std::string("write failed: ") + std::strerror(errno));
        }
        total += static_cast<std::size_t>(result);
    }
}

std::uint64_t now_timestamp()
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
}

std::vector<char> make_payload(
    std::uint64_t timestamp,
    const std::string& key,
    const std::optional<std::string>& value)
{
    if (key.size() > std::numeric_limits<std::uint32_t>::max()) {
        throw std::length_error("key is too large");
    }
    if (value.has_value() && value->size() >= tombstone_value_size) {
        throw std::length_error("value is too large");
    }

    std::vector<char> payload;
    payload.reserve(16 + key.size() + (value.has_value() ? value->size() : 0));
    append_u64_le(payload, timestamp);
    append_u32_le(payload, static_cast<std::uint32_t>(key.size()));
    // A value_size of 0xffffffff marks a tombstone record and has no value bytes.
    append_u32_le(payload, value.has_value() ? static_cast<std::uint32_t>(value->size()) : tombstone_value_size);
    payload.insert(payload.end(), key.begin(), key.end());
    if (value.has_value()) {
        payload.insert(payload.end(), value->begin(), value->end());
    }

    return payload;
}

std::vector<char> make_record(
    std::uint64_t timestamp,
    const std::string& key,
    const std::optional<std::string>& value)
{
    std::vector<char> payload = make_payload(timestamp, key, value);
    const std::uint32_t checksum = crc32(payload);

    std::vector<char> record;
    record.reserve(4 + payload.size());
    append_u32_le(record, checksum);
    record.insert(record.end(), payload.begin(), payload.end());
    return record;
}

}  // namespace

KvStore::KvStore(std::string data_file, bool fsync_on_write)
    : data_file_(std::move(data_file)),
      fsync_on_write_(fsync_on_write),
      fd_(-1),
      last_timestamp_(0)
{
    fd_ = ::open(data_file_.c_str(), O_RDWR | O_CREAT, 0644);
    if (fd_ < 0) {
        throw system_error("open", data_file_);
    }

    recover();
}

KvStore::~KvStore()
{
    if (fd_ >= 0) {
        ::close(fd_);
    }
}

void KvStore::put(const std::string& key, const std::string& value)
{
    put_with_timestamp(key, value);
}

std::uint64_t KvStore::put_with_timestamp(const std::string& key, const std::string& value)
{
    return append_record(key, value);
}

std::optional<std::string> KvStore::get(const std::string& key) const
{
    const auto record = get_record(key);
    if (!record.has_value()) {
        return std::nullopt;
    }

    return record->value;
}

std::optional<KvStore::ValueRecord> KvStore::get_record(const std::string& key) const
{
    const auto iter = keydir_.find(key);
    if (iter == keydir_.end()) {
        return std::nullopt;
    }

    const KeyDirEntry& entry = iter->second;
    const std::uint64_t record_offset = entry.value_offset - key.size() - header_size;
    char header[header_size] = {};
    if (!read_exact(fd_, record_offset, header, sizeof(header))) {
        throw std::runtime_error("record disappeared while reading");
    }

    const std::uint32_t stored_crc = read_u32_le(header);
    const std::uint64_t timestamp = read_u64_le(header + 4);
    const std::uint32_t key_size = read_u32_le(header + 12);
    const std::uint32_t value_size = read_u32_le(header + 16);
    if (timestamp != entry.timestamp || key_size != key.size() || value_size != entry.value_size) {
        throw std::runtime_error("keydir entry does not match stored record metadata");
    }

    std::string stored_key(key_size, '\0');
    if (!read_exact(fd_, record_offset + header_size, stored_key.data(), stored_key.size())) {
        throw std::runtime_error("record key disappeared while reading");
    }
    if (stored_key != key) {
        throw std::runtime_error("keydir entry points to the wrong key");
    }

    std::string value(value_size, '\0');
    if (!read_exact(fd_, entry.value_offset, value.data(), value.size())) {
        throw std::runtime_error("record value disappeared while reading");
    }

    std::vector<char> payload;
    payload.reserve(16 + stored_key.size() + value.size());
    payload.insert(payload.end(), header + 4, header + header_size);
    payload.insert(payload.end(), stored_key.begin(), stored_key.end());
    payload.insert(payload.end(), value.begin(), value.end());
    if (crc32(payload) != stored_crc) {
        throw std::runtime_error("crc32 mismatch while reading key '" + key + "'");
    }

    return ValueRecord{value, entry.timestamp};
}

bool KvStore::remove(const std::string& key)
{
    const bool existed = keydir_.find(key) != keydir_.end();
    remove_with_timestamp(key);
    return existed;
}

std::uint64_t KvStore::remove_with_timestamp(const std::string& key)
{
    return append_record(key, std::nullopt);
}

std::size_t KvStore::size() const
{
    return keydir_.size();
}

std::vector<KvStore::VerificationError> KvStore::verify() const
{
    std::vector<VerificationError> errors;
    const std::uint64_t end = file_size(fd_, data_file_);
    std::uint64_t offset = 0;

    while (offset < end) {
        if (offset + header_size > end) {
            break;
        }

        char header[header_size] = {};
        if (!read_exact(fd_, offset, header, sizeof(header))) {
            break;
        }

        const std::uint32_t stored_crc = read_u32_le(header);
        const std::uint32_t key_size = read_u32_le(header + 12);
        const std::uint32_t value_size = read_u32_le(header + 16);
        const bool is_tombstone = value_size == tombstone_value_size;
        const std::uint64_t value_bytes = is_tombstone ? 0 : value_size;
        const std::uint64_t key_offset = offset + header_size;
        const std::uint64_t value_offset = key_offset + key_size;
        const std::uint64_t next_offset = value_offset + value_bytes;
        if (next_offset > end) {
            break;
        }

        std::string key(key_size, '\0');
        if (!read_exact(fd_, key_offset, key.data(), key.size())) {
            break;
        }

        std::string value;
        if (!is_tombstone) {
            value.assign(value_size, '\0');
            if (!read_exact(fd_, value_offset, value.data(), value.size())) {
                break;
            }
        }

        std::vector<char> payload;
        payload.reserve(16 + key.size() + value.size());
        payload.insert(payload.end(), header + 4, header + header_size);
        payload.insert(payload.end(), key.begin(), key.end());
        payload.insert(payload.end(), value.begin(), value.end());

        const std::uint32_t actual_crc = crc32(payload);
        if (actual_crc != stored_crc) {
            errors.push_back(VerificationError{offset, stored_crc, actual_crc});
        }

        offset = next_offset;
    }

    return errors;
}

void KvStore::compact()
{
    const std::string temp_file = data_file_ + ".compact.tmp";
    int temp_fd = ::open(temp_file.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (temp_fd < 0) {
        throw system_error("open", temp_file);
    }

    try {
        for (const auto& item : keydir_) {
            const std::string& key = item.first;
            const KeyDirEntry& entry = item.second;
            const auto value = get(key);
            if (!value.has_value()) {
                continue;
            }

            const std::vector<char> record = make_record(entry.timestamp, key, *value);
            write_all(temp_fd, record);
        }

        if (::fsync(temp_fd) != 0) {
            throw system_error("fsync", temp_file);
        }
        if (::close(temp_fd) != 0) {
            temp_fd = -1;
            throw system_error("close", temp_file);
        }
        temp_fd = -1;
    } catch (...) {
        if (temp_fd >= 0) {
            ::close(temp_fd);
        }
        ::unlink(temp_file.c_str());
        throw;
    }

    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }

    if (::rename(temp_file.c_str(), data_file_.c_str()) != 0) {
        const int rename_errno = errno;
        fd_ = ::open(data_file_.c_str(), O_RDWR | O_CREAT, 0644);
        errno = rename_errno;
        throw system_error("rename", temp_file);
    }

    fd_ = ::open(data_file_.c_str(), O_RDWR | O_CREAT, 0644);
    if (fd_ < 0) {
        throw system_error("open", data_file_);
    }

    last_timestamp_ = 0;
    recover();
}

void KvStore::recover()
{
    keydir_.clear();
    std::uint64_t offset = 0;
    const auto end = file_size(fd_, data_file_);

    while (true) {
        char header[header_size] = {};
        if (!read_exact(fd_, offset, header, sizeof(header))) {
            break;
        }

        const std::uint32_t stored_crc = read_u32_le(header);
        const std::uint64_t timestamp = read_u64_le(header + 4);
        const std::uint32_t key_size = read_u32_le(header + 12);
        const std::uint32_t value_size = read_u32_le(header + 16);
        const bool is_tombstone = value_size == tombstone_value_size;
        const std::uint64_t value_bytes = is_tombstone ? 0 : value_size;
        const std::uint64_t key_offset = offset + header_size;
        const std::uint64_t value_offset = key_offset + key_size;
        const std::uint64_t next_offset = value_offset + value_bytes;
        if (next_offset > end) {
            break;
        }

        std::string key(key_size, '\0');
        if (!read_exact(fd_, key_offset, key.data(), key.size())) {
            break;
        }

        std::string value;
        if (!is_tombstone) {
            value.assign(value_size, '\0');
            if (!read_exact(fd_, value_offset, value.data(), value.size())) {
                break;
            }
        }

        std::vector<char> payload;
        payload.reserve(16 + key.size() + value.size());
        payload.insert(payload.end(), header + 4, header + header_size);
        payload.insert(payload.end(), key.begin(), key.end());
        payload.insert(payload.end(), value.begin(), value.end());
        if (crc32(payload) != stored_crc) {
            throw std::runtime_error("crc32 mismatch during recovery");
        }

        last_timestamp_ = std::max(last_timestamp_, timestamp);
        const auto existing = keydir_.find(key);
        if (existing == keydir_.end() || timestamp >= existing->second.timestamp) {
            if (is_tombstone) {
                keydir_.erase(key);
            } else {
                keydir_[key] = KeyDirEntry{value_offset, value_size, timestamp};
            }
        }

        offset = next_offset;
    }
}

std::uint64_t KvStore::append_record(const std::string& key, const std::optional<std::string>& value)
{
    const std::uint64_t timestamp = next_timestamp();
    const std::vector<char> record = make_record(timestamp, key, value);

    const auto start = ::lseek(fd_, 0, SEEK_END);
    if (start < 0) {
        throw system_error("seek", data_file_);
    }

    write_all(fd_, record);
    if (fsync_on_write_ && ::fsync(fd_) != 0) {
        throw system_error("fsync", data_file_);
    }

    if (value.has_value()) {
        const auto value_offset = static_cast<std::uint64_t>(start) + header_size + key.size();
        keydir_[key] = KeyDirEntry{
            value_offset,
            static_cast<std::uint32_t>(value->size()),
            timestamp};
    } else {
        keydir_.erase(key);
    }

    return timestamp;
}

std::uint64_t KvStore::next_timestamp()
{
    const std::uint64_t current = now_timestamp();
    last_timestamp_ = std::max(current, last_timestamp_ + 1);
    return last_timestamp_;
}

}  // namespace miniblobstore
