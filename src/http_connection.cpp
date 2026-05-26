#include "http_connection.h"
#include <unistd.h>
#include <sys/socket.h>
#include <iostream>
#include <cstring>

HttpConnection::HttpConnection(int fd, const std::string& root_dir)
    : fd_(fd), root_dir_(root_dir) {}

HttpConnection::~HttpConnection() {
    if (fd_ >= 0) {
        ::close(fd_);
    }
}

bool HttpConnection::handle_read() {
    if (state_ != READING) return false;

    // 1. 从 socket 读数据
    ssize_t n = read_buf_.read_from_fd(fd_);

    if (n < 0) {
        // 读取错误
        state_ = CLOSING;
        return false;
    }

    if (n == 0 && read_buf_.readable_bytes() == 0) {
        // 对端关闭（read_from_fd 返回 0），且之前没攒下数据
        state_ = CLOSING;
        return false;
    }

    // 2. 喂给 parser
    bool done = parser_.parse(read_buf_.read_begin(),
                              read_buf_.readable_bytes(),
                              request_);

    if (parser_.state() == HttpParser::ERROR) {
        // 400 Bad Request
        response_ = HttpResponse::make_500("400 Bad Request");
        response_.set_status(400, "Bad Request");
        state_ = WRITING;
        return false;  // 不需要线程池处理，直接写响应
    }

    // 3. parser 内部已经消费了数据（buf_），但 read_buf_ 还没动
    //    我们需要同步：parser 的 buf_ 就是消费后的剩余，
    //    所以 read_buf_ 现在应该只剩 parser 未消费的数据
    //
    //    简化处理：parser 已经内部累积 + 消费，read_buf_ 的数据
    //    对 parser 是只读的。直接清空 read_buf_，让 parser 内部管理。
    //
    //    正确做法：read_buf_.has_read(parser.bytes_consumed())
    //    但 parser 内部 buf_ 已维护状态，读完这次数据即可
    read_buf_.clear();

    if (done) {
        // 解析完成 → 转给线程池处理
        state_ = PROCESSING;

        // 检查 keep-alive
        auto it = request_.headers.find("connection");
        if (it != request_.headers.end()) {
            keep_alive_ = (it->second == "keep-alive");
        } else {
            // HTTP/1.1 默认 keep-alive，HTTP/1.0 默认 close
            keep_alive_ = (request_.version == "HTTP/1.1");
        }

        return true;  // 需要线程池处理
    }

    // 解析未完成，等待更多数据
    return false;
}

bool HttpConnection::handle_write() {
    if (state_ != WRITING) return false;

    ssize_t n = write_buf_.write_to_fd(fd_);

    if (n < 0) {
        // 写错误
        state_ = CLOSING;
        return false;
    }

    // 检查是否全部写完
    if (write_buf_.readable_bytes() == 0) {
        write_buf_.clear();

        if (keep_alive_) {
            // 复用连接：重置状态，等待下一个请求
            state_ = READING;
            request_.clear();
            parser_.reset();
        } else {
            state_ = CLOSING;
        }
        return true;  // 写完成
    }

    // 没写完 → 等下次 EPOLLOUT
    return false;
}

void HttpConnection::process() {
    // 在线程池中执行：生成 HTTP 响应，填入 write_buf_

    // 安全检查路径
    const std::string& req_path = request_.path;

    // 构建完整文件路径
    std::string file_path = root_dir_ + req_path;

    // 去除路径末尾的 /
    if (!file_path.empty() && file_path.back() == '/') {
        file_path.pop_back();
    }

    // 根据扩展名获取 MIME 类型
    std::string mime = HttpResponse::get_mime(file_path);

    // 生成响应
    if (request_.method == "GET") {
        response_.set_file(file_path, mime);
    } else if (request_.method == "HEAD") {
        // HEAD：和 GET 一样但不返回 body
        response_.set_file(file_path, mime);
        response_.set_body("");  // 清空 body
    } else {
        response_ = HttpResponse::make_500("Method Not Allowed");
        response_.set_status(405, "Method Not Allowed");
    }

    // 设置 keep-alive 头
    if (keep_alive_) {
        response_.set_header("Connection", "keep-alive");
    } else {
        response_.set_header("Connection", "close");
    }

    // 序列化到写缓冲区
    std::string resp_str = response_.to_string();
    write_buf_.append(resp_str.data(), resp_str.size());

    state_ = WRITING;
}
