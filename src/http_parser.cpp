#include "http_parser.h"
#include <cstring>
#include <algorithm>
#include <cctype>

// ---- 工具函数 ----

static std::string to_lower(const std::string& str) {
    std::string result = str;
    for (auto& c : result) c = static_cast<char>(std::tolower(c));
    return result;
}

static std::string trim(const std::string& str) {
    auto start = str.find_first_not_of(" \t");
    auto end   = str.find_last_not_of(" \t");
    return (start == std::string::npos) ? "" : str.substr(start, end - start + 1);
}

// 在 s 中找第一个 \r\n，返回 \r 的下标，未找到返回 npos
static size_t find_crlf(const std::string& s, size_t from = 0) {
    for (size_t i = from; i + 1 < s.size(); ++i) {
        if (s[i] == '\r' && s[i + 1] == '\n') return i;
    }
    return std::string::npos;
}

// 安全的路径拼接：防止目录穿越（../攻击）
static std::string sanitize_path(const std::string& path) {
    std::string result;
    result.reserve(path.size());

    for (size_t i = 0; i < path.size(); ++i) {
        if (path[i] == '/') {
            if (!result.empty() && result.back() == '/') continue;
            result += '/';
        } else if (path[i] == '.' && i + 1 < path.size() && path[i + 1] == '.') {
            if (i + 2 < path.size() && path[i + 2] == '/') {
                auto pos = result.rfind('/');
                if (pos != std::string::npos) result.resize(pos);
                i += 2;
                continue;
            }
        } else if (path[i] != '\0') {
            result += path[i];
        }
    }

    // URL 解码 %XX（简化处理：只做最常用的）
    // 完整实现需要用 libcurl 或手写状态机，这里跳过

    return result;
}

// ---- HttpParser ----

bool HttpParser::parse_request_line(const std::string& line, HttpRequest& req) {
    // "GET /index.html HTTP/1.1"
    // 按空格分成三部分
    size_t first  = line.find(' ');
    size_t second = line.rfind(' ');

    if (first == std::string::npos || first == second) {
        state_ = ERROR;
        return false;
    }

    req.method  = line.substr(0, first);
    req.path    = line.substr(first + 1, second - first - 1);
    req.version = line.substr(second + 1);

    // 只支持 GET/HEAD/POST
    if (req.method != "GET" && req.method != "HEAD" && req.method != "POST") {
        state_ = ERROR;
        return false;
    }

    // 路径安全检查
    req.path = sanitize_path(req.path);

    // 默认路径 → /index.html
    if (req.path == "/" || req.path.empty()) {
        req.path = "/index.html";
    }

    state_ = HEADERS;
    return true;
}

bool HttpParser::parse_header_line(const std::string& line, HttpRequest& req) {
    // 空行 → header 结束
    if (line.empty()) {
        // 检查 Content-Length
        auto it = req.headers.find("content-length");
        if (it != req.headers.end()) {
            remaining_body_ = std::stoul(it->second);
            if (remaining_body_ > 0) {
                state_ = BODY;
            } else {
                state_ = DONE;
            }
        } else {
            state_ = DONE;
        }
        return true;
    }

    // 解析 "Key: Value"
    auto colon = line.find(':');
    if (colon == std::string::npos) {
        // 非法行，跳过
        return true;
    }

    std::string key   = to_lower(trim(line.substr(0, colon)));
    std::string value = trim(line.substr(colon + 1));
    req.headers[key]  = value;

    return true;
}

bool HttpParser::parse(const char* data, size_t len, HttpRequest& request) {
    // 追加新数据到内部缓冲区
    buf_.append(data, len);

    while (true) {
        switch (state_) {
        case REQUEST_LINE: {
            size_t pos = find_crlf(buf_);
            if (pos == std::string::npos) return false;  // 行不完整，等更多数据

            std::string line = buf_.substr(0, pos);
            buf_.erase(0, pos + 2);  // 删除行 + \r\n

            if (!parse_request_line(line, request)) return false;
            break;
        }

        case HEADERS: {
            size_t pos = find_crlf(buf_);
            if (pos == std::string::npos) return false;

            std::string line = buf_.substr(0, pos);
            buf_.erase(0, pos + 2);

            // trim \r at end
            if (!line.empty() && line.back() == '\r') line.pop_back();

            parse_header_line(line, request);

            if (state_ == BODY || state_ == DONE) break;
            if (state_ == ERROR) return false;
            break;
        }

        case BODY: {
            // 等待足够多的 body 数据
            if (buf_.size() < remaining_body_) return false;

            request.body = buf_.substr(0, remaining_body_);
            buf_.erase(0, remaining_body_);
            remaining_body_ = 0;
            state_ = DONE;
            break;
        }

        case DONE:
            return true;

        case ERROR:
            return false;
        }
    }
}
