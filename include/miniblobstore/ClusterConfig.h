#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace miniblobstore {

struct NodeEndpoint {
    std::string host;
    int port;
};

struct ClusterConfig {
    std::size_t replication_factor = 3;
    std::size_t write_quorum = 2;
    std::size_t read_quorum = 2;
    std::vector<NodeEndpoint> nodes;
};

ClusterConfig load_cluster_config(const std::string& path);

}  // namespace miniblobstore
