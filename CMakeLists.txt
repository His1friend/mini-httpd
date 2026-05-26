cmake_minimum_required(VERSION 3.16)
project(mini-httpd VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -Wextra -O2 -g")

find_package(Threads REQUIRED)

set(SHARED_SOURCES
    src/http_parser.cpp
    src/http_response.cpp
)

# === v1: 单 Reactor + epoll + 线程池（baseline）===
add_executable(mini-httpd
    src/main.cpp
    src/server.cpp
    src/epoller.cpp
    src/thread_pool.cpp
    src/buffer.cpp
    src/timer.cpp
    src/http_connection.cpp
    ${SHARED_SOURCES}
)
target_include_directories(mini-httpd PRIVATE include)
target_link_libraries(mini-httpd PRIVATE Threads::Threads)

# === v3: 多 Reactor + io_uring + SO_REUSEPORT ===
add_executable(mini-httpd-v3
    src/main_v3.cpp
    src/uring_reactor.cpp
    src/process_fn.cpp
    ${SHARED_SOURCES}
)
target_include_directories(mini-httpd-v3 PRIVATE include)
target_link_libraries(mini-httpd-v3 PRIVATE Threads::Threads uring)
