#include "Camera.hpp"
#include <fcntl.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <poll.h>
#include <cerrno>

namespace smartsight
{

namespace
{
    constexpr int kCaptureLoopDelayms = 200;
}
Camera::Camera(std::string dev_path)
    : m_dev_path(std::move(dev_path))
{
}

Camera::~Camera()
{
    // Stop the capture thread and the camera before unmapping the buffers
    stopCapture();
    releaseBuffers();

    if (m_fd >= 0)
        close(m_fd);
}

int Camera::queryCamera()
{
    struct v4l2_capability cap = {};
    int ret = 0;

    ret = ioctl(m_fd, VIDIOC_QUERYCAP, &cap);
    if (ret < 0)
        return -1;

    if (!(cap.capabilities & V4L2_CAP_VIDEO_CAPTURE))
        return -1;

    if (!(cap.capabilities & V4L2_CAP_STREAMING))
        return -1;

    return 0;
}

int Camera::formatCamera()
{
    struct v4l2_format fmt = {};
    int ret = 0;

    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    fmt.fmt.pix.width       = 1280;
    fmt.fmt.pix.height      = 720;
    fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_MJPEG;
    fmt.fmt.pix.field       = V4L2_FIELD_NONE;

    ret = ioctl(m_fd, VIDIOC_S_FMT, &fmt);
    if (ret < 0)
        return -1;

    // The driver adjusts unsupported values instead of failing, so verify.
    if (fmt.fmt.pix.pixelformat != V4L2_PIX_FMT_MJPEG ||
        fmt.fmt.pix.width != 1280 || fmt.fmt.pix.height != 720)
        return -1;

    return 0;
}

int Camera::requestBuffersCamera()
{
    struct v4l2_requestbuffers req = {};
    int ret = 0;

    req.count = 4;
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;

    ret = ioctl(m_fd, VIDIOC_REQBUFS, &req);
    if (ret < 0)
        return -1;

    if (req.count < 2)
        return -1;

    m_buffers.reserve(req.count);

    for (uint32_t i = 0; i < req.count; i++)
    {
        struct v4l2_buffer buf = {};

        buf.type        = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory      = V4L2_MEMORY_MMAP;
        buf.index       = i;

        ret = ioctl(m_fd, VIDIOC_QUERYBUF, &buf);
        if (ret < 0)
        {
            releaseBuffers();
            return -1;
        }

        void *start = mmap(nullptr /* start anywhere */,
                           buf.length,
                           PROT_READ | PROT_WRITE /* required */,
                           MAP_SHARED /* recommended */,
                           m_fd, buf.m.offset);

        if (start == MAP_FAILED)
        {
            releaseBuffers();
            return -1;
        }

        m_buffers.push_back({start, buf.length});
    }

    return 0;
}

void Camera::releaseBuffers()
{
    for (auto &b : m_buffers)
        munmap(b.start, b.length);

    m_buffers.clear();
}

int Camera::init()
{
    m_fd = open(m_dev_path.c_str(), O_RDWR);
    if (m_fd < 0)
        return -1;

    if (queryCamera() < 0)
        return -1;

    if (formatCamera() < 0)
        return -1;

    if (requestBuffersCamera() < 0)
        return -1;

    return 0;
}

int Camera::startCapture()
{
    // Already running
    if (m_capture_thread.joinable())
        return 0;

    // Queue every buffer so the driver has somewhere to put frames
    for (uint32_t i = 0; i < m_buffers.size(); i++)
    {
        struct v4l2_buffer buf = {};

        buf.type   = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index  = i;

        if (ioctl(m_fd, VIDIOC_QBUF, &buf) < 0)
            return -1;
    }

    // Start streaming: the camera begins filling the queued buffers
    enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(m_fd, VIDIOC_STREAMON, &type) < 0)
        return -1;

    // Set before the thread starts, so readers never see a running thread
    // with m_streaming still false
    m_streaming = true;
    m_capture_thread = std::jthread([this](std::stop_token st) { captureLoop(st); });

    return 0;
}

int Camera::stopCapture()
{
    // Nothing to stop if the device was never opened
    if (m_fd < 0)
        return 0;

    // 1. Stop the thread first, so it isn't in the middle of DQBUF/QBUF
    //    when STREAMOFF takes the buffers back. join() returns within
    //    about kCaptureLoopDelayms, because the loop checks the stop
    //    request every time poll() times out.
    if (m_capture_thread.joinable())
    {
        m_capture_thread.request_stop();
        m_capture_thread.join();
    }

    // 2. Stop the camera. STREAMOFF also takes back every queued buffer.
    enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    int ret = ioctl(m_fd, VIDIOC_STREAMOFF, &type);

    // 3. Wake any readers blocked in waitForFrame() so they see capture stopped
    {
        std::lock_guard<std::mutex> lock(m_frame_mutex);
        m_streaming = false;
    }
    m_frame_cv.notify_all();

    return (ret < 0) ? -1 : 0;
}

void Camera::captureLoop(std::stop_token stop)
{
    int ret = 0;
    std::vector<uint8_t> scratch_frame;

    while (!stop.stop_requested())
    {
        struct pollfd pfd = {};
        pfd.fd = m_fd;
        pfd.events = POLLIN;

        ret = poll(&pfd, 1, kCaptureLoopDelayms);

        if (ret < 0)
        {
            if (errno == EINTR)
                continue;

            break;
        }

        if (ret == 0)
            continue;

        if (pfd.revents & (POLLERR  | POLLHUP))
            break;

        struct v4l2_buffer buf = {};
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        ret = ioctl(m_fd, VIDIOC_DQBUF, &buf);

        if (ret < 0)
        {
            if (errno == EAGAIN || errno == EINTR)
                continue;

            break;
        }

        // Copies frame from kernel address space into the scratch frame
        bool frame_is_good = !(buf.flags & V4L2_BUF_FLAG_ERROR) && (buf.bytesused > 0);
        if (frame_is_good)
        {
            auto *start_address = static_cast<const uint8_t *>(m_buffers[buf.index].start);
            scratch_frame.assign(start_address, start_address + buf.bytesused);
        }

        ret = ioctl(m_fd, VIDIOC_QBUF, &buf);
        if (ret < 0)
            break;

        if (!frame_is_good)
            continue;

        {
            std::lock_guard<std::mutex> lock(m_frame_mutex);
            m_latest_frame.swap(scratch_frame);
            m_frame_id++;
        }
        m_frame_cv.notify_all();
    }

    // Change m_streaming while holding the mutex, so a reader can't check it
    // and then miss this notification before it goes to sleep
    {
        std::lock_guard<std::mutex> lock(m_frame_mutex);
        m_streaming = false;
    }
    m_frame_cv.notify_all();
}

bool Camera::getLatestFrame(std::vector<uint8_t> &out, uint64_t &frame_id)
{
    std::lock_guard<std::mutex> lock(m_frame_mutex);

    // 0 means no frame has been captured yet
    if (m_frame_id == 0)
        return false;

    out      = m_latest_frame;
    frame_id = m_frame_id;
    return true;
}

bool Camera::waitForFrame(uint64_t last_id, std::vector<uint8_t> &out,
                          uint64_t &frame_id, int timeout_ms)
{
    std::unique_lock<std::mutex> lock(m_frame_mutex);

    // Sleep until a newer frame arrives, capture stops, or the timeout passes.
    // The predicate is rechecked on every wakeup, so spurious wakeups are harmless.
    bool ready = m_frame_cv.wait_for(lock, std::chrono::milliseconds(timeout_ms),
        [&] { return m_frame_id != last_id || !m_streaming; });

    if (!ready || !m_streaming)
        return false;

    out      = m_latest_frame;
    frame_id = m_frame_id;
    return true;
}
}
