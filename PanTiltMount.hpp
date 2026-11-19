#pragma once
#include <cstdint>
#include <string>
#include <atomic>
#include <mutex>
#include <thread>

#include "smartsight_message.h"

namespace smartsight
{

enum class Status
{
    Ok,
    NotOpen,
    InvalidArg,
    IoError,
    Timeout,
};

inline const char *toString(Status s)
{
    switch (s)
    {
    case Status::Ok:
        return "Ok";
    case Status::NotOpen:
        return "NotOpen";
    case Status::InvalidArg:
        return "InvalidArg";
    case Status::IoError:
        return "IoError";
    case Status::Timeout:
        return "Timeout";
    }
    return "Unknown";
}

class PanTiltMount
{
public:
    static constexpr float PAN_MIN_DEG  = 0.0f;
    static constexpr float PAN_MAX_DEG  = 180.0f;
    static constexpr float TILT_MIN_DEG = 150.0f;
    static constexpr float TILT_MAX_DEG = 180.0f;

    static constexpr float PAN_HOME_DEG  = 90.0f;
    static constexpr float TILT_HOME_DEG = 165.0f;

    static constexpr int TELEMETRY_TIMEOUT_MS = 100;
    static constexpr int PROBE_WAIT_MS = 100;
    static constexpr int PROBE_ATTEMPTS = 5;

    explicit PanTiltMount(std::string dev_path = "/dev/rpmsg0");
    ~PanTiltMount();

    Status init();
    Status enable();
    Status disable();

    Status home();
    Status moveTo(float pan_deg, float tilt_deg);

    Status getPos(float &pan_deg, float &tilt_deg);
    Status isEnabled(bool &enabled);

private:
    Status sendCtrl(uint8_t ctrl);
    Status sendMovePos(float pan_deg, float tilt_deg);
    Status sendProbe();
    void telemLoop(std::stop_token stop);
    void shutdown();

    std::string m_dev_path;
    int m_fd = -1;
    bool m_initialized = false;
    uint16_t m_sequence = 0;

    std::mutex m_tel_mutex;

    ss_tel_t m_tel_cache = {0};
    bool m_tel_cache_valid = false;

    std::jthread m_telem_thread;
};

}
