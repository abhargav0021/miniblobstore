#pragma once

#include "miniblobstore/ClusterConfig.h"

#include <optional>
#include <string>

namespace miniblobstore {

class DistributedClient {
public:
    struct ReadResult {
        std::string value;
        std::uint64_t timestamp;
    };

    explicit DistributedClient(ClusterConfig config);

    bool put(const std::string& key, const std::string& value);
    std::optional<ReadResult> get(const std::string& key);
    bool remove(const std::string& key);

private:
    ClusterConfig config_;
};

}  // namespace miniblobstore
