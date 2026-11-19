#include "Traces.hpp"
#include "PanTiltMount.hpp"

#include <cmath>

namespace smartsight
{

namespace
{

constexpr float TWO_PI = 6.28318530718f;

constexpr float PAN_SWEEP_PERIOD_S = 10.0f;
constexpr float TILT_SWEEP_PERIOD_S = 4.0f;

constexpr float ORBIT_PERIOD_S = 8.0f;
constexpr float ORBIT_PAN_RADIUS_DEG = 40.0f;
constexpr float ORBIT_TILT_RADIUS_DEG = 14.0f;

constexpr float RASTER_ROW_S = 4.0f;
constexpr float RASTER_PAN_START_DEG = 20.0f;
constexpr float RASTER_PAN_END_DEG = 160.0f;
const std::vector<float> RASTER_ROWS_DEG = {152.0f, 160.0f, 168.0f, 176.0f};

constexpr float LOOK_HOLD_S = 2.0f;
const std::vector<Point> LOOK_POINTS = {
    {PanTiltMount::PAN_HOME_DEG, PanTiltMount::TILT_HOME_DEG},
    {30.0f, 160.0f},
    {150.0f, 160.0f},
    {PanTiltMount::PAN_HOME_DEG, 175.0f},
};

float triangle(float t, float period_s)
{
    float x = std::fmod(t / period_s, 1.0f);
    return 1.0f - std::fabs(2.0f * x - 1.0f);
}

float lerp(float a, float b, float f)
{
    return a + (b - a) * f;
}

Point panSweep(float t)
{
    float f = triangle(t, PAN_SWEEP_PERIOD_S);
    float pan = lerp(PanTiltMount::PAN_MIN_DEG, PanTiltMount::PAN_MAX_DEG, f);
    return Point{pan, PanTiltMount::TILT_HOME_DEG};
}

Point tiltSweep(float t)
{
    float f = triangle(t, TILT_SWEEP_PERIOD_S);
    float tilt = lerp(PanTiltMount::TILT_MIN_DEG, PanTiltMount::TILT_MAX_DEG, f);
    return Point{PanTiltMount::PAN_HOME_DEG, tilt};
}

Point orbit(float t)
{
    float angle = TWO_PI * t / ORBIT_PERIOD_S;
    float pan = PanTiltMount::PAN_HOME_DEG + ORBIT_PAN_RADIUS_DEG * std::cos(angle);
    float tilt = PanTiltMount::TILT_HOME_DEG + ORBIT_TILT_RADIUS_DEG * std::sin(angle);
    return Point{pan, tilt};
}

Point raster(float t)
{
    float period_s = RASTER_ROW_S * RASTER_ROWS_DEG.size();
    float local = std::fmod(t, period_s);

    size_t row = static_cast<size_t>(local / RASTER_ROW_S);
    if (row >= RASTER_ROWS_DEG.size())
    {
        row = RASTER_ROWS_DEG.size() - 1;
    }

    float f = (local - row * RASTER_ROW_S) / RASTER_ROW_S;
    float pan = 0.0f;
    if (row % 2 == 0)
    {
        pan = lerp(RASTER_PAN_START_DEG, RASTER_PAN_END_DEG, f);
    }
    else
    {
        pan = lerp(RASTER_PAN_END_DEG, RASTER_PAN_START_DEG, f);
    }

    return Point{pan, RASTER_ROWS_DEG[row]};
}

Point lookAround(float t)
{
    float period_s = LOOK_HOLD_S * LOOK_POINTS.size();
    float local = std::fmod(t, period_s);

    size_t index = static_cast<size_t>(local / LOOK_HOLD_S);
    if (index >= LOOK_POINTS.size())
    {
        index = LOOK_POINTS.size() - 1;
    }

    return LOOK_POINTS[index];
}

}

const std::vector<Trace> &presetTraces()
{
    static const std::vector<Trace> traces = {
        {"pan-sweep", "Pan 0 to 180 and back, tilt at home", PAN_SWEEP_PERIOD_S, panSweep},
        {"tilt-sweep", "Tilt 150 to 180 and back, pan at home", TILT_SWEEP_PERIOD_S, tiltSweep},
        {"orbit", "Ellipse around the home position", ORBIT_PERIOD_S, orbit},
        {"raster", "Four pan rows at increasing tilt", RASTER_ROW_S * RASTER_ROWS_DEG.size(), raster},
        {"look-around", "Hold at four positions for 2 s each", LOOK_HOLD_S * LOOK_POINTS.size(), lookAround},
    };

    return traces;
}

const Trace *findTrace(const std::string &name)
{
    for (const Trace &trace : presetTraces())
    {
        if (trace.name == name)
        {
            return &trace;
        }
    }

    return nullptr;
}

}
