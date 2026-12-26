#pragma once
// The PC version's camera: looking along (1, 1), 55 degrees down, 1600 uu from the hero.
#include "gte.hpp"

namespace psx {

/// World to camera for (x, up, y), the order the models use; 4096 = 1.
constexpr int Camera[3][3] = {{-2896, 0, 2896}, {-2373, -2349, -2373}, {1661, -3355, 1661}};
constexpr int CameraDistance = 1600;
/// Towards the light, in the same order: above, a little to the left of the camera.
constexpr int Light[3] = {-1200, 3750, -1100};

/// For points given as (x, y, up) from the hero.
inline void setWorldCamera() {
    gte::setCamera({{{Camera[0][0], Camera[0][2], Camera[0][1]}, {Camera[1][0], Camera[1][2], Camera[1][1]}, {Camera[2][0], Camera[2][2], Camera[2][1]}}}, 0, 0, CameraDistance);
}

} // namespace psx
