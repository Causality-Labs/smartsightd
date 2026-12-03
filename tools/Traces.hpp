#pragma once
#include <functional>
#include <string>
#include <vector>

namespace smartsight
{

struct Point
{
    float pan;
    float tilt;
};

struct Trace
{
    std::string name;
    std::string description;
    float period_s;
    std::function<Point(float t)> at;
};

const std::vector<Trace> &presetTraces();
const Trace *findTrace(const std::string &name);

}
