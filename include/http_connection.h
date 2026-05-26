#pragma once

#include "buffer.h"
#include "http_parser.h"
#include "http_response.h"
#include <memory>
#include <string>

/**
 * HttpConnection — 单个 HTTP 连接的状态机
 *
 * 生命周期：
 *   READING → PROCESSING → WRITING → (Keep-Alive?) → READING | CLOSING
 *
 * 关键设计：
 *   1. 非阻塞 I/O：用 Buffer 缓存不完整的数据
 *   2. process() 在线程池中执行，只生成响应字符串（不写 fd）
 *   3. 写响应时如果一次写不完，等待 EPOLLOUT 继续写
 *   4. 支持 Connection: keep-alive（复用连接）
 */
class HttpConnection {
public:
    enum ConnState { READING, PROCESSING, WRITING, CLOSING };

    explicit HttpConnection(int fd, const std::string& root_dir);
    ~HttpConnection();

    HttpConnection(const HttpConnection&)            = delete;
    HttpConnection& operator=(const HttpConnection&) = delete;

    int       fd()       const { return fd_; }
    ConnState state()    const { return state_; }

    // 处理可读事件 → 读数据 → 解析 HTTP
    // 返回 true 表示解析完成，需要提交线程池处理
    bool handle_read();

    // 处理可写事件 → 发送响应
    // 返回 true 表示写操作完成
    bool handle_write();

    // 线程池回调：生成 HTTP 响应（只填 write_buf_，不写 fd）
    void process();

    bool want_write()   const { return state_ == WRITING; }
    bool should_close() const { return state_ == CLOSING; }
    bool keep_alive()   const { return keep_alive_; }

private:
    int        fd_;
    ConnState  state_ = READING;
    Buffer     read_buf_;
    Buffer     write_buf_;
    HttpParser parser_;
    HttpRequest  request_;
    HttpResponse response_;
    bool       keep_alive_ = false;
    std::string root_dir_;
};
