// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "math.h"
#include "settings.h"

#include <windows.h>
#include <string>

namespace nebula {

struct SensorFrame {
    bool valid = false;
    Quat quat;                // Fusion orientation (w, x, y, z), body -> Fusion earth frame
    float rollDeg = 0.0f;
    float pitchDeg = 0.0f;
    float yawDeg = 0.0f;
};

// Compatible wrapper around the AirAPI_Windows.dll shipped with
// PhoenixHeadTracker. It pre-flights the USB HID device before calling
// StartConnection() because the original DLL dereferences a null enumeration
// result when glasses are absent. StopConnection() is intentionally not called
// during normal use: the bundled DLL can wait forever for its reader thread.
class AirSensor {
public:
    AirSensor() = default;
    ~AirSensor();
    AirSensor(const AirSensor&) = delete;
    AirSensor& operator=(const AirSensor&) = delete;

    // Loads AirAPI_Windows.dll and hidapi.dll, then reports whether an XREAL USB
    // device (VID 0x3318) is attached.
    bool probe(std::wstring* error = nullptr);
    bool isHidPresent();

    // Starts the sensor threads. Safe to call repeatedly; returns true if the
    // API is already connected.
    bool start(std::wstring* error = nullptr);
    bool isStarted() const { return started_; }

    // Polls the latest orientation. Never sleeps.
    SensorFrame read() const;

    const std::wstring& error() const { return error_; }

private:
    using StartConnectionFn = int (*)();
    using StopConnectionFn = int (*)();
    using GetEulerFn = float* (*)();
    using GetQuaternionFn = float* (*)();
    using HidEnumerateFn = void* (*)(unsigned short, unsigned short);
    using HidFreeEnumerationFn = void (*)(void*);

    void unload();
    void setError(const std::wstring& e);

    HMODULE airModule_ = nullptr;
    HMODULE hidModule_ = nullptr;
    StartConnectionFn startConnection_ = nullptr;
    StopConnectionFn stopConnection_ = nullptr;
    GetEulerFn getEuler_ = nullptr;
    GetQuaternionFn getQuaternion_ = nullptr;
    HidEnumerateFn hidEnumerate_ = nullptr;
    HidFreeEnumerationFn hidFreeEnumeration_ = nullptr;
    bool started_ = false;
    std::wstring error_;
};

// Tracker mode resolution and sensor-space to render-space conversion.
TrackerMode resolveTrackerMode(TrackerMode requested, bool hidPresent);
Quat airSensorCameraQuat(const Quat& relativeOrientation);

// Rotation vector (axis * angle in radians) of a unit quaternion. The shortest
// arc is used so that q and -q give the same result.
Vec3 rotationVectorFromQuat(const Quat& q);

// Remove a constant body-frame gyro bias from an incremental sensor rotation.
// biasRadPerSec is expressed in the IMU body axes and dtSeconds covers the
// interval between the two sensor samples.
Quat removeBodyDrift(const Quat& delta, const Vec3& biasRadPerSec, float dtSeconds);

// Running estimate of a constant gyro bias from consecutive stationary sensor
// orientations. Samples are expected to be raw AirAPI quaternions.
class DriftEstimator {
public:
    void reset();
    void addSample(const Quat& previous, const Quat& current, float dtSeconds);

    Vec3 biasRadPerSec() const;
    float elapsedSeconds() const { return (float)elapsedSeconds_; }
    float maxRateRadPerSec() const { return maxRateRadPerSec_; }
    int sampleCount() const { return sampleCount_; }

private:
    Vec3 rotationSum_{};
    double elapsedSeconds_ = 0.0;
    float maxRateRadPerSec_ = 0.0f;
    int sampleCount_ = 0;
};

} // namespace nebula
