#pragma once

#include <string>

namespace miniblobstore {

bool tcp_request(const std::string& host, int port, const std::string& request, std::string& response);

}  // namespace miniblobstore
