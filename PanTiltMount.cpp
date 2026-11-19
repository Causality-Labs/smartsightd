#include "PanTiltMount.hpp"
#include "smartsight_message.h"

#include <cerrno>
#include <chrono>
#include <cmath>
#include <utility>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

namespace smartsight
{

PanTiltMount::PanTiltMount(std::string dev_path)
    : m_dev_path(std::move(dev_path))
{
}

PanTiltMount::~PanTiltMount()
{
    shutdown();
}

void PanTiltMount::shutdown()
{
    if (m_telem_thread.joinable())
    {
        m_telem_thread.request_stop();
        m_telem_thread.join();
    }

    if (m_fd >= 0)
    {
        close(m_fd);
        m_fd = -1;
    }

    m_initialized = false;
}

Status PanTiltMount::init()
{
    if (m_initialized)
    {
        return Status::Ok;
    }

    m_fd = open(m_dev_path.c_str(), O_RDWR);
    if (m_fd < 0)
    {
        return Status::NotOpen;
    }

    {
        std::lock_guard<std::mutex> lock(m_tel_mutex);
        m_tel_cache_valid = false;
    }

    // Kick of telemetry thread.
    m_telem_thread = std::jthread([this](std::stop_token stop) { telemLoop(stop); });

    bool received = false;
    for (int i = 0; i < PROBE_ATTEMPTS; i++)
    {
        if (sendProbe() != Status::Ok)
        {
            break;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(PROBE_WAIT_MS));

        {
            std::lock_guard<std::mutex> lock(m_tel_mutex);
            received = m_tel_cache_valid;
        }

        if (received)
        {
            break;
        }
    }

    if (!received)
    {
        shutdown();
        return Status::Timeout;
    }

    m_initialized = true;
    return Status::Ok;
}

Status PanTiltMount::sendCtrl(uint8_t ctrl)
{
    if (!m_initialized)
    {
        return Status::NotOpen;
    }

    ss_cmd_t cmd{};
    cmd.header.version = SS_PROTOCOL_VERSION;
    cmd.header.opcode = SS_OP_CTRL;
    cmd.header.sequence = m_sequence++;
    cmd.payload.ctrl.ctrl = ctrl;

    ssize_t num_of_bytes_written = write(m_fd, &cmd, sizeof(cmd));
    if (num_of_bytes_written != static_cast<ssize_t>(sizeof(cmd)))
    {
        return Status::IoError;
    }

    return Status::Ok;
}

Status PanTiltMount::sendProbe()
{
    if (m_fd < 0)
    {
        return Status::NotOpen;
    }

    ss_cmd_t cmd{};
    cmd.header.version = SS_PROTOCOL_VERSION;
    cmd.header.opcode = SS_OP_PROBE;
    cmd.header.sequence = m_sequence++;

    ssize_t num_of_bytes_written = write(m_fd, &cmd, sizeof(cmd));
    if (num_of_bytes_written != static_cast<ssize_t>(sizeof(cmd)))
    {
        return Status::IoError;
    }

    return Status::Ok;
}

Status PanTiltMount::sendMovePos(float pan_deg, float tilt_deg)
{
    if (!m_initialized)
    {
        return Status::NotOpen;
    }

    ss_cmd_t cmd{};
    cmd.header.version = SS_PROTOCOL_VERSION;
    cmd.header.opcode = SS_OP_MOVE;
    cmd.header.sequence = m_sequence++;
    cmd.payload.position.pan_cdeg = static_cast<int32_t>(std::lround(pan_deg * 100.0f));
    cmd.payload.position.tilt_cdeg = static_cast<int32_t>(std::lround(tilt_deg * 100.0f));

    ssize_t num_of_bytes_written = write(m_fd, &cmd, sizeof(cmd));
    if (num_of_bytes_written != static_cast<ssize_t>(sizeof(cmd)))
    {
        return Status::IoError;
    }

    return Status::Ok;
}

Status PanTiltMount::enable()
{
    return sendCtrl(SS_CTRL_ENABLE);
}

Status PanTiltMount::disable()
{
    return sendCtrl(SS_CTRL_DISABLE);
}

Status PanTiltMount::home()
{
    return sendCtrl(SS_CTRL_HOME);
}

Status PanTiltMount::moveTo(float pan_deg, float tilt_deg)
{
    bool pan_ok = pan_deg >= PAN_MIN_DEG && pan_deg <= PAN_MAX_DEG;
    bool tilt_ok = tilt_deg >= TILT_MIN_DEG && tilt_deg <= TILT_MAX_DEG;

    if (!pan_ok || !tilt_ok)
    {
        return Status::InvalidArg;
    }

    return sendMovePos(pan_deg, tilt_deg);
}

Status PanTiltMount::getPos(float &pan_deg, float &tilt_deg)
{
    if (!m_initialized)
    {
        return Status::NotOpen;
    }

    int32_t pan_cdeg = 0;
    int32_t tilt_cdeg = 0;

    {
        std::lock_guard<std::mutex> lock(m_tel_mutex);
        if (!m_tel_cache_valid)
        {
            return Status::Timeout;
        }

        pan_cdeg = m_tel_cache.pan_cdeg;
        tilt_cdeg = m_tel_cache.tilt_cdeg;
    }

    pan_deg = pan_cdeg / 100.0f;
    tilt_deg = tilt_cdeg / 100.0f;

    return Status::Ok;
}

Status PanTiltMount::isEnabled(bool &enabled)
{
    if (!m_initialized)
    {
        return Status::NotOpen;
    }

    std::lock_guard<std::mutex> lock(m_tel_mutex);
    if (!m_tel_cache_valid)
    {
        return Status::Timeout;
    }

    enabled = (m_tel_cache.status & SS_STATUS_ENABLED) != 0;
    return Status::Ok;
}

void PanTiltMount::telemLoop(std::stop_token stop)
{
    pollfd pfd{};
    pfd.fd = m_fd;
    pfd.events = POLLIN;

    while (!stop.stop_requested())
    {
        int ready = poll(&pfd, 1, TELEMETRY_TIMEOUT_MS);
        if (ready == 0)
        {
            std::lock_guard<std::mutex> lock(m_tel_mutex);
            m_tel_cache_valid = false;
            continue;
        }

        if (ready < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }

            std::lock_guard<std::mutex> lock(m_tel_mutex);
            m_tel_cache_valid = false;
            break;
        }

        if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))
        {
            std::lock_guard<std::mutex> lock(m_tel_mutex);
            m_tel_cache_valid = false;
            break;
        }

        ss_tel_t msg{};
        ssize_t num_of_bytes_read = read(m_fd, &msg, sizeof(msg));

        if (num_of_bytes_read  == static_cast<ssize_t>(sizeof(msg)) &&
            msg.header.version == SS_PROTOCOL_VERSION &&
            msg.header.opcode  == SS_OP_TELEMETRY)
        {
            std::lock_guard<std::mutex> lock(m_tel_mutex);
            m_tel_cache = msg;
            m_tel_cache_valid = true;
        }
    }
}

}
