#include <chrono>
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
} latest_position_t;

latest_position_t shared_pos_data = { .pan_deg  = PanTiltMount::PAN_HOME_DEG,
                                      .tilt_deg = PanTiltMount::TILT_HOME_DEG };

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
            std::lock_guard<std::mutex> lock(shared_pos_data.mutex);
            pan_deg = shared_pos_data.pan_deg;
            tilt_deg = shared_pos_data.tilt_deg;
        }

        if (mount.moveTo(pan_deg, tilt_deg) != Status::Ok)
        {
            std::cerr << "moveTo failed\n";
        }

        std::this_thread::sleep_for(50ms);

        float cur_pan;
        float cur_tilt;
        if (mount.getPos(cur_pan, cur_tilt) == Status::Ok)
        {
            // feed back to the UI
        }


    }
}

static void CameraControl(std::stop_token stop)
{
    Camera camera{"/dev/video3"};

    if (camera.init() != 0)
    {
        std::cout << "Failed to initialize the Camera." << std::endl;
        return;
    }

    if (camera.startCapture() != 0)
    {
        std::cout << "Failed to start Camera capture." << std::endl;
        return;
    }

    std::vector<uint8_t> frame;
    uint64_t frame_id = 0;
    while (!stop.stop_requested())
    {
        // Sleeps until a new frame arrives (or 200 ms pass, so stop is checked)
        if (!camera.waitForFrame(frame_id, frame, frame_id, 200))
        {
            if (!camera.isStreaming())
            {
                std::cout << "Camera capture stopped." << std::endl;
                return;
            }
            continue;
        }

        // frame now holds one MJPEG (JPEG) image
        // send to the UI
    }
}

int main(int argc, char **argv)
{
    std::jthread mountControlThread(MountControl);
    std::jthread cameraControlThread(CameraControl);

    // Placeholder: later this is where the UI/server loop runs
    // and writes shared_pos_data.
    while (true)
    {
        std::this_thread::sleep_for(1s);
    }
}
