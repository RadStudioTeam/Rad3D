#include <rad3d/solid_interaction.h>

#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void testSelectionTap() {
    std::vector<rad_ref3d> items(4);
    uint32_t count = 0;
    count = rad_selection3d_tap_v1(items.data(), count, 4, 1, 2, 1);
    check(count == 1 && items[0].body == 1 && items[0].element == 2, "first tap");
    count = rad_selection3d_tap_v1(items.data(), count, 4, 3, 4, 1);
    check(count == 2 && items[1].body == 3 && items[1].element == 4, "append tap");
    count = rad_selection3d_tap_v1(items.data(), count, 4, 1, 2, 1);
    check(count == 1 && items[0].body == 3 && items[0].element == 4, "remove preserves order");
    count = rad_selection3d_tap_v1(items.data(), count, 4, 0, 0, 1);
    check(count == 0, "empty tap clears");
    count = rad_selection3d_tap_v1(items.data(), count, 4, 5, 6, 0);
    check(count == 1 && items[0].body == 5, "single replace");
    count = rad_selection3d_tap_v1(items.data(), count, 4, 7, 8, 0);
    check(count == 1 && items[0].body == 7 && items[0].element == 8, "single replacement");
    // Capacity full leaves list unchanged.
    count = rad_selection3d_tap_v1(items.data(), count, 1, 9, 10, 1);
    check(count == 1 && items[0].body == 7, "capacity full");
}

void testNearestPick() {
    constexpr uint32_t side = 5, radius = 2;
    std::array<uint32_t, side * side * 2> samples{};
    auto put = [&](uint32_t x, uint32_t y, uint32_t body, uint32_t element) {
        const uint32_t i = y * side + x;
        samples[i * 2] = body;
        samples[i * 2 + 1] = element;
    };
    put(0, 0, 9, 9);   // low distance index but 8 px away
    put(2, 2, 1, 10);  // centre, distance 0
    put(3, 2, 2, 20);  // 1 px right
    rad_ref3d out{};
    check(rad_pick3d_nearest_v1(samples.data(), side, radius, &out) == 1 &&
              out.body == 1 && out.element == 10,
          "nearest sample");
    samples[(2 * side + 2) * 2 + 1] = 0;  // clear the centre
    check(rad_pick3d_nearest_v1(samples.data(), side, radius, &out) == 1 &&
              out.body == 2 && out.element == 20,
          "nearest after clear");
    // Equal-distance candidates keep the first in row-major scan order.
    std::array<uint32_t, side * side * 2> tie{};
    tie[(0 * side + 2) * 2] = 4;
    tie[(0 * side + 2) * 2 + 1] = 1;
    tie[(2 * side + 0) * 2] = 5;
    tie[(2 * side + 0) * 2 + 1] = 2;
    check(rad_pick3d_nearest_v1(tie.data(), side, radius, &out) == 1 &&
              out.body == 4 && out.element == 1,
          "tie scan order");
    std::array<uint32_t, side * side * 2> empty{};
    check(rad_pick3d_nearest_v1(empty.data(), side, radius, &out) == 0 &&
              out.body == 0 && out.element == 0,
          "empty crop");
    check(rad_pick3d_nearest_v1(samples.data(), 4, radius, &out) == 0,
          "wrong crop side");
    check(rad_pick3d_nearest_v1(nullptr, side, radius, &out) == 0,
          "null samples");
}

void testFaceDrag() {
    rad_face_drag drag{};
    // Looking straight at a top face: no projected direction, screen-down.
    check(rad_face_drag_init_v1(&drag, 1, 2, 0, 0, 0, 0, 1, 0, 0, 1, 100, 100, 10) == 1,
          "face drag init");
    check(drag.front_facing == 1, "top face should be front facing");
    const double unit = 0.415 * 100.0 / 10.0;  // 4.15 px/mm
    check(std::abs(rad_face_drag_distance_v1(drag, 0, -unit * 5) - 5) < 1e-9,
          "top face +5");
    check(std::abs(rad_face_drag_distance_v1(drag, 0, unit * 5) + 5) < 1e-9,
          "top face -5");
    check(rad_face_drag_distance_v1(drag, 0, -2) == 0, "below 3 px threshold");
    check(std::abs(rad_face_drag_distance_v1(drag, 0, -unit * 5.01) - 5.0) < 1e-9,
          "rounding to 0.1 mm");

    // Side face with moved camera scale: projected normal is -X.
    check(rad_face_drag_init_v1(&drag, 1, 2, 0, 0, -1, 0, 0, 0, 0, 1.5, 100, 100, 10) == 1,
          "side face init");
    check(drag.front_facing == 0, "side face not front facing");
    check(drag.axis_x == -1 && drag.axis_y == 0, "side face axis");
    const double sideUnit = 0.415 * 100.0 / 10.0 * 1.5;  // 6.225 px/mm
    check(std::abs(rad_face_drag_distance_v1(drag, -sideUnit * 4, 0) - 4) < 1e-9,
          "side face 4 mm");
    check(rad_face_drag_distance_v1(drag, 0, sideUnit * 10) == 0,
          "perpendicular drag is zero");

    rad_face_drag bad{};
    check(rad_face_drag_init_v1(&bad, 1, 2, 0, 0, 0, 0, 1, 0, 0, 1, 100, 100, 0) == 0,
          "zero radius rejected");
    check(rad_face_drag_init_v1(&bad, 1, 2, 0, 0, NAN, 0, 1, 0, 0, 1, 100, 100, 10) == 0,
          "NaN normal rejected");
    check(rad_face_drag_distance_v1({}, 0, -100) == 0, "invalid drag distance");
}

} // namespace

int main() try {
    testSelectionTap();
    testNearestPick();
    testFaceDrag();
    std::cout << "PASS 3D selection policy\n";
    std::cout << "PASS push-pull projection and rounding\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAIL " << error.what() << '\n';
    return 1;
}
