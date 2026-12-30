#include "../../src/xrEngine/rsg_streaming_policy.h"

#include <cassert>

using namespace rsg_streaming;

int main()
{
    const StreamingDistances distances{5.0, 10.0, 2.0};
    const RegionBounds left{0.0, 100.0};
    const RegionBounds right{100.0, 200.0};
    const RegionBounds far_left{-200.0, -100.0};
    const RegionBounds far_right{300.0, 400.0};

    // A stopped player near the seam preloads both regions.
    assert(wants_region(left, 98.0, 0.0, false, distances));
    assert(wants_region(right, 98.0, 0.0, false, distances));
    assert(!wants_region(far_left, 98.0, 0.0, false, distances));
    assert(!wants_region(far_right, 98.0, 0.0, false, distances));

    // Swept motion sees a region reached during the lookahead, even in reverse.
    assert(wants_region(right, 50.0, 30.0, false, distances));
    assert(wants_region(left, 150.0, -30.0, false, distances));
    assert(!wants_region(right, 50.0, 20.0, false, distances));

    // Residents remain in the wider margin; they release beyond it.
    assert(!wants_region(left, 108.0, 0.0, false, distances));
    assert(wants_region(left, 108.0, 0.0, true, distances));
    assert(!wants_region(left, 110.01, 0.0, true, distances));

    // Borders, including margins and swept endpoints, are inclusive.
    assert(wants_region(left, 105.0, 0.0, false, distances));
    assert(wants_region(left, 110.0, 0.0, true, distances));
    assert(wants_region(right, 75.0, 10.0, false, distances));
    assert(wants_region(right, 100.0, 0.0, false, StreamingDistances{0.0, 0.0, 0.0}));
    const RegionRect box{{10.0, 20.0}, {10.0, 20.0}};
    const StreamingDistances exact{0.0, 0.0, 1.0};
    // Axis projections overlap, but at different times: no diagonal contact.
    Approach a = approach_region(box, 0.0, 0.0, 20.0, 50.0, false, exact);
    assert(!a.wanted && a.first_fraction == 1.0);
    a = approach_region(box, 0.0, 15.0, 20.0, 0.0, false, exact);
    assert(a.wanted && a.first_fraction == 0.5);
    a = approach_region(box, 30.0, 15.0, -20.0, 0.0, false, exact);
    assert(a.wanted && a.first_fraction == 0.5);
    a = approach_region(box, 15.0, 0.0, 0.0, 20.0, false, exact);
    assert(a.wanted && a.first_fraction == 0.5);
    a = approach_region(box, 15.0, 30.0, 0.0, -20.0, false, exact);
    assert(a.wanted && a.first_fraction == 0.5);
    // Corner and horizon endpoint are inclusive; just short misses.
    a = approach_region(box, 0.0, 0.0, 10.0, 10.0, false, exact);
    assert(a.wanted && a.first_fraction == 1.0);
    assert(!approach_region(box, 0.0, 0.0, 9.0, 9.0, false, exact).wanted);
    a = approach_region(box, 10.0, 10.0, 0.0, 0.0, false, exact);
    assert(a.wanted && a.first_fraction == 0.0);
    assert(!approach_region(box, 9.0, 15.0, 0.0, 0.0, false, exact).wanted);
    const StreamingDistances hysteresis{1.0, 3.0, 1.0};
    assert(!approach_region(box, 8.0, 15.0, 0.0, 0.0, false, hysteresis).wanted);
    a = approach_region(box, 8.0, 15.0, 0.0, 0.0, true, hysteresis);
    assert(a.wanted && a.first_fraction == 0.0);
    a = approach_region(box, -90.0, 15.0, 200.0, 0.0, false, exact);
    assert(a.wanted && a.first_fraction == 0.5);
}
