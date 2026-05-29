#include "miniblobstore/ClusterConfig.h"
#include "miniblobstore/DistributedClient.h"
#include "miniblobstore/TcpClient.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

int failures = 0;

void expect(bool condition, const std::string& message)
{
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

std::string executable_dir(const std::string& argv0)
{
    const auto slash = argv0.find_last_of('/');
    if (slash == std::string::npos) {
        return ".";
    }
    return argv0.substr(0, slash);
}

std::string temp_path(const std::string& label)
{
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    return "/tmp/miniblobstore-" + label + "-" + std::to_string(getpid()) + "-"
        + std::to_string(now);
}

class ChildProcess {
public:
    ChildProcess(std::string executable, int port, std::string data_file)
        : pid_(fork())
    {
        if (pid_ == 0) {
            const std::string port_text = std::to_string(port);
            execl(executable.c_str(), executable.c_str(), port_text.c_str(), data_file.c_str(), nullptr);
            _exit(127);
        }
    }

    ~ChildProcess()
    {
        stop();
    }

    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;

    void stop()
    {
        if (pid_ > 0) {
            kill(pid_, SIGTERM);
            int status = 0;
            waitpid(pid_, &status, 0);
            pid_ = -1;
        }
    }

private:
    pid_t pid_;
};

bool wait_for_node(int port)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline) {
        std::string response;
        if (miniblobstore::tcp_request("127.0.0.1", port, "GET __health__\n", response)) {
            return true;
        }
        usleep(50000);
    }
    return false;
}

void write_config(const std::string& path, const std::vector<int>& ports)
{
    std::ofstream config(path);
    config << "replication_factor=3\n";
    config << "write_quorum=2\n";
    config << "read_quorum=2\n";
    for (const int port : ports) {
        config << "node=127.0.0.1:" << port << '\n';
    }
}

void test_quorum_survives_one_failed_node(const std::string& build_dir)
{
    const int base_port = 41000 + static_cast<int>(
        std::chrono::steady_clock::now().time_since_epoch().count() % 10000);
    const std::vector<int> ports = {base_port, base_port + 1, base_port + 2};
    const std::string storage_node = build_dir + "/storage_node";
    const std::string config_path = temp_path("cluster.conf");
    const std::vector<std::string> data_files = {
        temp_path("node0.data"),
        temp_path("node1.data"),
        temp_path("node2.data")};

    std::remove(config_path.c_str());
    for (const std::string& path : data_files) {
        std::remove(path.c_str());
    }
    write_config(config_path, ports);

    std::vector<ChildProcess*> children;
    for (std::size_t index = 0; index < ports.size(); ++index) {
        children.push_back(new ChildProcess(storage_node, ports[index], data_files[index]));
    }

    for (const int port : ports) {
        expect(wait_for_node(port), "storage node should accept TCP connections");
    }

    miniblobstore::DistributedClient client(miniblobstore::load_cluster_config(config_path));
    expect(client.put("alpha", "one"), "initial quorum write should succeed");
    const auto first_read = client.get("alpha");
    expect(first_read.has_value() && first_read->value == "one", "initial quorum read should return written value");

    children[0]->stop();
    expect(client.put("beta", "two"), "write should succeed with one failed replica");
    const auto alpha = client.get("alpha");
    const auto beta = client.get("beta");
    expect(alpha.has_value() && alpha->value == "one", "read should still find pre-failure value");
    expect(beta.has_value() && beta->value == "two", "read should find value written during one-node failure");

    for (ChildProcess* child : children) {
        delete child;
    }
    std::remove(config_path.c_str());
    for (const std::string& path : data_files) {
        std::remove(path.c_str());
    }
}

}  // namespace

int main(int argc, char* argv[])
{
    const std::string build_dir = executable_dir(argc > 0 ? argv[0] : "./distributed_tests");
    test_quorum_survives_one_failed_node(build_dir);

    if (failures != 0) {
        std::cerr << failures << " distributed test assertion(s) failed\n";
        return EXIT_FAILURE;
    }

    std::cout << "All distributed tests passed\n";
    return EXIT_SUCCESS;
}
