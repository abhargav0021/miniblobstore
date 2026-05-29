#include "miniblobstore/ClusterConfig.h"

#include <fstream>
#include <stdexcept>
#include <string>

namespace miniblobstore {
namespace {

std::string trim(const std::string& value)
{
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return "";
    }
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

NodeEndpoint parse_endpoint(const std::string& text)
{
    const auto colon = text.rfind(':');
    if (colon == std::string::npos || colon == 0 || colon + 1 >= text.size()) {
        throw std::runtime_error("invalid node endpoint: " + text);
    }

    return NodeEndpoint{text.substr(0, colon), std::stoi(text.substr(colon + 1))};
}

}  // namespace

ClusterConfig load_cluster_config(const std::string& path)
{
    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error("could not open cluster config: " + path);
    }

    ClusterConfig config;
    std::string line;
    while (std::getline(input, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') {
            continue;
        }

        const auto equals = line.find('=');
        if (equals == std::string::npos) {
            config.nodes.push_back(parse_endpoint(line));
            continue;
        }

        const std::string key = trim(line.substr(0, equals));
        const std::string value = trim(line.substr(equals + 1));
        if (key == "replication_factor") {
            config.replication_factor = static_cast<std::size_t>(std::stoul(value));
        } else if (key == "write_quorum") {
            config.write_quorum = static_cast<std::size_t>(std::stoul(value));
        } else if (key == "read_quorum") {
            config.read_quorum = static_cast<std::size_t>(std::stoul(value));
        } else if (key == "node") {
            config.nodes.push_back(parse_endpoint(value));
        } else {
            throw std::runtime_error("unknown cluster config key: " + key);
        }
    }

    if (config.nodes.empty()) {
        throw std::runtime_error("cluster config must contain at least one node");
    }
    if (config.replication_factor == 0 || config.replication_factor > config.nodes.size()) {
        throw std::runtime_error("replication_factor must be between 1 and node count");
    }
    if (config.write_quorum == 0 || config.write_quorum > config.replication_factor) {
        throw std::runtime_error("write_quorum must be between 1 and replication_factor");
    }
    if (config.read_quorum == 0 || config.read_quorum > config.replication_factor) {
        throw std::runtime_error("read_quorum must be between 1 and replication_factor");
    }

    return config;
}

}  // namespace miniblobstore
