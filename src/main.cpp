#include "server.h"
#include <iostream>
#include <csignal>

static Server* g_server = nullptr;

static void signal_handler(int sig) {
    std::cout << "\n[mini-httpd] received signal " << sig << ", shutting down..." << std::endl;
    if (g_server) g_server->shutdown();
}

static void print_usage(const char* prog) {
    std::cout << "Usage: " << prog << " <port> <root_dir> [threads]\n"
              << "  port      - 监听端口 (如 8080)\n"
              << "  root_dir  - 静态文件目录 (如 ./www)\n"
              << "  threads   - 线程池大小 (默认 4)\n"
              << "\nExample: " << prog << " 8080 ./www 8\n";
}

int main(int argc, char* argv[]) {
    // stderr 无缓冲（调试用）
    setbuf(stderr, nullptr);

    if (argc < 3) {
        print_usage(argv[0]);
        return 1;
    }

    int port = std::stoi(argv[1]);
    std::string root = argv[2];
    int threads = (argc > 3) ? std::stoi(argv[3]) : 4;

    signal(SIGINT,  signal_handler);
    signal(SIGTERM, signal_handler);

    try {
        Server server("0.0.0.0", port, root, threads);
        g_server = &server;
        server.start();
    } catch (const std::exception& e) {
        std::cerr << "[mini-httpd] fatal: " << e.what() << std::endl;
        return 1;
    }

    return 0;
}
