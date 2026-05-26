# mini-httpd — 高并发 HTTP 静态文件服务器

从零实现的 C++20 高并发 HTTP 服务器，包含 epoll 和 io_uring 两种 I/O 后端。

## 架构

```
┌─────────────────────────────────────────┐
│  Reactor (epoll / io_uring)              │
│    accept → read → parse → process → send│
│                                          │
│  TimerHeap (连接超时惰性删除)              │
│  ThreadPool / inline processing          │
└─────────────────────────────────────────┘
```

## 三个版本

| 版本 | 二进制 | I/O | 并发 | QPS (1KB,c=100) |
|------|--------|-----|------|------------------|
| v1 | mini-httpd | epoll | 单Reactor+线程池 | 20,771 |
| v2 | mini-httpd-v2 | epoll | 多Reactor+sendfile | 20,462 |
| v3 | mini-httpd-v3 | io_uring | 多Reactor+SO_REUSEPORT | 19,630 |

## 技术栈

- epoll ET + EPOLLONESHOT
- io_uring (IORING_OP_ACCEPT/RECV/SEND/OPENAT/READ)
- 非阻塞 I/O + 应用层 Buffer
- 线程池 (condition_variable)
- HTTP/1.1 状态机解析器
- 最小堆定时器 (惰性删除 + 版本号)
- 零拷贝 sendfile()
- 路径安全过滤 (防目录穿越)

## 构建

```bash
mkdir build && cd build
cmake .. && make -j$(nproc)
```

## 运行

```bash
./build/mini-httpd 8080 ./www 4      # v1
./build/mini-httpd-v3 8080 ./www 4   # v3 (io_uring)
```

## 压测

```bash
ab -n 10000 -c 100 http://localhost:8080/
```
