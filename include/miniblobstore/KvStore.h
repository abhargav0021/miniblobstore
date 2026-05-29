#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace miniblobstore {

class KvStore {
public:
    struct ValueRecord {
        std::string value;
        std::uint64_t timestamp;
    };

    struct VerificationError {
        std::uint64_t record_offset;
        std::uint32_t expected_crc32;
        std::uint32_t actual_crc32;
    };

    explicit KvStore(std::string data_file = "miniblobstore.data", bool fsync_on_write = true);
    ~KvStore();

    KvStore(const KvStore&) = delete;
    KvStore& operator=(const KvStore&) = delete;

    void put(const std::string& key, const std::string& value);
    std::uint64_t put_with_timestamp(const std::string& key, const std::string& value);
    std::optional<std::string> get(const std::string& key) const;
    std::optional<ValueRecord> get_record(const std::string& key) const;
    bool remove(const std::string& key);
    std::uint64_t remove_with_timestamp(const std::string& key);
    std::size_t size() const;
    std::vector<VerificationError> verify() const;
    void compact();

private:
    struct KeyDirEntry {
        std::uint64_t value_offset;
        std::uint32_t value_size;
        std::uint64_t timestamp;
    };

    void recover();
    std::uint64_t append_record(const std::string& key, const std::optional<std::string>& value);
    std::uint64_t next_timestamp();

    std::string data_file_;
    bool fsync_on_write_;
    int fd_;
    std::uint64_t last_timestamp_;
    std::unordered_map<std::string, KeyDirEntry> keydir_;
};

}  // namespace miniblobstore
