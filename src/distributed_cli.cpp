#include "miniblobstore/ClusterConfig.h"
#include "miniblobstore/DistributedClient.h"

#include <exception>
#include <iostream>
#include <string>

namespace {

void print_prompt()
{
    std::cout << "cluster> " << std::flush;
}

}  // namespace

int main(int argc, char* argv[])
{
    if (argc != 2) {
        std::cerr << "usage: " << argv[0] << " <cluster-config>\n";
        return 1;
    }

    try {
        miniblobstore::DistributedClient client(miniblobstore::load_cluster_config(argv[1]));
        std::string command;
        print_prompt();
        while (std::cin >> command) {
            try {
                if (command == "put") {
                    std::string key;
                    std::string value;
                    if (!(std::cin >> key >> value)) {
                        std::cerr << "usage: put <key> <value>\n";
                        return 1;
                    }
                    std::cout << (client.put(key, value) ? "OK" : "QUORUM_FAILED") << '\n';
                } else if (command == "get") {
                    std::string key;
                    if (!(std::cin >> key)) {
                        std::cerr << "usage: get <key>\n";
                        return 1;
                    }
                    const auto result = client.get(key);
                    if (result.has_value()) {
                        std::cout << result->value << '\n';
                    } else {
                        std::cout << "NOT_FOUND\n";
                    }
                } else if (command == "del") {
                    std::string key;
                    if (!(std::cin >> key)) {
                        std::cerr << "usage: del <key>\n";
                        return 1;
                    }
                    std::cout << (client.remove(key) ? "OK" : "QUORUM_FAILED") << '\n';
                } else if (command == "exit") {
                    break;
                } else {
                    std::cerr << "commands: put <key> <value>, get <key>, del <key>, exit\n";
                }
            } catch (const std::exception& error) {
                std::cerr << "ERROR: " << error.what() << '\n';
            }
            print_prompt();
        }
    } catch (const std::exception& error) {
        std::cerr << "ERROR: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
