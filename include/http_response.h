#pragma once

#include <string>
#include <unordered_map>

/**
 * HttpResponse — HTTP 响应构建器
 *
 * HTTP 响应格式：
 *   HTTP/1.1 200 OK\r\n
 *   Content-Type: text/html\r\n
 *   Content-Length: 1234\r\n
 *   \r\n
 *   <body>
 */
class HttpResponse {
public:
    void set_status(int code, const std::string& msg) { code_ = code; msg_ = msg; }
    void set_header(const std::string& key, const std::string& val) { headers_[key] = val; }
    void set_body(const std::string& body) { body_ = body; }
    void set_file(const std::string& path, const std::string& mime);

    // 生成完整 HTTP 响应字符串
    std::string to_string() const;

    // 常见状态码
    static HttpResponse make_ok(const std::string& body, const std::string& mime = "text/html");
    static HttpResponse make_404();
    static HttpResponse make_500(const std::string& msg = "Internal Server Error");

    // 根据文件扩展名返回 MIME 类型
    static std::string get_mime(const std::string& path);

private:
    int    code_ = 200;
    std::string msg_  = "OK";
    std::unordered_map<std::string, std::string> headers_;
    std::string body_;
};
