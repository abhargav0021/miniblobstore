#include "miniblobstore/KvStore.h"

#include <chrono>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

int failures = 0;
int file_counter = 0;

void expect(bool condition, const std::string& message)
{
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

std::string test_file_path(const std::string& name)
{
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    return "/tmp/miniblobstore-" + name + "-" + std::to_string(now) + "-"
        + std::to_string(file_counter++) + ".data";
}

class TempDataFile {
public:
    explicit TempDataFile(std::string name)
        : path_(test_file_path(name))
    {
        std::remove(path_.c_str());
    }

    ~TempDataFile()
    {
        std::remove(path_.c_str());
    }

    const std::string& path() const
    {
        return path_;
    }

private:
    std::string path_;
};

void append_u32_le(std::ofstream& out, std::uint32_t value)
{
    for (int shift = 0; shift < 32; shift += 8) {
        const char byte = static_cast<char>((value >> shift) & 0xffU);
        out.write(&byte, 1);
    }
}

void append_u64_le(std::ofstream& out, std::uint64_t value)
{
    for (int shift = 0; shift < 64; shift += 8) {
        const char byte = static_cast<char>((value >> shift) & 0xffU);
        out.write(&byte, 1);
    }
}

void append_truncated_record(const std::string& path)
{
    std::ofstream out(path, std::ios::binary | std::ios::app);

    append_u32_le(out, 0);
    append_u64_le(out, 123456);
    append_u32_le(out, 8);
    append_u32_le(out, 5);
    out.write("part", 4);
}

std::uint64_t file_size(const std::string& path)
{
    struct stat file_stat = {};
    if (stat(path.c_str(), &file_stat) != 0) {
        return 0;
    }
    return static_cast<std::uint64_t>(file_stat.st_size);
}

void corrupt_byte(const std::string& path, std::streamoff offset)
{
    std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
    file.seekg(offset);
    char byte = 0;
    file.read(&byte, 1);
    byte = static_cast<char>(byte ^ 0x01);
    file.seekp(offset);
    file.write(&byte, 1);
}

void write_string_to_fd(int fd, const std::string& value)
{
    std::size_t total = 0;
    while (total < value.size()) {
        const auto written = write(fd, value.data() + total, value.size() - total);
        if (written <= 0) {
            _exit(3);
        }
        total += static_cast<std::size_t>(written);
    }
}

void test_put_and_get()
{
    TempDataFile file("put-get");
    miniblobstore::KvStore store(file.path(), false);

    store.put("alpha", "one");

    const auto value = store.get("alpha");
    expect(value.has_value(), "put value should be retrievable");
    expect(value == "one", "retrieved value should match inserted value");
    expect(store.size() == 1, "size should be one after one insert");
}

void test_overwrite()
{
    TempDataFile file("overwrite");
    miniblobstore::KvStore store(file.path(), false);

    store.put("alpha", "one");
    store.put("alpha", "two");

    expect(store.get("alpha") == "two", "put should overwrite an existing key");
    expect(store.size() == 1, "overwrite should not increase size");
}

void test_remove_existing_key()
{
    TempDataFile file("remove");
    miniblobstore::KvStore store(file.path(), false);

    store.put("alpha", "one");

    expect(store.remove("alpha"), "remove should return true for an existing key");
    expect(!store.get("alpha").has_value(), "removed key should not be retrievable");
    expect(store.size() == 0, "size should be zero after removing the only key");
}

void test_missing_key()
{
    TempDataFile file("missing");
    miniblobstore::KvStore store(file.path(), false);

    expect(!store.get("missing").has_value(), "missing key should return nullopt");
    expect(!store.remove("missing"), "remove should return false for a missing key");
    expect(store.size() == 0, "missing-key operations should not change size");
}

void test_persistence_across_reopen()
{
    TempDataFile file("persist");
    {
        miniblobstore::KvStore store(file.path(), false);
        store.put("alpha", "one");
    }

    miniblobstore::KvStore reopened(file.path(), false);
    expect(reopened.get("alpha") == "one", "value should survive reopening the store");
    expect(reopened.size() == 1, "reopened store should rebuild size from the log");
}

void test_overwrite_then_reopen()
{
    TempDataFile file("overwrite-reopen");
    {
        miniblobstore::KvStore store(file.path(), false);
        store.put("alpha", "one");
        store.put("alpha", "two");
    }

    miniblobstore::KvStore reopened(file.path(), false);
    expect(reopened.get("alpha") == "two", "latest overwritten value should survive reopening");
    expect(reopened.size() == 1, "overwritten key should have one live keydir entry");
}

void test_delete_then_reopen()
{
    TempDataFile file("delete-reopen");
    {
        miniblobstore::KvStore store(file.path(), false);
        store.put("alpha", "one");
        store.remove("alpha");
    }

    miniblobstore::KvStore reopened(file.path(), false);
    expect(!reopened.get("alpha").has_value(), "deleted key should stay deleted after reopening");
    expect(reopened.size() == 0, "deleted key should not be present in rebuilt keydir");
}

void test_recovery_skips_truncated_final_record()
{
    TempDataFile file("truncated");
    {
        miniblobstore::KvStore store(file.path(), false);
        store.put("alive", "ok");
    }

    append_truncated_record(file.path());

    miniblobstore::KvStore reopened(file.path(), false);
    expect(reopened.get("alive") == "ok", "valid record before torn tail should recover");
    expect(!reopened.get("partial").has_value(), "truncated final record should be ignored");
    expect(reopened.size() == 1, "torn tail should not add a keydir entry");
}

void test_verify_catches_corrupted_record()
{
    TempDataFile file("verify-corrupt");
    miniblobstore::KvStore store(file.path(), false);
    store.put("alpha", "one");

    corrupt_byte(file.path(), 20 + 5);

    const auto errors = store.verify();
    expect(errors.size() == 1, "verify should report one corrupted record");
    if (!errors.empty()) {
        expect(errors.front().record_offset == 0, "corrupted first record should be reported at offset zero");
    }
}

void test_compaction_reduces_file_size_and_preserves_live_data()
{
    TempDataFile file("compact");
    miniblobstore::KvStore store(file.path(), false);

    for (int i = 0; i < 80; ++i) {
        store.put("alpha", "value-" + std::to_string(i));
    }
    store.put("beta", "two");
    store.put("deleted", "old");
    store.remove("deleted");

    const std::uint64_t before = file_size(file.path());
    store.compact();
    const std::uint64_t after = file_size(file.path());

    expect(after < before, "compaction should reduce file size");
    expect(store.get("alpha") == "value-79", "compaction should preserve latest overwritten value");
    expect(store.get("beta") == "two", "compaction should preserve other live values");
    expect(!store.get("deleted").has_value(), "compaction should not resurrect deleted values");
    expect(store.verify().empty(), "compacted file should verify cleanly");

    miniblobstore::KvStore reopened(file.path(), false);
    expect(reopened.get("alpha") == "value-79", "compacted value should survive reopen");
    expect(reopened.get("beta") == "two", "compacted second value should survive reopen");
    expect(reopened.size() == 2, "compacted keydir should contain only live keys");
}

void test_fork_and_kill_crash_recovery()
{
    TempDataFile file("crash");
    int pipe_fds[2] = {};
    if (pipe(pipe_fds) != 0) {
        expect(false, "pipe should be created for crash test");
        return;
    }

    const int record_count = 100;
    const auto seed = std::chrono::steady_clock::now().time_since_epoch().count();
    const int kill_after = 10 + static_cast<int>(seed % 40);
    const pid_t child = fork();
    if (child < 0) {
        close(pipe_fds[0]);
        close(pipe_fds[1]);
        expect(false, "fork should succeed for crash test");
        return;
    }

    if (child == 0) {
        close(pipe_fds[0]);
        try {
            miniblobstore::KvStore store(file.path(), true);
            for (int i = 0; i < record_count; ++i) {
                store.put("key-" + std::to_string(i), "value-" + std::to_string(i));
                write_string_to_fd(pipe_fds[1], std::to_string(i) + "\n");
                usleep(5000);
            }
        } catch (...) {
            _exit(2);
        }
        close(pipe_fds[1]);
        _exit(0);
    }

    close(pipe_fds[1]);
    std::vector<int> acknowledged;
    std::string line;
    char ch = 0;
    while (acknowledged.size() < static_cast<std::size_t>(kill_after)) {
        const auto result = read(pipe_fds[0], &ch, 1);
        if (result <= 0) {
            break;
        }
        if (ch == '\n') {
            acknowledged.push_back(std::stoi(line));
            line.clear();
        } else {
            line.push_back(ch);
        }
    }

    usleep(static_cast<useconds_t>(seed % 7000));
    kill(child, SIGKILL);
    int status = 0;
    waitpid(child, &status, 0);

    while (true) {
        const auto result = read(pipe_fds[0], &ch, 1);
        if (result <= 0) {
            break;
        }
        if (ch == '\n') {
            acknowledged.push_back(std::stoi(line));
            line.clear();
        } else {
            line.push_back(ch);
        }
    }
    if (!line.empty()) {
        acknowledged.push_back(std::stoi(line));
    }
    close(pipe_fds[0]);

    miniblobstore::KvStore reopened(file.path(), true);
    expect(reopened.verify().empty(), "crash-recovered file should not contain corrupt records");
    for (const int index : acknowledged) {
        const std::string key = "key-" + std::to_string(index);
        const std::string value = "value-" + std::to_string(index);
        expect(reopened.get(key) == value, "acknowledged write should be present after crash recovery");
    }
}

}  // namespace

int main()
{
    test_put_and_get();
    test_overwrite();
    test_remove_existing_key();
    test_missing_key();
    test_persistence_across_reopen();
    test_overwrite_then_reopen();
    test_delete_then_reopen();
    test_recovery_skips_truncated_final_record();
    test_verify_catches_corrupted_record();
    test_compaction_reduces_file_size_and_preserves_live_data();
    test_fork_and_kill_crash_recovery();

    if (failures != 0) {
        std::cerr << failures << " test assertion(s) failed\n";
        return EXIT_FAILURE;
    }

    std::cout << "All KvStore tests passed\n";
    return EXIT_SUCCESS;
}
