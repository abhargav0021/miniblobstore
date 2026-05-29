#include "miniblobstore/DistributedClient.h"

#include "miniblobstore/TcpClient.h"

#include <sstream>
#include <stdexcept>
#include <utility>

namespace miniblobstore {
namespace {

bool contains_space(const std::string& value)
{
    return value.find_first_of(" \t\r\n") != std::string::npos;
}

void validate_token(const std::string& value, const std::string& name)
{
    if (value.empty() || contains_space(value)) {
        throw std::runtime_error(name + " must be non-empty and contain no whitespace");
    }
}

bool is_ok_response(const std::string& response)
{
    return response == "OK" || response.rfind("OK ", 0) == 0;
}

}  // namespace

DistributedClient::DistributedClient(ClusterConfig config)
    : config_(std::move(config))
{
}

bool DistributedClient::put(const std::string& key, const std::string& value)
{
    validate_token(key, "key");
    validate_token(value, "value");

    std::size_t acknowledgements = 0;
    for (std::size_t index = 0; index < config_.replication_factor; ++index) {
        const NodeEndpoint& node = config_.nodes[index];
        std::string response;
        if (tcp_request(node.host, node.port, "PUT " + key + " " + value + "\n", response)
            && is_ok_response(response)) {
            ++acknowledgements;
        }
    }

    return acknowledgements >= config_.write_quorum;
}

std::optional<DistributedClient::ReadResult> DistributedClient::get(const std::string& key)
{
    validate_token(key, "key");

    std::size_t responses = 0;
    std::optional<ReadResult> newest;
    for (std::size_t index = 0; index < config_.replication_factor; ++index) {
        const NodeEndpoint& node = config_.nodes[index];
        std::string response;
        if (!tcp_request(node.host, node.port, "GET " + key + "\n", response)) {
            continue;
        }

        ++responses;
        if (response.rfind("VALUE ", 0) == 0) {
            std::istringstream stream(response);
            std::string marker;
            std::uint64_t timestamp = 0;
            std::string value;
            stream >> marker >> timestamp >> value;
            if (stream && (!newest.has_value() || timestamp > newest->timestamp)) {
                newest = ReadResult{value, timestamp};
            }
        }

        if (responses >= config_.read_quorum) {
            break;
        }
    }

    if (responses < config_.read_quorum) {
        return std::nullopt;
    }
    return newest;
}

bool DistributedClient::remove(const std::string& key)
{
    validate_token(key, "key");

    std::size_t acknowledgements = 0;
    for (std::size_t index = 0; index < config_.replication_factor; ++index) {
        const NodeEndpoint& node = config_.nodes[index];
        std::string response;
        if (tcp_request(node.host, node.port, "DEL " + key + "\n", response)
            && is_ok_response(response)) {
            ++acknowledgements;
        }
    }

    return acknowledgements >= config_.write_quorum;
}

}  // namespace miniblobstore
