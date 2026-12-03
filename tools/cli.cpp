#include <cerrno>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <string>
#include <thread>

#include "PanTiltMount.hpp"
#include "Traces.hpp"

using namespace smartsight;

namespace
{

constexpr int EXIT_USAGE = 2;
constexpr int STEP_MS = 20;
constexpr int WATCH_PERIOD_MS = 100;
constexpr int REACH_TIMEOUT_MS = 10000;
constexpr int STATE_TIMEOUT_MS = 2000;
constexpr float REACH_TOLERANCE_DEG = 0.1f;

volatile std::sig_atomic_t g_stop = 0;

void onSignal(int)
{
    g_stop = 1;
}

void printUsage(const char *prog)
{
    std::cerr << "Usage: " << prog << " [-d device] <command>\n"
              << "\n"
              << "Commands:\n"
              << "  enable                     Enable the servos\n"
              << "  disable                    Disable the servos\n"
              << "  home                       Move to the home position\n"
              << "  move <pan_deg> <tilt_deg>  Move to a position and wait until reached\n"
              << "  pos                        Print the current position\n"
              << "  watch                      Print the position until Ctrl+C\n"
              << "  trace list                 List the preset traces\n"
              << "  trace <name> [loops]       Run a preset trace (loops 0 = until Ctrl+C)\n"
              << "\n"
              << "Default device: /dev/rpmsg0\n";
}

bool parseFloat(const char *text, float &value)
{
    char *end = nullptr;
    errno = 0;
    value = std::strtof(text, &end);
    return end != text && *end == '\0' && errno == 0;
}

bool parseLoops(const char *text, int &value)
{
    char *end = nullptr;
    errno = 0;
    long parsed = std::strtol(text, &end, 10);
    if (end == text || *end != '\0' || errno != 0 || parsed < 0 || parsed > 100000)
    {
        return false;
    }

    value = static_cast<int>(parsed);
    return true;
}

int report(const char *what, Status s)
{
    if (s != Status::Ok)
    {
        std::cerr << what << " failed: " << toString(s) << "\n";
        return 1;
    }

    std::cout << what << ": Ok\n";
    return 0;
}

void printPos(float pan, float tilt, bool enabled)
{
    std::cout << std::fixed << std::setprecision(2)
              << "pan=" << pan << " tilt=" << tilt
              << " enabled=" << (enabled ? "yes" : "no") << "\n";
}

void printTraces()
{
    for (const Trace &trace : presetTraces())
    {
        std::cout << std::left << std::setw(14) << trace.name
                  << std::right << std::fixed << std::setprecision(1) << std::setw(5) << trace.period_s << " s  "
                  << trace.description << "\n";
    }
}

int requireEnabled(PanTiltMount &mount)
{
    bool enabled = false;
    Status s = mount.isEnabled(enabled);
    if (s != Status::Ok)
    {
        return report("status", s);
    }

    if (!enabled)
    {
        std::cerr << "Mount is disabled, run 'enable' first\n";
        return 1;
    }

    return 0;
}

Status waitForEnabled(PanTiltMount &mount, bool want)
{
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(STATE_TIMEOUT_MS);

    while (g_stop == 0)
    {
        bool enabled = false;
        Status s = mount.isEnabled(enabled);
        if (s != Status::Ok)
        {
            return s;
        }

        if (enabled == want)
        {
            return Status::Ok;
        }

        if (std::chrono::steady_clock::now() >= deadline)
        {
            return Status::Timeout;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(STEP_MS));
    }

    return Status::Ok;
}

Status waitForPosition(PanTiltMount &mount, Point target)
{
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(REACH_TIMEOUT_MS);

    while (g_stop == 0)
    {
        float pan = 0.0f;
        float tilt = 0.0f;

        Status s = mount.getPos(pan, tilt);
        if (s != Status::Ok)
        {
            return s;
        }

        bool pan_reached = std::fabs(pan - target.pan) <= REACH_TOLERANCE_DEG;
        bool tilt_reached = std::fabs(tilt - target.tilt) <= REACH_TOLERANCE_DEG;
        if (pan_reached && tilt_reached)
        {
            return Status::Ok;
        }

        if (std::chrono::steady_clock::now() >= deadline)
        {
            return Status::Timeout;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(STEP_MS));
    }

    return Status::Ok;
}

int runEnable(PanTiltMount &mount, bool want)
{
    const char *what = want ? "enable" : "disable";

    Status s = want ? mount.enable() : mount.disable();
    if (s != Status::Ok)
    {
        return report(what, s);
    }

    return report(what, waitForEnabled(mount, want));
}

int runMoveTo(PanTiltMount &mount, const char *what, Point target)
{
    if (requireEnabled(mount) != 0)
    {
        return 1;
    }

    Status s = mount.moveTo(target.pan, target.tilt);
    if (s == Status::InvalidArg)
    {
        std::cerr << std::fixed << std::setprecision(0)
                  << "Out of range: pan " << PanTiltMount::PAN_MIN_DEG << " to " << PanTiltMount::PAN_MAX_DEG
                  << ", tilt " << PanTiltMount::TILT_MIN_DEG << " to " << PanTiltMount::TILT_MAX_DEG << "\n";
    }

    if (s != Status::Ok)
    {
        return report(what, s);
    }

    return report(what, waitForPosition(mount, target));
}

int runHome(PanTiltMount &mount)
{
    if (requireEnabled(mount) != 0)
    {
        return 1;
    }

    Status s = mount.home();
    if (s != Status::Ok)
    {
        return report("home", s);
    }

    Point home{PanTiltMount::PAN_HOME_DEG, PanTiltMount::TILT_HOME_DEG};
    return report("home", waitForPosition(mount, home));
}

int runPos(PanTiltMount &mount)
{
    float pan = 0.0f;
    float tilt = 0.0f;
    bool enabled = false;

    Status s = mount.getPos(pan, tilt);
    if (s == Status::Ok)
    {
        s = mount.isEnabled(enabled);
    }

    if (s != Status::Ok)
    {
        return report("pos", s);
    }

    printPos(pan, tilt, enabled);
    return 0;
}

int runWatch(PanTiltMount &mount)
{
    while (g_stop == 0)
    {
        float pan = 0.0f;
        float tilt = 0.0f;
        bool enabled = false;

        Status s = mount.getPos(pan, tilt);
        if (s == Status::Ok)
        {
            s = mount.isEnabled(enabled);
        }

        if (s == Status::Ok)
        {
            printPos(pan, tilt, enabled);
        }
        else
        {
            std::cerr << "pos failed: " << toString(s) << "\n";
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(WATCH_PERIOD_MS));
    }

    return 0;
}

int runTrace(PanTiltMount &mount, const Trace &trace, int loops)
{
    if (requireEnabled(mount) != 0)
    {
        return 1;
    }

    Point start = trace.at(0.0f);
    std::cout << "Moving to start of " << trace.name << "\n";

    Status s = mount.moveTo(start.pan, start.tilt);
    if (s == Status::Ok)
    {
        s = waitForPosition(mount, start);
    }

    if (s != Status::Ok)
    {
        return report("trace start", s);
    }

    if (loops == 0)
    {
        std::cout << "Running " << trace.name << " until Ctrl+C\n";
    }
    else
    {
        std::cout << "Running " << trace.name << " for " << loops << " loop(s)\n";
    }

    float total_s = trace.period_s * loops;
    auto begin = std::chrono::steady_clock::now();
    auto next = begin;

    while (g_stop == 0)
    {
        float t = std::chrono::duration<float>(std::chrono::steady_clock::now() - begin).count();
        if (loops > 0 && t >= total_s)
        {
            break;
        }

        Point p = trace.at(t);
        s = mount.moveTo(p.pan, p.tilt);
        if (s != Status::Ok)
        {
            return report("trace step", s);
        }

        next += std::chrono::milliseconds(STEP_MS);
        std::this_thread::sleep_until(next);
    }

    if (g_stop != 0)
    {
        std::cout << "Trace stopped\n";
        return 0;
    }

    std::cout << "Trace done\n";
    return 0;
}

bool isNoArgCommand(const std::string &command)
{
    return command == "enable" ||
           command == "disable" ||
           command == "home" ||
           command == "pos" ||
           command == "watch";
}

}

int main(int argc, char *argv[])
{
    std::string device = "/dev/rpmsg0";
    int arg = 1;

    if (arg < argc && std::strcmp(argv[arg], "-d") == 0)
    {
        if (arg + 1 >= argc)
        {
            printUsage(argv[0]);
            return EXIT_USAGE;
        }

        device = argv[arg + 1];
        arg += 2;
    }

    if (arg >= argc)
    {
        printUsage(argv[0]);
        return EXIT_USAGE;
    }

    std::string command = argv[arg];
    int remaining = argc - arg - 1;

    Point target{0.0f, 0.0f};
    const Trace *trace = nullptr;
    int loops = 1;

    if (command == "move")
    {
        if (remaining != 2)
        {
            printUsage(argv[0]);
            return EXIT_USAGE;
        }

        if (!parseFloat(argv[arg + 1], target.pan) || !parseFloat(argv[arg + 2], target.tilt))
        {
            std::cerr << "Invalid angle\n";
            return EXIT_USAGE;
        }
    }
    else if (command == "trace")
    {
        if (remaining < 1 || remaining > 2)
        {
            printUsage(argv[0]);
            return EXIT_USAGE;
        }

        std::string name = argv[arg + 1];
        if (name == "list")
        {
            printTraces();
            return 0;
        }

        trace = findTrace(name);
        if (trace == nullptr)
        {
            std::cerr << "Unknown trace '" << name << "', run 'trace list'\n";
            return EXIT_USAGE;
        }

        if (remaining == 2 && !parseLoops(argv[arg + 2], loops))
        {
            std::cerr << "Invalid loop count\n";
            return EXIT_USAGE;
        }
    }
    else if (isNoArgCommand(command))
    {
        if (remaining != 0)
        {
            printUsage(argv[0]);
            return EXIT_USAGE;
        }
    }
    else
    {
        printUsage(argv[0]);
        return EXIT_USAGE;
    }

    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);

    PanTiltMount mount{device};

    Status s = mount.init();
    if (s != Status::Ok)
    {
        return report("init", s);
    }

    if (command == "enable")
    {
        return runEnable(mount, true);
    }

    if (command == "disable")
    {
        return runEnable(mount, false);
    }

    if (command == "home")
    {
        return runHome(mount);
    }

    if (command == "move")
    {
        return runMoveTo(mount, "move", target);
    }

    if (command == "pos")
    {
        return runPos(mount);
    }

    if (command == "watch")
    {
        return runWatch(mount);
    }

    return runTrace(mount, *trace, loops);
}

// Capture about 3 seconds of frames and print each frame's ID and size.
// IDs should rise by about 30 per second; gaps mean dropped frames.
// static int testCamera(Camera &cam)
// {
//     if (cam.init() < 0)
//     {
//         perror("Failed to initialize the camera");
//         return -1;
//     }

//     if (cam.startCapture() < 0)
//     {
//         perror("Failed to start camera capture");
//         return -1;
//     }

//     std::vector<uint8_t> jpeg;
//     uint64_t id = 0;

//     for (int i = 0; i < 90; i++)
//     {
//         if (cam.waitForFrame(id, jpeg, id, 1000))
//             std::cout << "frame " << id << ": " << jpeg.size() << " bytes" << std::endl;
//         else
//             std::cout << "no frame (timeout or capture stopped)" << std::endl;
//     }

//     cam.stopCapture();
//     return 0;
// }
