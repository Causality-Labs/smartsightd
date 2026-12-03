#include <chrono>
#include <csignal>
#include <cstdio>
#include <iostream>
#include <vector>
#include <mutex>
#include <thread>
#include "Camera.hpp"
#include "PanTiltMount.hpp"

using namespace smartsight;
using namespace std::chrono_literals;

typedef struct
{
    float pan_deg;
    float tilt_deg;
    std::mutex mutex;
} mount_target_t;

mount_target_t mount_target = { .pan_deg  = PanTiltMount::PAN_HOME_DEG,
                                .tilt_deg = PanTiltMount::TILT_HOME_DEG };

typedef struct
{
    float pan_deg;
    float tilt_deg;
    bool enabled;
    bool valid;
    std::mutex mutex;
} mount_status_t;

mount_status_t mount_status = {};

static void MountControl(std::stop_token stop)
{
    PanTiltMount mount{"/dev/rpmsg0"};

    if (mount.init() != Status::Ok)
    {
        std::cout << "Failed initialize the Pan Tilt Mount." << std::endl;
        return;
    }

    if (mount.enable() != Status::Ok)
    {
        std::cout << "Failed enable the Pan Tilt Mount." << std::endl;
        return;
    }

    if (mount.home() != Status::Ok)
    {
        std::cout << "Failed to home the Pan Tilt Mount." << std::endl;
        return;
    }

    float pan_deg = PanTiltMount::PAN_HOME_DEG;
    float tilt_deg = PanTiltMount::TILT_HOME_DEG;
    while (!stop.stop_requested())
    {
        {
            std::lock_guard<std::mutex> lock(mount_target.mutex);
            pan_deg = mount_target.pan_deg;
            tilt_deg = mount_target.tilt_deg;
        }

        if (mount.moveTo(pan_deg, tilt_deg) != Status::Ok)
        {
            std::cerr << "moveTo failed\n";
        }

        std::this_thread::sleep_for(50ms);

        float cur_pan = 0.0f;
        float cur_tilt = 0.0f;
        bool enabled = false;
        bool valid = true;

        if (mount.getPos(cur_pan, cur_tilt) != Status::Ok)
        {
            valid = false;
        }

        if (mount.isEnabled(enabled) != Status::Ok)
        {
            valid = false;
        }

        {
            std::lock_guard<std::mutex> lock(mount_status.mutex);
            mount_status.pan_deg = cur_pan;
            mount_status.tilt_deg = cur_tilt;
            mount_status.enabled = enabled;
            mount_status.valid = valid;
        }
    }

    mount.disable();

    {
        std::lock_guard<std::mutex> lock(mount_status.mutex);
        mount_status.valid = false;
    }
}

int main(int argc, char **argv)
{
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGINT);
    sigaddset(&signals, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &signals, nullptr);

    Camera camera{"/dev/video3"};

    if (camera.init() != 0)
    {
        std::cout << "Failed to initialize the Camera." << std::endl;
        return 1;
    }

    if (camera.startCapture() != 0)
    {
        std::cout << "Failed to start Camera capture." << std::endl;
        return 1;
    }

    std::jthread mountControlThread(MountControl);

    int sig = 0;
    sigwait(&signals, &sig);
    std::cout << "Received signal " << sig << ", shutting down." << std::endl;

    mountControlThread.request_stop();
    mountControlThread.join();

    return 0;
}
