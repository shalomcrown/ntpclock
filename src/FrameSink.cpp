#include "FrameSink.h"

#include <algorithm>
#include <chrono>

#if defined(Q_OS_UNIX)
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#endif

namespace {
// A write of this many bytes or fewer to a pipe is atomic and does not block
// once poll() says there is room, so the sink can check for a stop request
// between chunks without changing the descriptor's blocking mode.
constexpr size_t kChunk = 4096;
}  // namespace

//================================================================================
FrameSink::FrameSink(int fd) : m_fd(fd) {
#if defined(Q_OS_UNIX)
    std::signal(SIGPIPE, SIG_IGN);
#if defined(F_SETPIPE_SZ)
    // A bigger pipe buffer absorbs a reader that stalls for a moment.
    // It is a hint, so a refusal is ignored.
    ::fcntl(m_fd, F_SETPIPE_SZ, 1 << 20);
#endif
    m_thread = std::thread([this] { run(); });
#else
    m_failed = true;
#endif
}

//================================================================================
FrameSink::~FrameSink() {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = true;
    }
    m_changed.notify_all();
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

//================================================================================
bool FrameSink::submit(const QImage& frame, bool wait) {
    std::unique_lock<std::mutex> lock(m_mutex);
    if (wait) {
        m_changed.wait(lock, [this] { return (m_busy == false && m_pending.isNull()) || m_failed || m_stop; });
    }
    if (m_failed || m_stop) {
        return false;
    }
    if (m_busy || m_pending.isNull() == false) {
        ++m_dropped;
        return false;
    }
    m_pending = frame;
    lock.unlock();
    m_changed.notify_all();
    return true;
}

//================================================================================
bool FrameSink::flush(int timeoutMs) {
    std::unique_lock<std::mutex> lock(m_mutex);
    m_changed.wait_for(lock, std::chrono::milliseconds(std::max(0, timeoutMs)),
                       [this] { return (m_busy == false && m_pending.isNull()) || m_failed; });
    return m_failed == false && m_busy == false && m_pending.isNull();
}

//================================================================================
int FrameSink::written() const {
    return m_written;
}

//================================================================================
int FrameSink::dropped() const {
    return m_dropped;
}

//================================================================================
bool FrameSink::failed() const {
    return m_failed;
}

//================================================================================
void FrameSink::run() {
    for (;;) {
        QImage frame;
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            m_changed.wait(lock, [this] { return m_pending.isNull() == false || m_stop; });
            if (m_stop) {
                return;
            }
            frame = std::move(m_pending);
            m_pending = QImage();
            m_busy = true;
        }
        bool ok = true;
        for (int row = 0; row < frame.height() && ok; ++row) {
            ok = writeAll(frame.constScanLine(row), static_cast<qsizetype>(frame.width()) * 4);
        }
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_busy = false;
            if (ok) {
                ++m_written;
            } else if (m_stop == false) {
                m_failed = true;
            }
        }
        m_changed.notify_all();
        if (ok == false) {
            return;
        }
    }
}

//================================================================================
bool FrameSink::writeAll(const uchar* data, qsizetype size) {
#if defined(Q_OS_UNIX)
    while (size > 0) {
        if (m_stop) {
            return false;
        }
        pollfd waiting{};
        waiting.fd = m_fd;
        waiting.events = POLLOUT;
        const int ready = ::poll(&waiting, 1, 100);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (ready == 0) {
            continue;
        }
        if ((waiting.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
            return false;
        }
        const ssize_t count = ::write(m_fd, data, std::min<size_t>(static_cast<size_t>(size), kChunk));
        if (count < 0) {
            if (errno == EINTR || errno == EAGAIN) {
                continue;
            }
            return false;
        }
        data += count;
        size -= count;
    }
    return true;
#else
    Q_UNUSED(data);
    Q_UNUSED(size);
    return false;
#endif
}
