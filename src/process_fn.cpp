#include "uring_reactor.h"
#include <cstring>

// 非文件请求的处理器（POST 等，当前只返回 405）
void default_process(UringReactor::Conn& c, const std::string& /*root_dir*/) {
    const char* body = "<h1>405 Method Not Allowed</h1>";
    int body_len = strlen(body);
    c.send_len = snprintf(c.send_buf, sizeof(c.send_buf),
        "HTTP/1.1 405 Method Not Allowed\r\n"
        "Content-Type: text/html\r\n"
        "Content-Length: %d\r\n"
        "Connection: close\r\n\r\n%s",
        body_len, body);
    c.keep_alive = false;
    c.send_done = 0;
}
