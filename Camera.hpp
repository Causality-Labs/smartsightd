#pragma once
#include <cstdint>
#include <string>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>


namespace smartsight
{


class Camera
{
public:

    struct buffer {
        void   *start;
        size_t  length;
    };

    explicit Camera(std::string dev_path = "/dev/video3");
    ~Camera();

    int init();
    int startCapture();
    int stopCapture();

    bool getLatestFrame(std::vector<uint8_t> &out, uint64_t &frame_id);
    bool waitForFrame(uint64_t last_id, std::vector<uint8_t> &out,
                      uint64_t &frame_id, int timeout_ms);

    // False once capture has stopped or the capture thread hit an error
    bool isStreaming() const { return m_streaming; }

private:
    std::string m_dev_path;
    int m_fd = -1;
    std::vector<buffer> m_buffers;
    std::jthread m_capture_thread;
    std::atomic<bool> m_streaming = false;
    std::mutex m_frame_mutex;
    std::condition_variable m_frame_cv;
    std::vector<uint8_t> m_latest_frame;
    uint64_t m_frame_id = 0;

    int queryCamera();
    int formatCamera();
    int requestBuffersCamera();
    void releaseBuffers();
    void captureLoop(std::stop_token stop);
};

}
