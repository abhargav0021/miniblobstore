#include "miniblobstore/KvStore.h"

#include <exception>
#include <iostream>
#include <string>

namespace {

void print_prompt()
{
    std::cout << "> " << std::flush;
}

}  // namespace

int main(int argc, char* argv[])
{
    if (argc > 2) {
        std::cerr << "usage: " << argv[0] << " [data-file]\n";
        return 1;
    }

    const std::string data_file = argc == 2 ? argv[1] : "miniblobstore.data";
    miniblobstore::KvStore store(data_file);
    std::string command;

    print_prompt();
    while (std::cin >> command) {
        try {
            if (command == "put") {
                std::string key;
                std::string value;
                if (std::cin >> key >> value) {
                    store.put(key, value);
                    std::cout << "OK\n";
                } else {
                    std::cerr << "usage: put <key> <value>\n";
                    return 1;
                }
            } else if (command == "get") {
                std::string key;
                if (std::cin >> key) {
                    const auto value = store.get(key);
                    if (value.has_value()) {
                        std::cout << *value << '\n';
                    } else {
                        std::cout << "NOT_FOUND\n";
                    }
                } else {
                    std::cerr << "usage: get <key>\n";
                    return 1;
                }
            } else if (command == "del") {
                std::string key;
                if (std::cin >> key) {
                    std::cout << (store.remove(key) ? "OK" : "NOT_FOUND") << '\n';
                } else {
                    std::cerr << "usage: del <key>\n";
                    return 1;
                }
            } else if (command == "verify") {
                const auto errors = store.verify();
                if (errors.empty()) {
                    std::cout << "OK\n";
                } else {
                    for (const auto& error : errors) {
                        std::cout << "BAD_CRC offset=" << error.record_offset
                                  << " expected=" << error.expected_crc32
                                  << " actual=" << error.actual_crc32 << '\n';
                    }
                }
            } else if (command == "compact") {
                store.compact();
                std::cout << "OK\n";
            } else if (command == "exit") {
                break;
            } else {
                std::cerr << "unknown command: " << command << '\n';
                std::cerr << "commands: put <key> <value>, get <key>, del <key>, verify, compact, exit\n";
            }
        } catch (const std::exception& error) {
            std::cerr << "ERROR: " << error.what() << '\n';
        }

        print_prompt();
    }

    return 0;
}
