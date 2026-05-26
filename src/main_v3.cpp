#include "uring_reactor.h"
#include <iostream>
#include <csignal>
#include <vector>
#include <memory>

// 引用 process_fn.cpp 中的 handler
void default_process(UringReactor::Conn& c, const std::string& root_dir);

static std::vector<std::unique_ptr<UringReactor>> g_reactors;
static std::atomic<bool> g_running{true};

static void signal_handler(int sig) {
    std::cout << "\n[uring-v3] signal " << sig << ", shutting down..." << std::endl;
    g_running = false;
    for (auto& r : g_reactors) {
        r->stop();
    }
}

static void print_usage(const char* prog) {
    std::cout << "Usage: " << prog << " <port> <root_dir> [reactors]\n"
              << "  port      - 监听端口 (如 8080)\n"
              << "  root_dir  - 静态文件目录\n"
              << "  reactors  - Reactor 线程数，默认 4\n"
              << "\n特性: io_uring 批量 I/O + SO_REUSEPORT + sendfile\n";
}

int main(int argc, char* argv[]) {
    setbuf(stderr, nullptr);

    if (argc < 3) {
        print_usage(argv[0]);
        return 1;
    }

    int port = std::stoi(argv[1]);
    std::string root = argv[2];
    int num_reactors = (argc > 3) ? std::stoi(argv[3]) : 4;

    signal(SIGINT,  signal_handler);
    signal(SIGTERM, signal_handler);

    std::vector<std::thread> threads;

    try {
        for (int i = 0; i < num_reactors; ++i) {
            auto reactor = std::make_unique<UringReactor>(
                "0.0.0.0", port, root, default_process, i);
            g_reactors.push_back(std::move(reactor));
        }

        std::cout << "[uring-v3] " << num_reactors << " io_uring reactors"
                  << " on 0.0.0.0:" << port
                  << " root=" << root << std::endl;

        // 每个 Reactor 在独立线程运行
        for (int i = 0; i < num_reactors; ++i) {
            threads.emplace_back([i] {
                g_reactors[i]->run();
            });
        }

        for (auto& t : threads) {
            if (t.joinable()) t.join();
        }

    } catch (const std::exception& e) {
        std::cerr << "[uring-v3] fatal: " << e.what() << std::endl;
        return 1;
    }

    std::cout << "[uring-v3] all reactors exited" << std::endl;
    return 0;
}
