#include "http_response.h"
#include <sys/stat.h>
#include <fstream>
#include <sstream>
#include <algorithm>

std::string HttpResponse::to_string() const {
    std::ostringstream oss;

    // 状态行
    oss << "HTTP/1.1 " << code_ << " " << msg_ << "\r\n";

    // 自动设置 Content-Length（如果没手动设）
    bool has_content_length = false;
    for (const auto& [k, v] : headers_) {
        oss << k << ": " << v << "\r\n";
        if (k == "content-length" || k == "Content-Length") {
            has_content_length = true;
        }
    }
    if (!has_content_length) {
        oss << "Content-Length: " << body_.size() << "\r\n";
    }

    // 头部结束
    oss << "\r\n";

    // body
    oss << body_;

    return oss.str();
}

HttpResponse HttpResponse::make_ok(const std::string& body, const std::string& mime) {
    HttpResponse resp;
    resp.set_status(200, "OK");
    resp.set_header("Content-Type", mime);
    resp.set_body(body);
    return resp;
}

HttpResponse HttpResponse::make_404() {
    const char* body = "<!DOCTYPE html>\n"
        "<html><head><meta charset=\"utf-8\">"
        "<title>404 Not Found</title></head>"
        "<body><h1>404 Not Found</h1></body></html>\n";
    HttpResponse resp;
    resp.set_status(404, "Not Found");
    resp.set_header("Content-Type", "text/html; charset=utf-8");
    resp.set_body(body);
    return resp;
}

HttpResponse HttpResponse::make_500(const std::string& msg) {
    std::string body = "<!DOCTYPE html>\n"
        "<html><head><meta charset=\"utf-8\">"
        "<title>500 Error</title></head>"
        "<body><h1>500 " + msg + "</h1></body></html>\n";
    HttpResponse resp;
    resp.set_status(500, "Internal Server Error");
    resp.set_header("Content-Type", "text/html; charset=utf-8");
    resp.set_body(body);
    return resp;
}

void HttpResponse::set_file(const std::string& path, const std::string& mime) {
    // 用 stat 检查文件
    struct stat st;
    if (stat(path.c_str(), &st) < 0 || !S_ISREG(st.st_mode)) {
        set_status(404, "Not Found");
        set_header("Content-Type", "text/html; charset=utf-8");
        set_body("<h1>404 Not Found</h1>");
        return;
    }

    // 限制文件大小（防止 OOM）
    constexpr size_t MAX_FILE = 10 * 1024 * 1024;  // 10MB
    if (static_cast<size_t>(st.st_size) > MAX_FILE) {
        set_status(413, "Payload Too Large");
        set_header("Content-Type", "text/html; charset=utf-8");
        set_body("<h1>413 File Too Large</h1>");
        return;
    }

    // 读取文件
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) {
        set_status(404, "Not Found");
        set_header("Content-Type", "text/html; charset=utf-8");
        set_body("<h1>404 Not Found</h1>");
        return;
    }

    std::string content(st.st_size, '\0');
    file.read(content.data(), st.st_size);
    file.close();

    set_status(200, "OK");
    set_header("Content-Type", mime);
    set_body(std::move(content));
}

// 参考 nginx mime.types
std::string HttpResponse::get_mime(const std::string& path) {
    // 找最后一个 .
    auto dot = path.rfind('.');
    if (dot == std::string::npos) return "application/octet-stream";

    std::string ext = path.substr(dot);
    // 转小写
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return std::tolower(c); });

    if (ext == ".html" || ext == ".htm") return "text/html; charset=utf-8";
    if (ext == ".css")   return "text/css";
    if (ext == ".js")    return "application/javascript";
    if (ext == ".json")  return "application/json";
    if (ext == ".png")   return "image/png";
    if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
    if (ext == ".gif")   return "image/gif";
    if (ext == ".svg")   return "image/svg+xml";
    if (ext == ".ico")   return "image/x-icon";
    if (ext == ".txt")   return "text/plain; charset=utf-8";
    if (ext == ".xml")   return "application/xml";
    if (ext == ".pdf")   return "application/pdf";
    if (ext == ".zip")   return "application/zip";
    if (ext == ".mp3")   return "audio/mpeg";
    if (ext == ".mp4")   return "video/mp4";
    if (ext == ".woff")  return "font/woff";
    if (ext == ".woff2") return "font/woff2";

    return "application/octet-stream";
}
