#pragma once

namespace rsg_streaming
{
// Positions, bounds, preload, and release use the same distance units.
// Velocity uses those units per second; lookahead_seconds is in seconds.
struct RegionBounds
{
    double min;
    double max;
};

struct StreamingDistances
{
    double preload;
    double release;
    double lookahead_seconds;
};

struct RegionRect
{
    RegionBounds x;
    RegionBounds z;
};

struct Approach
{
    bool wanted;
    double first_fraction;
};

// Inputs and calculated endpoints must be finite. Bounds must be ordered,
// distances nonnegative, and release >= preload. Touching a border counts.
inline bool wants_region(RegionBounds bounds, double position, double velocity,
    bool resident, StreamingDistances distances) noexcept
{
    const double end = position + velocity * distances.lookahead_seconds;
    const double margin = resident ? distances.release : distances.preload;
    const double path_min = position < end ? position : end;
    const double path_max = position > end ? position : end;
    return bounds.max >= path_min - margin && bounds.min <= path_max + margin;
}
namespace detail
{
inline bool clip_axis(double min, double max, double start, double delta,
    double& first, double& last) noexcept
{
    if (delta == 0.0)
        return start >= min && start <= max;
    double enter = (min - start) / delta;
    double exit = (max - start) / delta;
    if (enter > exit)
    {
        const double temp = enter;
        enter = exit;
        exit = temp;
    }
    if (enter > first)
        first = enter;
    if (exit < last)
        last = exit;
    return first <= last;
}
} // namespace detail

// Intersect the lookahead segment with the rectangle expanded by the selected
// margin on each axis. Contact is inclusive, including corners. first_fraction
// is the earliest contact in [0, 1], or 1 when there is no contact. The same
// input requirements as wants_region apply; expanded bounds must also be finite.
inline Approach approach_region(RegionRect bounds, double x, double z,
    double vx, double vz, bool resident, StreamingDistances distances) noexcept
{
    const double margin = resident ? distances.release : distances.preload;
    double first = 0.0;
    double last = 1.0;
    if (!detail::clip_axis(bounds.x.min - margin, bounds.x.max + margin,
            x, vx * distances.lookahead_seconds, first, last) ||
        !detail::clip_axis(bounds.z.min - margin, bounds.z.max + margin,
            z, vz * distances.lookahead_seconds, first, last))
        return {false, 1.0};
    return {true, first};
}
} // namespace rsg_streaming
