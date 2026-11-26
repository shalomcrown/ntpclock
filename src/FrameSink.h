#pragma once

#include <QImage>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

//================================================================================
// Writes frames to a file descriptor on its own thread, so a slow reader
// cannot hold up the clock. The sink keeps room for one frame being written.
// A frame that arrives while that one is still going out is dropped, because
// a late frame would show a stale time.
class FrameSink {
public:
//================================================================================
    // Does not own the descriptor. Ignores SIGPIPE for the whole process, so a
    // closed reader shows up as failed() instead of ending the program.
    explicit FrameSink(int fd);
//================================================================================
    ~FrameSink();

//================================================================================
    // Queues a frame. Returns false when the frame was dropped or the output
    // has failed. With wait set, blocks until the previous frame is written
    // instead of dropping, so a counted run delivers every frame.
    bool submit(const QImage& frame, bool wait = false);
//================================================================================
    // Blocks until everything queued is written, the output fails, or the
    // timeout passes. Returns true when the sink is idle and healthy.
    bool flush(int timeoutMs);
//================================================================================
    int written() const;
//================================================================================
    int dropped() const;
//================================================================================
    // True once a write failed, for example because the reader closed.
    bool failed() const;

private:
//================================================================================
    void run();
//================================================================================
    bool writeAll(const uchar* data, qsizetype size);

    int m_fd;
    std::mutex m_mutex;
    std::condition_variable m_changed;
    QImage m_pending;
    bool m_busy = false;
    std::atomic<bool> m_stop{false};
    std::atomic<bool> m_failed{false};
    std::atomic<int> m_written{0};
    std::atomic<int> m_dropped{0};
    std::thread m_thread;
};
