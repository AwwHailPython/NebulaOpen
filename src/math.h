// SPDX-License-Identifier: GPL-3.0-or-later
// Nebula for Windows (open-source recreation) - math utilities
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace nebula {

constexpr float kPi = 3.14159265358979323846f;
inline float degToRad(float d) { return d * (kPi / 180.0f); }
inline float radToDeg(float r) { return r * (180.0f / kPi); }
inline float clampf(float v, float lo, float hi) { return std::max(lo, std::min(v, hi)); }

struct Vec2 {
    float x = 0.0f, y = 0.0f;
};

struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    Vec3() = default;
    Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    Vec3 operator/(float s) const { return {x / s, y / s, z / s}; }
    Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    Vec3 operator-() const { return {-x, -y, -z}; }
    float length() const { return std::sqrt(x * x + y * y + z * z); }
    float lengthSq() const { return x * x + y * y + z * z; }
    Vec3 normalized() const {
        const float l = length();
        return l > 1e-8f ? Vec3{x / l, y / l, z / l} : Vec3{};
    }
};

inline float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

// Quaternion in w, x, y, z order. Represents a rotation from local space to parent space.
struct Quat {
    float w = 1.0f, x = 0.0f, y = 0.0f, z = 0.0f;

    Quat() = default;
    Quat(float w_, float x_, float y_, float z_) : w(w_), x(x_), y(y_), z(z_) {}

    static Quat identity() { return {}; }

    static Quat fromAxisAngle(const Vec3& axis, float radians) {
        const Vec3 n = axis.normalized();
        const float half = radians * 0.5f;
        const float s = std::sin(half);
        return {std::cos(half), n.x * s, n.y * s, n.z * s};
    }

    static Quat fromEuler(float pitchRad, float yawRad, float rollRad) {
        const float cp = std::cos(pitchRad * 0.5f), sp = std::sin(pitchRad * 0.5f);
        const float cy = std::cos(yawRad * 0.5f), sy = std::sin(yawRad * 0.5f);
        const float cr = std::cos(rollRad * 0.5f), sr = std::sin(rollRad * 0.5f);
        return {cr * cp * cy + sr * sp * sy,
                sr * cp * cy - cr * sp * sy,
                cr * sp * cy + sr * cp * sy,
                cr * cp * sy - sr * sp * cy};
    }

    static Quat fromMatrix(const float m[9]) {
        // Row-major 3x3 rotation matrix.
        const float trace = m[0] + m[4] + m[8];
        Quat q;
        if (trace > 0.0f) {
            const float s = std::sqrt(trace + 1.0f) * 2.0f;
            q.w = 0.25f * s;
            q.x = (m[7] - m[5]) / s;
            q.y = (m[2] - m[6]) / s;
            q.z = (m[3] - m[1]) / s;
        } else if (m[0] > m[4] && m[0] > m[8]) {
            const float s = std::sqrt(1.0f + m[0] - m[4] - m[8]) * 2.0f;
            q.w = (m[7] - m[5]) / s;
            q.x = 0.25f * s;
            q.y = (m[1] + m[3]) / s;
            q.z = (m[2] + m[6]) / s;
        } else if (m[4] > m[8]) {
            const float s = std::sqrt(1.0f + m[4] - m[0] - m[8]) * 2.0f;
            q.w = (m[2] - m[6]) / s;
            q.x = (m[1] + m[3]) / s;
            q.y = 0.25f * s;
            q.z = (m[5] + m[7]) / s;
        } else {
            const float s = std::sqrt(1.0f + m[8] - m[0] - m[4]) * 2.0f;
            q.w = (m[3] - m[1]) / s;
            q.x = (m[2] + m[6]) / s;
            q.y = (m[5] + m[7]) / s;
            q.z = 0.25f * s;
        }
        return q.normalized();
    }

    Quat operator*(const Quat& b) const {
        return {w * b.w - x * b.x - y * b.y - z * b.z,
                w * b.x + x * b.w + y * b.z - z * b.y,
                w * b.y - x * b.z + y * b.w + z * b.x,
                w * b.z + x * b.y - y * b.x + z * b.w};
    }

    Quat conjugate() const { return {w, -x, -y, -z}; }
    float length() const { return std::sqrt(w * w + x * x + y * y + z * z); }
    Quat normalized() const {
        const float l = length();
        if (l < 1e-8f) return identity();
        const float inv = 1.0f / l;
        return {w * inv, x * inv, y * inv, z * inv};
    }

    Vec3 rotate(const Vec3& v) const {
        const Quat q = normalized();
        const Quat p{0.0f, v.x, v.y, v.z};
        const Quat r = q * p * q.conjugate();
        return {r.x, r.y, r.z};
    }

    static float dot(const Quat& a, const Quat& b) { return a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z; }

    static Quat slerp(const Quat& a, Quat b, float t) {
        t = clampf(t, 0.0f, 1.0f);
        float d = dot(a, b);
        if (d < 0.0f) {
            b = {-b.w, -b.x, -b.y, -b.z};
            d = -d;
        }
        if (d > 0.9995f) {
            return Quat{a.w + (b.w - a.w) * t, a.x + (b.x - a.x) * t,
                        a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t}.normalized();
        }
        const float theta = std::acos(clampf(d, -1.0f, 1.0f));
        const float s = std::sin(theta);
        const float wa = std::sin((1.0f - t) * theta) / s;
        const float wb = std::sin(t * theta) / s;
        return Quat{a.w * wa + b.w * wb, a.x * wa + b.x * wb,
                    a.y * wa + b.y * wb, a.z * wa + b.z * wb}.normalized();
    }
};

struct Mat4 {
    // Row-major storage. Column vectors are multiplied on the right: v' = M * v.
    float m[16] = {1, 0, 0, 0,
                   0, 1, 0, 0,
                   0, 0, 1, 0,
                   0, 0, 0, 1};

    static Mat4 identity() { return {}; }

    static Mat4 translation(const Vec3& t) {
        Mat4 r;
        r.m[3] = t.x;
        r.m[7] = t.y;
        r.m[11] = t.z;
        return r;
    }

    static Mat4 fromQuat(const Quat& q) {
        const float w = q.w, x = q.x, y = q.y, z = q.z;
        Mat4 r;
        r.m[0] = 1.0f - 2.0f * (y * y + z * z);
        r.m[1] = 2.0f * (x * y - w * z);
        r.m[2] = 2.0f * (x * z + w * y);
        r.m[3] = 0.0f;
        r.m[4] = 2.0f * (x * y + w * z);
        r.m[5] = 1.0f - 2.0f * (x * x + z * z);
        r.m[6] = 2.0f * (y * z - w * x);
        r.m[7] = 0.0f;
        r.m[8] = 2.0f * (x * z - w * y);
        r.m[9] = 2.0f * (y * z + w * x);
        r.m[10] = 1.0f - 2.0f * (x * x + y * y);
        r.m[11] = 0.0f;
        r.m[12] = r.m[13] = r.m[14] = 0.0f;
        r.m[15] = 1.0f;
        return r;
    }

    static Mat4 multiply(const Mat4& a, const Mat4& b) {
        Mat4 r;
        for (int row = 0; row < 4; ++row) {
            for (int col = 0; col < 4; ++col) {
                float v = 0.0f;
                for (int k = 0; k < 4; ++k) v += a.m[row * 4 + k] * b.m[k * 4 + col];
                r.m[row * 4 + col] = v;
            }
        }
        return r;
    }

    static Mat4 rotationY(float radians) {
        const float c = std::cos(radians), s = std::sin(radians);
        Mat4 r;
        r.m[0] = c; r.m[2] = s;
        r.m[8] = -s; r.m[10] = c;
        return r;
    }

    static Mat4 rotationX(float radians) {
        const float c = std::cos(radians), s = std::sin(radians);
        Mat4 r;
        r.m[5] = c; r.m[6] = -s;
        r.m[9] = s; r.m[10] = c;
        return r;
    }

    static Mat4 rotationZ(float radians) {
        const float c = std::cos(radians), s = std::sin(radians);
        Mat4 r;
        r.m[0] = c; r.m[1] = -s;
        r.m[4] = s; r.m[5] = c;
        return r;
    }

    static Mat4 perspective(float fovYRadians, float aspect, float nearZ, float farZ) {
        const float f = 1.0f / std::tan(fovYRadians * 0.5f);
        Mat4 r;
        for (float& v : r.m) v = 0.0f;
        r.m[0] = f / aspect;
        r.m[5] = f;
        r.m[10] = farZ / (nearZ - farZ);
        r.m[11] = (farZ * nearZ) / (nearZ - farZ);
        r.m[14] = -1.0f;
        return r;
    }

    static Mat4 perspectiveFovX(float fovXRadians, float aspect, float nearZ, float farZ) {
        const float tanHalfX = std::tan(fovXRadians * 0.5f);
        const float fovY = 2.0f * std::atan(tanHalfX / aspect);
        return perspective(fovY, aspect, nearZ, farZ);
    }

    static Mat4 ortho(float left, float right, float bottom, float top, float nearZ, float farZ) {
        Mat4 r;
        for (float& v : r.m) v = 0.0f;
        r.m[0] = 2.0f / (right - left);
        r.m[5] = 2.0f / (top - bottom);
        r.m[10] = 1.0f / (nearZ - farZ);
        r.m[12] = (left + right) / (left - right);
        r.m[13] = (top + bottom) / (bottom - top);
        r.m[14] = nearZ / (nearZ - farZ);
        r.m[15] = 1.0f;
        return r;
    }

    static Mat4 viewFromCamera(const Quat& cameraOrientation, const Vec3& eyeLocal) {
        // Camera orientation maps camera-local axes to world. eye offset is expressed
        // in camera-local coordinates (left/right eye), then rotation is applied.
        const Mat4 rot = fromQuat(cameraOrientation.conjugate());
        return multiply(translation(-eyeLocal), rot);
    }
};

// The AirAPI quaternion is expressed in the glasses' IMU frame. On the target
// device that frame is right-handed with +X pointing to the wearer's left, +Y
// pointing backwards (opposite the viewing direction) and +Z up. Our render
// frame uses +X right, +Y up, -Z forward. Mapping the former to the latter
// requires flipping sensor X/Y relative to the usual (+X right, +Y forward)
// convention: this is a -90 degree rotation about X followed by a 180 degree
// rotation about sensor Z (the Z turn fixes the sign of pitch and roll while
// leaving yaw unchanged).
inline Quat sensorToWorldQuat() {
    const Quat toWorld = Quat::fromAxisAngle({1, 0, 0}, -kPi * 0.5f);
    const Quat flipPitchRoll = Quat::fromAxisAngle({0, 0, 1}, kPi);
    return (toWorld * flipPitchRoll).normalized();
}

// Camera orientation for the software simulator. yaw is positive to the left,
// pitch is positive upwards and roll is positive when the right ear drops.
inline Quat simulatorCameraQuat(float yawDeg, float pitchDeg, float rollDeg) {
    const Quat qYaw = Quat::fromAxisAngle({0, 1, 0}, degToRad(yawDeg));
    const Quat qPitch = Quat::fromAxisAngle({1, 0, 0}, degToRad(pitchDeg));
    const Quat qRoll = Quat::fromAxisAngle({0, 0, 1}, degToRad(-rollDeg));
    return (qYaw * qPitch * qRoll).normalized();
}

struct CameraEuler {
    float yawDeg = 0.0f;
    float pitchDeg = 0.0f;
    float rollDeg = 0.0f;
};

// Inverse of simulatorCameraQuat's YXZ composition: q = Ry(yaw) * Rx(pitch) * Rz(-roll).
// Returned angles use the same sign conventions (yaw left, pitch up, roll right).
inline CameraEuler cameraEulerFromQuat(const Quat& orientation) {
    const Mat4 m = Mat4::fromQuat(orientation.normalized());
    const float sinPitch = clampf(-m.m[6], -1.0f, 1.0f);
    const float pitch = std::asin(sinPitch);
    const float yaw = std::atan2(m.m[2], m.m[10]);
    const float roll = std::atan2(-m.m[4], m.m[5]);
    return {radToDeg(yaw), radToDeg(pitch), radToDeg(roll)};
}

// Apply independent yaw/pitch/roll sensitivity gains to a camera orientation.
// Angles are measured in the same YXZ convention used by the simulator and
// cameraEulerFromQuat, then rebuilt with the same convention. Pitch is
// limited to +/-89 degrees so looking nearly straight up/down cannot flip the
// view or introduce gimbal-lock artifacts.
inline Quat cameraQuatWithGains(const Quat& orientation, float yawGain, float pitchGain, float rollGain) {
    if (std::fabs(yawGain - 1.0f) < 1e-6f && std::fabs(pitchGain - 1.0f) < 1e-6f &&
        std::fabs(rollGain - 1.0f) < 1e-6f) {
        return orientation.normalized();
    }
    const CameraEuler e = cameraEulerFromQuat(orientation);
    float yaw = e.yawDeg * yawGain;
    yaw = std::fmod(yaw + 180.0f, 360.0f);
    if (yaw < 0.0f) yaw += 360.0f;
    yaw -= 180.0f;
    const float pitch = clampf(e.pitchDeg * pitchGain, -89.0f, 89.0f);
    const float roll = clampf(e.rollDeg * rollGain, -180.0f, 180.0f);
    return simulatorCameraQuat(yaw, pitch, roll);
}

// Critically damped-looking exponential smoothing on SO(3). A larger
// timeConstant makes the view more stable at the cost of extra follow lag.
inline Quat smoothOrientation(const Quat& current, const Quat& target, float dtSeconds, float timeConstant) {
    if (dtSeconds <= 0.0f) return current.normalized();
    const float tau = std::max(timeConstant, 1e-4f);
    const float alpha = 1.0f - std::exp(-dtSeconds / tau);
    return Quat::slerp(current.normalized(), target.normalized(), alpha);
}

} // namespace nebula
