#pragma once

#include <vector>
#include <string>
#include <cstring>
#include <cassert>

/**
 * Buffer — 应用层读写缓冲区
 *
 * 为什么需要 Buffer？
 *   TCP 是字节流，一次 read 可能收到半条消息，
 *   也可能收到多条消息粘在一起。需要缓冲区来：
 *   1. 攒够完整的 HTTP 请求再解析
 *   2. 写不完时暂存待发数据（非阻塞 write）
 *
 * 实现选择：
 *   这里用双缓冲（read_buf + write_buf），简单直观
 *   进阶：用环形缓冲区（ring buffer）减少内存搬运
 */
class Buffer {
public:
    static constexpr size_t INITIAL_SIZE = 4096;

    Buffer() { buf_.resize(INITIAL_SIZE); }

    // 可写空间的起始指针
    char* write_begin() { return buf_.data() + write_idx_; }
    // 可写空间大小
    size_t writable_bytes() const { return buf_.size() - write_idx_; }

    // 可读数据的起始指针
    const char* read_begin() const { return buf_.data() + read_idx_; }
    // 可读数据大小
    size_t readable_bytes() const { return write_idx_ - read_idx_; }

    // 已写入 n 字节（read() 后调用）
    void has_written(size_t n) {
        write_idx_ += n;
        assert(write_idx_ <= buf_.size());
    }

    // 已读取 n 字节（处理完数据后调用）
    void has_read(size_t n) {
        read_idx_ += n;
        if (read_idx_ == write_idx_) {
            // 读写指针相遇，重置到开头
            read_idx_ = write_idx_ = 0;
        }
    }

    // 确保有 len 字节可写空间（不够则扩容）
    void ensure_writable(size_t len);

    // 追加数据（从 fd 读到 buffer 里）
    // 返回读取字节数，0 表示对端关闭，-1 表示错误
    ssize_t read_from_fd(int fd);

    // 写入数据到 fd（从 buffer 写到 socket）
    // 返回写入字节数
    ssize_t write_to_fd(int fd);

    // 追加字符串到写缓冲区
    void append(const char* data, size_t len);
    void append(const std::string& str) { append(str.data(), str.size()); }

    // 查找换行（解析 HTTP 头时常用）
    const char* find_crlf() const;

    // 查看可读数据
    std::string peek(size_t len) const {
        return std::string(read_begin(), std::min(len, readable_bytes()));
    }
    std::string peek_all() const { return peek(readable_bytes()); }

    void clear() { read_idx_ = write_idx_ = 0; }

private:
    std::vector<char> buf_;
    size_t read_idx_  = 0;  // 读指针位置
    size_t write_idx_ = 0;  // 写指针位置
};
