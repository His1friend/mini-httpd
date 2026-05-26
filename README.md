# mini-httpd — 高并发 HTTP 静态文件服务器

从零实现的 C++20 高性能 HTTP/1.1 静态文件服务器，支持 **epoll** 和 **io_uring** 两种 I/O 后端，已通过 ApacheBench 压力测试验证。

---

## 目录

- [使用环境](#使用环境)
- [快速开始](#快速开始)
- [部署](#部署)
- [使用指南](#使用指南)
- [设计概念](#设计概念)
- [架构图](#架构图)
- [数据流图](#数据流图)
- [状态机](#状态机)
- [组件说明](#组件说明)
- [三个版本](#三个版本)
- [性能基准](#性能基准)
- [项目结构](#项目结构)

---

## 使用环境

| 项目 | 要求 |
|------|------|
| 操作系统 | Linux 5.1+ (需要 epoll / io_uring) |
| 编译器 | g++ 13+ 或 clang 16+ (需要 C++20) |
| 构建工具 | CMake 3.16+ |
| 运行时库 | pthread, liburing-dev (v2.0+, v3 版本需要) |

```bash
# 安装依赖 (Debian/Ubuntu)
sudo apt install build-essential cmake liburing-dev
```

---

## 快速开始

```bash
git clone <repo-url>
cd mini-httpd
mkdir build && cd build
cmake .. && make -j$(nproc)

# 启动服务器 (监听 8080，根目录 ./www，4 线程)
./mini-httpd 8080 ../www 4

# 测试
curl http://localhost:8080/
```

---

## 部署

### 本地开发

```bash
cd mini-httpd/build
cmake -DCMAKE_BUILD_TYPE=Release ..
make -j$(nproc)
./mini-httpd 8080 /var/www/html 4
```

### 构建选项

| 目标 | 说明 |
|------|------|
| `mini-httpd` | v1: epoll + 线程池 |
| `mini-httpd-v3` | v3: io_uring + 多 Reactor |

```bash
# 构建所有版本
make -j$(nproc)

# 只构建 v3
make mini-httpd-v3
```

### Systemd 服务 (可选)

```ini
# /etc/systemd/system/mini-httpd.service
[Unit]
Description=mini-httpd static file server
After=network.target

[Service]
Type=simple
ExecStart=/opt/mini-httpd/build/mini-httpd 8080 /var/www 4
Restart=on-failure
User=www-data

[Install]
WantedBy=multi-user.target
```

---

## 使用指南

### 命令行

```
mini-httpd <端口> <根目录> [线程数]

  端口      - 监听端口 (1~65535)
  根目录    - 静态文件根目录 (绝对路径或相对路径)
  线程数    - 线程池大小 / Reactor 数量 (默认 4)
```

### 支持的 HTTP 方法

| 方法 | 说明 |
|------|------|
| GET | 返回文件内容 |
| HEAD | 只返回响应头 (不含 body) |
| POST | 返回 405 Method Not Allowed |

### 支持的 HTTP 头

| 请求头 | 说明 |
|--------|------|
| Connection | keep-alive / close |
| Host | 主机名 |
| Content-Length | body 长度 |

### 压力测试

```bash
# 安装 ApacheBench
sudo apt install apache2-utils

# 基础测试
ab -n 10000 -c 100 http://localhost:8080/

# 高并发测试
ab -n 50000 -c 500 http://localhost:8080/

# 带 keep-alive
ab -n 10000 -c 100 -k http://localhost:8080/
```

### 日志

服务器输出到 stdout/stderr。可以通过重定向保存：

```bash
./mini-httpd 8080 ./www 4 > server.log 2>&1
```

---

## 设计概念

### Reactor 模式 (v1)

```
         ┌──────────────┐
 事件源  │   epoll fd   │
 ──────→│              │
         │  ┌────────┐  │
         │  │listen │  │──accept──→ 新连接
         │  │ client1│  │──read────→ 读数据
         │  │ client2│  │──write───→ 写数据
         │  │  ...   │  │
         │  └────────┘  │
         └──────┬───────┘
                │ 提交耗时任务
         ┌──────▼───────┐
         │  ThreadPool  │
         │  worker[0..N]│──process()──→ 生成 HTTP 响应
         └──────────────┘
```

### io_uring 模型 (v3)

```
         ┌──────────────────┐
         │   io_uring       │
         │  ┌────┬────┐     │
         │  │ SQ │ CQ │     │  批量提交: 一次 submit 提交 N 个 SQE
         │  │    │    │     │  批量收割: 一次 wait 收割 N 个 CQE
         │  └────┴────┘     │
         └──────────────────┘
         提交 SQE: accept/recv/send/openat/read
         收割 CQE: 处理完成的 I/O 操作
```

### epoll vs io_uring

| 特性 | epoll | io_uring |
|------|-------|----------|
| 模型 | 就绪通知 | 完成通知 |
| 操作次数 | 每次 I/O 一次 syscall | 批量 N 次 I/O 一次 syscall |
| 文件 I/O | 不支持 (需线程池) | 原生支持 |
| 内存拷贝 | 用户态 ↔ 内核态 | 可零拷贝 (registered buffers) |
| 学习曲线 | 低 | 中高 |

### ET 边缘触发 vs LT 水平触发

```
LT (水平触发):               ET (边缘触发):
  buffer 有数据 → 通知        buffer 空→有数据 → 通知一次
  只要还有数据 → 继续通知     必须一次读完, 否则数据丢失
  简单但可能重复通知           高效但要求循环读到 EAGAIN
```

---

## 架构图

```
┌────────────────────────────────────────────────────────┐
│                    mini-httpd                           │
│                                                         │
│  ┌──────────────────────────────────────────────────┐  │
│  │              Server (主事件循环)                   │  │
│  │                                                   │  │
│  │  while(running) {                                 │  │
│  │    epoll_wait(events)      ← 等待 I/O 事件        │  │
│  │    for each event:                                │  │
│  │      listen_fd? → accept                           │  │
│  │      readable?  → recv → parse → process           │  │
│  │      writable?   → send                            │  │
│  │    timer.tick()             ← 处理超时连接         │  │
│  │  }                                                │  │
│  └──────────────────────────────────────────────────┘  │
│        │              │              │                  │
│        ▼              ▼              ▼                  │
│  ┌──────────┐  ┌───────────┐  ┌──────────────┐        │
│  │ Epoller  │  │ TimerHeap │  │  ThreadPool  │        │
│  │ epoll RAII│ │ 最小堆     │  │  condition_  │        │
│  │ add/mod  │  │ 惰性删除   │  │  variable    │        │
│  │ del/wait │  │ 版本号机制  │  │  submit()    │        │
│  └──────────┘  └───────────┘  └──────────────┘        │
│        │                             │                  │
│        ▼                             ▼                  │
│  ┌──────────────────────────────────────────┐          │
│  │           HttpConnection                  │          │
│  │  ┌──────────┐  ┌──────────┐  ┌────────┐ │          │
│  │  │ Buffer   │  │HttpParser│  │HttpResp│ │          │
│  │  │ read_buf │  │ 状态机    │  │ 构建器  │ │          │
│  │  │ write_buf│  │ REQ_LINE │  │ 200/404 │ │          │
│  │  └──────────┘  │ HEADERS  │  │ sendfile│ │          │
│  │                 │ BODY     │  └────────┘ │          │
│  │                 │ DONE     │              │          │
│  │                 └──────────┘              │          │
│  └──────────────────────────────────────────┘          │
└────────────────────────────────────────────────────────┘
```

---

## 数据流图

### 一次 HTTP 请求的完整生命周期

```
客户端                  服务端                      文件系统
  │                       │                           │
  │  TCP SYN              │                           │
  │──────────────────────→│                           │
  │  TCP SYN-ACK          │                           │
  │←──────────────────────│                           │
  │  TCP ACK              │                           │
  │──────────────────────→│                           │
  │                       │                           │
  │  GET /index.html      │                           │
  │  Host: localhost      │                           │
  │  [CRLF][CRLF]         │                           │
  │──────────────────────→│                           │
  │                       │ epoll_wait → EPOLLIN      │
  │                       │ recv() → read_buf         │
  │                       │ parser.parse()            │
  │                       │   REQUEST_LINE → /index   │
  │                       │   HEADERS → DONE          │
  │                       │                           │
  │                       │ pool.submit(process)      │
  │                       │   │                       │
  │                       │   │  stat(/index.html)    │
  │                       │   │←──────────────────────│
  │                       │   │  file size, mime      │
  │                       │   │──────────────────────→│
  │                       │   │                       │
  │                       │   │  open() + read()      │
  │                       │   │←──────────────────────│
  │                       │   │  file content         │
  │                       │   │──────────────────────→│
  │                       │   │                       │
  │                       │   │  build response       │
  │                       │   │  "HTTP/1.1 200 OK..." │
  │                       │                           │
  │                       │ notify_ready → EPOLLOUT   │
  │                       │ send() → socket           │
  │  HTTP/1.1 200 OK      │                           │
  │  Content-Length: 1013 │                           │
  │  [file content]       │                           │
  │←──────────────────────│                           │
  │                       │                           │
  │  [keep-alive]         │                           │
  │  或 TCP FIN           │                           │
  │←─────────────────────→│                           │
```

### v3 io_uring 异步文件路径

```
客户端          Reactor (io_uring)              文件系统
  │               │                                 │
  │  GET /        │                                 │
  │──────────────→│                                 │
  │               │ RECV CQE → parse()              │
  │               │ stat(path)                      │
  │               │                                 │
  │               │ submit OPENAT ─────────────────→│
  │               │ (不阻塞, 继续处理其他连接)         │
  │               │                                 │
  │               │ OPENAT CQE → fd=5              │
  │               │ submit READ(fd=5) ────────────→│
  │               │                                 │
  │               │ READ CQE → file_buf            │
  │               │ build response                  │
  │               │ submit SEND ───────────────────→│
  │               │                                 │
  │  200 OK       │ SEND CQE → 完成                 │
  │←──────────────│                                 │
```

---

## 状态机

### 连接状态机 (HttpConnection)

```
                    ┌──────────┐
        accept ────→│ READING  │
                    └────┬─────┘
                         │ handle_read()
                    ┌────▼─────┐
                    │PROCESSING│←── 解析完成
                    └────┬─────┘
                         │ process() [线程池]
                    ┌────▼─────┐
                    │ WRITING  │
                    └────┬─────┘
                         │ handle_write()
              ┌──────────┴──────────┐
              │ 发送完毕              │ 未发完
         ┌────▼─────┐          ┌────▼─────┐
         │ READING  │          │  等待     │
         │(keep-alive)         │ EPOLLOUT │
         └──────────┘          └──────────┘
              │ 对端关闭
         ┌────▼─────┐
         │ CLOSING  │
         └──────────┘
```

### HTTP 解析状态机 (HttpParser)

```
                  ┌──────────────┐
    输入数据 ────→│ REQUEST_LINE │
                  └──────┬───────┘
                         │ 解析 "GET / HTTP/1.1"
                    ┌────▼───────┐
                    │   HEADERS  │
                    └────┬───────┘
                         │ 逐行解析, 遇到空行
              ┌──────────┴──────────┐
              │ Content-Length > 0  │ Content-Length = 0
         ┌────▼─────┐          ┌────▼─────┐
         │   BODY   │          │   DONE   │
         └────┬─────┘          └──────────┘
              │ 读完 body
         ┌────▼─────┐
         │   DONE   │──→ 返回 true, 调用方处理请求
         └──────────┘

    任何阶段出错 → ERROR → 返回 400
```

### 消息粘包/拆包处理

```
情况 A: 完整请求 (一次 recv 刚好收到完整数据)
  ┌─────────────────────────────────────┐
  │ GET / HTTP/1.1\r\nHost: x\r\n\r\n  │
  └─────────────────────────────────────┘
  → REQUEST_LINE → HEADERS → DONE ✓

情况 B: 拆包 (一次 recv 只收到部分数据)
  第1次 recv:
  ┌────────────────────┐
  │ GET / HTTP/1.1\r\nHo│
  └────────────────────┘
  → REQUEST_LINE OK → HEADERS: 行不完整 → 等待更多数据

  第2次 recv:
  ┌──────────────────┐
  │st: x\r\n\r\n      │
  └──────────────────┘
  → 追加到内部 buf_ → HEADERS 完整 → DONE ✓

情况 C: 粘包 (一次 recv 收到多个请求)
  ┌──────────────────────────────────────────────────┐
  │ GET / HTTP/1.1\r\n...\r\n\r\nGET /a HTTP/1.1\r\n │
  └──────────────────────────────────────────────────┘
  → 解析第1个请求 → DONE → buf_ 剩余数据
  → keep-alive → handler_reset → 解析第2个请求
```

---

## 组件说明

### Epoller — epoll RAII 封装

```
Epoller(max_events=1024)
  ├── epoll_create1(0)        创建 epoll 实例
  ├── add_fd(fd, events, oneshot)  添加监听
  ├── mod_fd(fd, events, oneshot)  修改监听事件
  ├── remove_fd(fd)           移除监听
  ├── wait(timeout_ms)        等待事件 → 返回就绪数量
  ├── get_fd(i)               获取第 i 个就绪 fd
  ├── is_readable(i)          可读?
  ├── is_writable(i)          可写?
  ├── is_error(i)             错误?
  └── is_eof(i)               对端关闭? (EPOLLRDHUP)
```

### Buffer — 应用层读写缓冲区

```
Buffer
  ├── buf_: vector<char>     数据存储
  ├── read_idx_: 读指针
  ├── write_idx_: 写指针
  │
  ├── read_from_fd(fd)       循环 recv() 直到 EAGAIN
  ├── write_to_fd(fd)        非阻塞 send()
  ├── ensure_writable(n)     扩容或前移
  ├── find_crlf()            查找 \r\n (HTTP 解析用)
  └── append(data, len)      追加数据
```

### ThreadPool — 固定大小线程池

```
ThreadPool(N)
  ├── workers_: vector<thread>
  ├── tasks_: queue<function>
  ├── mutex_ + cv_
  │
  ├── submit(f, args...)     提交任务 → future<T>
  └── ~ThreadPool()          设置 stop_ → 唤醒 → join
```

### TimerHeap — 最小堆定时器

```
TimerHeap
  ├── heap_: priority_queue  最小堆 (按过期时间)
  ├── version_map_: fd→版本号
  ├── callbacks_: fd→回调函数
  │
  ├── add_timer(fd, ms, cb)  添加定时器 (版本号+1)
  ├── refresh(fd, ms)        刷新定时器 (版本号+1, 惰性删除旧节点)
  ├── remove_timer(fd)       移除定时器 (删版本号)
  ├── tick()                 处理到期定时器 (跳过版本不匹配的)
  └── next_timeout_ms()      下次超时毫秒数 (供 epoll_wait)
```

### HttpParser — HTTP 请求解析器

```
HttpParser
  ├── buf_: 累积未解析数据
  ├── state_: REQUEST_LINE → HEADERS → BODY → DONE
  ├── remaining_body_: Content-Length 剩余字节
  │
  └── parse(data, len, request) → bool
       ├── 追加数据到 buf_
       ├── REQUEST_LINE: 找 \r\n → parse_request_line()
       ├── HEADERS: 逐行找 \r\n → parse_header_line()
       ├── BODY: 等剩余字节
       └── DONE: 返回 true
```

### HttpResponse — HTTP 响应构建器

```
HttpResponse
  ├── set_status(code, msg)
  ├── set_header(key, val)
  ├── set_body(str)          设置响应体
  ├── set_file(path, mime)   读取文件 (stat + ifstream)
  ├── to_string()            序列化 "HTTP/1.1 200 OK\r\n..."
  │
  ├── make_ok(body, mime)    200 响应
  ├── make_404()             404 响应
  └── make_500(msg)          500 响应
```

---

## 三个版本

| 版本 | 二进制 | I/O 后端 | 并发模型 | 文件传输 | 适用场景 |
|------|--------|----------|----------|----------|----------|
| v1 | `mini-httpd` | epoll | 单 Reactor + 线程池 | read→write | 通用，小文件最优 |
| v2 | `mini-httpd-v2` | epoll | 多 Reactor + SO_REUSEPORT | sendfile | 大文件 (4KB+) |
| v3 | `mini-httpd-v3` | io_uring | 多 Reactor + SO_REUSEPORT | 异步 OPENAT→READ→SEND | 混合 I/O 高并发 |

### v1 架构 (baseline)

```
MainThread: epoll_wait → accept → read → submit(pool) → write
WorkerPool: process(parse → file read → build response)
```

### v2 架构 (multi-reactor)

```
Thread0: epoll_wait(自己的listen_fd) → accept → read → process → sendfile
Thread1: epoll_wait(自己的listen_fd) → ...
Thread2: epoll_wait(自己的listen_fd) → ...
Thread3: epoll_wait(自己的listen_fd) → ...
         ↑ SO_REUSEPORT: 内核分发连接到各线程
```

### v3 架构 (io_uring)

```
Thread0: uring_wait_cqe → accept → recv → openat → read → send
Thread1: uring_wait_cqe → ...
Thread2: uring_wait_cqe → ...
Thread3: uring_wait_cqe → ...
         批量 submit: 一次 syscall 提交 N 个 SQE
         批量收割: 一次 wait 收割 N 个 CQE
```

---

## 性能基准

测试环境: Linux 7.0, g++ 15.2, 4 线程
测试文件: index.html (1013 字节)
工具: ApacheBench

| 并发 | v1 QPS | v2 QPS | v3 QPS | 失败 |
|------|--------|--------|--------|------|
| 10 | 20,283 | 20,207 | 20,050 | 0 |
| 100 | 20,771 | 20,462 | 19,630 | 0 |
| 500 | 19,005 | 18,841 | 17,804 | 0 |

```
v1 (c=100) 延迟分布:
  50%  5ms    90%  5ms    99%  5ms    100%  5ms
```

### 分析

对于 1KB 小文件，v1 单 Reactor + 线程池是最优解：
- 文件在 page cache 中，读文件是内存速度
- io_uring 异步链路的额外 SQE/CQE 往返开销 > 收益
- 线程池将文件 I/O 卸载到 worker，主 Reactor 保持轻量

io_uring 在以下场景有优势：
- 大文件 (64KB+): 异步文件读取避免阻塞 Reactor
- 超高并发 (1000+): 批量 SQE 合并 N 次 syscall
- 混合 I/O: 同时处理网络 + 文件 I/O

---

## 项目结构

```
mini-httpd/
├── CMakeLists.txt              # 构建配置
├── README.md
├── include/
│   ├── buffer.h                # 应用层读写缓冲区
│   ├── epoller.h               # epoll RAII 封装
│   ├── http_connection.h       # 单连接状态机
│   ├── http_parser.h           # HTTP/1.1 解析器
│   ├── http_response.h         # HTTP 响应构建器
│   ├── server.h                # v1 服务器
│   ├── thread_pool.h           # 固定大小线程池
│   ├── timer.h                 # 最小堆定时器
│   └── uring_reactor.h         # v3 io_uring Reactor
├── src/
│   ├── main.cpp                # v1 入口
│   ├── main_v3.cpp             # v3 入口
│   ├── server.cpp              # v1 实现
│   ├── epoller.cpp             # epoll 实现
│   ├── thread_pool.cpp         # 线程池实现
│   ├── buffer.cpp              # 缓冲区实现
│   ├── timer.cpp               # 定时器实现
│   ├── http_parser.cpp         # HTTP 解析实现
│   ├── http_response.cpp       # 响应构建实现
│   ├── http_connection.cpp     # 连接状态机实现
│   ├── uring_reactor.cpp       # io_uring Reactor 实现
│   └── process_fn.cpp          # 请求处理函数
└── www/
    └── index.html              # 测试页面
```
