// SPDX-License-Identifier: MIT-0
// Vectors and turns, with the engine's conventions: centimetres, degrees, x forward, y right, z up.
//   using namespace keel::math;
//   auto above = keel::location(door) + rotate({0, 0, 50}, keel::rotation(door));
// The operators live in keel::math and not in keel, so a mod with operators of its own is not surprised by them.
// Nothing here talks to the game: it can be used on any thread and in tests.
#pragma once
#include <keel/keel.hpp>

namespace keel::math {
inline constexpr double PI = 3.14159265358979323846;
inline constexpr double RAD = PI / 180; // radians = degrees * RAD

inline constexpr Vector operator+(Vector a, Vector b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline constexpr Vector operator-(Vector a, Vector b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline constexpr Vector operator-(Vector a) { return {-a.x, -a.y, -a.z}; }
inline constexpr Vector operator*(Vector a, double k) { return {a.x * k, a.y * k, a.z * k}; }
inline constexpr Vector operator*(double k, Vector a) { return a * k; }
inline constexpr Vector operator/(Vector a, double k) { return {a.x / k, a.y / k, a.z / k}; }
inline constexpr Vector& operator+=(Vector& a, Vector b) { return a = a + b; }
inline constexpr Vector& operator-=(Vector& a, Vector b) { return a = a - b; }

inline constexpr double dot(Vector a, Vector b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
// As the engine has it: cross(x axis, y axis) is the z axis.
inline constexpr Vector cross(Vector a, Vector b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double length(Vector v) { return std::sqrt(dot(v, v)); }
inline double distance(Vector a, Vector b) { return length(a - b); }
// The same direction, 1 long. Something without a direction stays zero.
inline Vector normal(Vector v) {
    double l = length(v);
    return l > 1e-12 ? v / l : Vector{};
}

// k = 0 gives a, k = 1 gives b.
inline constexpr double lerp(double a, double b, double k) { return a + (b - a) * k; }
inline constexpr Vector lerp(Vector a, Vector b, double k) { return a + (b - a) * k; }
// 0..1 to 0..1 with a gentle start and end, for doors, drawers and cameras. Outside of 0..1 it stays at the ends.
inline constexpr double smooth(double k) {
    k = k < 0 ? 0 : k > 1 ? 1 : k;
    return k * k * (3 - 2 * k);
}
// Goes from now towards goal by at most step: x = approach(x, 1, dt / 0.5) takes half a second from 0 to 1.
inline constexpr double approach(double now, double goal, double step) {
    return goal > now ? (now + step < goal ? now + step : goal) : (now - step > goal ? now - step : goal);
}

// Brings degrees into -180..180. The short way from a to b is wrap_angle(b - a).
inline double wrap_angle(double degrees) { return std::remainder(degrees, 360.0); }
// Every part of the turn the short way round.
inline Rotator lerp(Rotator a, Rotator b, double k) {
    return {a.pitch + wrap_angle(b.pitch - a.pitch) * k, a.yaw + wrap_angle(b.yaw - a.yaw) * k,
        a.roll + wrap_angle(b.roll - a.roll) * k};
}

namespace detail {
struct Axes { // where a turn takes the x, y and z axis
    Vector x, y, z;
};
inline Axes axes(Rotator r) {
    double cp = std::cos(r.pitch * RAD), sp = std::sin(r.pitch * RAD), cy = std::cos(r.yaw * RAD),
           sy = std::sin(r.yaw * RAD), cr = std::cos(r.roll * RAD), sr = std::sin(r.roll * RAD);
    return {{cp * cy, cp * sy, sp}, {sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, -sr * cp},
        {-(cr * sp * cy + sr * sy), sr * cy - cr * sp * sy, cr * cp}};
}
} // namespace detail
// From an object's own directions to the world's: roll is applied first, then pitch, then yaw.
inline Vector rotate(Vector v, Rotator r) {
    auto a = detail::axes(r);
    return a.x * v.x + a.y * v.y + a.z * v.z;
}
// And back: unrotate(point - location(door), rotation(door)) is the point as the door sees it.
inline Vector unrotate(Vector v, Rotator r) {
    auto a = detail::axes(r);
    return {dot(v, a.x), dot(v, a.y), dot(v, a.z)};
}
inline Vector forward(Rotator r) { return detail::axes(r).x; }
inline Vector right(Rotator r) { return detail::axes(r).y; }
inline Vector up(Rotator r) { return detail::axes(r).z; }
// The turn that looks from one point at another, without roll.
inline Rotator look_at(Vector from, Vector to) {
    Vector d = to - from;
    return {std::atan2(d.z, std::hypot(d.x, d.y)) / RAD, std::atan2(d.y, d.x) / RAD, 0};
}

// The engine's FTransform from the parts one thinks in.
inline Transform transform(Vector pos, Rotator r = {}, Vector scale = {1, 1, 1}) {
    double k = RAD / 2, sp = std::sin(r.pitch * k), cp = std::cos(r.pitch * k), sy = std::sin(r.yaw * k),
           cy = std::cos(r.yaw * k), sr = std::sin(r.roll * k), cr = std::cos(r.roll * k);
    Transform t(pos, 0, scale);
    t.quat[0] = cr * sp * sy - sr * cp * cy;
    t.quat[1] = -cr * sp * cy - sr * cp * sy;
    t.quat[2] = cr * cp * sy - sr * sp * cy;
    t.quat[3] = cr * cp * cy + sr * sp * sy;
    return t;
}
// Where a point of something ends up in the world: scale, then turn, then move.
inline Vector apply(const Transform& t, Vector p) {
    Vector v{p.x * t.scale.x, p.y * t.scale.y, p.z * t.scale.z}, q{t.quat[0], t.quat[1], t.quat[2]};
    Vector c = cross(q, v) * 2;
    return t.pos + v + c * t.quat[3] + cross(q, c);
}
// At pos, turned about any axis: levers, wheels, hinges that are not upright. Seen along the axis, x turns towards y
// for {0, 0, 1}, y towards z for {1, 0, 0} and z towards x for {0, 1, 0}.
inline Transform turn_about(Vector pos, Vector axis, double degrees) {
    Vector n = normal(axis) * std::sin(degrees * RAD / 2);
    Transform t(pos);
    t.quat[0] = n.x;
    t.quat[1] = n.y;
    t.quat[2] = n.z;
    t.quat[3] = std::cos(degrees * RAD / 2);
    return t;
}
// Stretches a part from one point to another: ropes, pipes, beams. The part is modelled hanging straight down from its
// origin, `modelled` cm long.
inline Transform between(Vector from, Vector to, double modelled = 100) {
    double l = distance(from, to);
    Vector d = normal(to - from);
    Transform t(from, 0, {1, 1, (std::max)(l, 0.01) / modelled});
    if (l < 1e-9) return t;
    // the shortest turn that takes (0, 0, -1) to d; straight up is half a turn about any level axis
    double w = 1 - d.z, n = std::sqrt(d.x * d.x + d.y * d.y + w * w);
    if (n < 1e-9)
        t.quat[0] = 1, t.quat[3] = 0;
    else
        t.quat[0] = d.y / n, t.quat[1] = -d.x / n, t.quat[2] = 0, t.quat[3] = w / n;
    return t;
}
} // namespace keel::math
