#pragma once

#include <string>
#include <string_view>
#include <unordered_map>

/**
 * HttpRequest — HTTP 请求解析结果
 *
 * HTTP 请求格式：
 *   GET /index.html HTTP/1.1\r\n
 *   Host: example.com\r\n
 *   \r\n
 */
struct HttpRequest {
    std::string method;       // GET / POST
    std::string path;         // /index.html （需要做路径安全检查！）
    std::string version;      // HTTP/1.1
    std::unordered_map<std::string, std::string> headers;
    std::string body;

    void clear() {
        method.clear();
        path.clear();
        version.clear();
        headers.clear();
        body.clear();
    }
};

/**
 * HttpParser — 简单的 HTTP 请求解析器（状态机）
 *
 * 解析状态：
 *   REQUEST_LINE → HEADERS → BODY → DONE
 *
 * 为什么不直接用第三方库（如 http-parser）？
 *   学习目的：理解 HTTP 协议粘包/拆包的处理方式
 *   生产环境：建议用 llhttp / http_parser（HTTP/1.1 有太多边缘情况）
 */
class HttpParser {
public:
    enum State {
        REQUEST_LINE,
        HEADERS,
        BODY,
        DONE,
        ERROR
    };

    // 喂入数据，返回是否解析完成（DONE）
    // 内部维持累计缓冲区，处理粘包/拆包
    bool parse(const char* data, size_t len, HttpRequest& request);

    State state() const { return state_; }
    void  reset() { state_ = REQUEST_LINE; remaining_body_ = 0; buf_.clear(); }

private:
    bool parse_request_line(const std::string& line, HttpRequest& req);
    bool parse_header_line(const std::string& line, HttpRequest& req);

    std::string buf_;                // 累积未解析的数据
    State  state_           = REQUEST_LINE;
    size_t remaining_body_  = 0;     // Content-Length 剩余字节数
};
