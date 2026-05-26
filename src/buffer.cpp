#include "buffer.h"
#include <sys/socket.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>
#include <algorithm>

void Buffer::ensure_writable(size_t len) {
    if (writable_bytes() >= len) return;

    // 如果前半部分已经读完了，把数据前移（避免无限扩容）
    if (read_idx_ > 0 && writable_bytes() + read_idx_ >= len) {
        size_t readable = readable_bytes();
        std::memmove(buf_.data(), buf_.data() + read_idx_, readable);
        read_idx_  = 0;
        write_idx_ = readable;
    } else {
        // 必须扩容
        buf_.resize(write_idx_ + len);
    }
}

ssize_t Buffer::read_from_fd(int fd) {
    ssize_t total = 0;

    while (true) {
        // 保证至少 1KB 可写空间
        ensure_writable(1024);

        ssize_t n = ::recv(fd, write_begin(), writable_bytes(), 0);
        if (n > 0) {
            has_written(n);
            total += n;
        } else if (n == 0) {
            // 对端正常关闭连接（发了 FIN）
            break;
        } else {
            // n < 0
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                // 内核缓冲区已读完，没有更多数据
                break;
            }
            // EINTR 不应该发生（非阻塞 recv），但还是处理一下
            if (errno == EINTR) continue;
            // 真正的错误
            return -1;
        }
    }
    return total;
}

ssize_t Buffer::write_to_fd(int fd) {
    if (readable_bytes() == 0) return 0;

    ssize_t n = ::send(fd, read_begin(), readable_bytes(), MSG_NOSIGNAL);
    if (n > 0) {
        has_read(n);
    }
    // n == 0 对 send 来说不应该发生，但保守处理
    // n < 0: EAGAIN 表示发送缓冲区满，下次 EPOLLOUT 再写
    return n;
}

void Buffer::append(const char* data, size_t len) {
    ensure_writable(len);
    std::memcpy(write_begin(), data, len);
    has_written(len);
}

const char* Buffer::find_crlf() const {
    const char* start = read_begin();
    const char* end   = read_begin() + readable_bytes();

    for (const char* p = start; p + 1 < end; ++p) {
        if (p[0] == '\r' && p[1] == '\n') {
            return p;
        }
    }
    return nullptr;
}
