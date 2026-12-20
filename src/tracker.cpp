// SPDX-License-Identifier: GPL-3.0-or-later
#include "tracker.h"

#include <windows.h>
#include <cmath>
#include <cstdio>

namespace nebula {
namespace {

bool finiteQuat(const Quat& q) {
    return std::isfinite(q.w) && std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z);
}

std::wstring win32Error(const wchar_t* what) {
    DWORD code = GetLastError();
    wchar_t buf[256]{};
    swprintf(buf, 256, L"%s (Win32 error %lu)", what, (unsigned long)code);
    return buf;
}

} // namespace

AirSensor::~AirSensor() {
    // Do not call StopConnection(): it may block forever on a disconnected USB
    // device. If it has started, also avoid FreeLibrary while its reader
    // threads are still alive; process exit reclaims both. If it never started,
    // releasing the libraries is safe.
    if (!started_) unload();
}

void AirSensor::unload() {
    if (airModule_) {
        FreeLibrary(airModule_);
        airModule_ = nullptr;
    }
    if (hidModule_) {
        FreeLibrary(hidModule_);
        hidModule_ = nullptr;
    }
    startConnection_ = nullptr;
    stopConnection_ = nullptr;
    getEuler_ = nullptr;
    getQuaternion_ = nullptr;
    hidEnumerate_ = nullptr;
    hidFreeEnumeration_ = nullptr;
    started_ = false;
}

void AirSensor::setError(const std::wstring& e) { error_ = e; }

bool AirSensor::probe(std::wstring* error) {
    if (airModule_ && hidModule_) return true;
    unload();

    hidModule_ = LoadLibraryW(L"hidapi.dll");
    if (!hidModule_) {
        setError(L"hidapi.dll was not found next to the executable. Copy it from PhoenixHeadTracker/bin/x64/Release.");
        if (error) *error = error_;
        return false;
    }
    airModule_ = LoadLibraryW(L"AirAPI_Windows.dll");
    if (!airModule_) {
        setError(win32Error(L"AirAPI_Windows.dll could not be loaded"));
        if (error) *error = error_;
        unload();
        return false;
    }

    startConnection_ = (StartConnectionFn)GetProcAddress(airModule_, "StartConnection");
    stopConnection_ = (StopConnectionFn)GetProcAddress(airModule_, "StopConnection");
    getEuler_ = (GetEulerFn)GetProcAddress(airModule_, "GetEuler");
    getQuaternion_ = (GetQuaternionFn)GetProcAddress(airModule_, "GetQuaternion");
    hidEnumerate_ = (HidEnumerateFn)GetProcAddress(hidModule_, "hid_enumerate");
    hidFreeEnumeration_ = (HidFreeEnumerationFn)GetProcAddress(hidModule_, "hid_free_enumeration");
    if (!startConnection_ || !getEuler_ || !hidEnumerate_ || !hidFreeEnumeration_) {
        setError(L"AirAPI_Windows.dll does not export the expected sensor interface (StartConnection/GetEuler).");
        if (error) *error = error_;
        unload();
        return false;
    }
    return true;
}

bool AirSensor::isHidPresent() {
    if (!probe()) return false;
    void* list = hidEnumerate_(0x3318, 0);
    if (!list) return false;
    hidFreeEnumeration_(list);
    return true;
}

bool AirSensor::start(std::wstring* error) {
    if (started_) return true;
    if (!probe()) {
        if (error) *error = error_;
        return false;
    }
    // The unmodified library crashes when StartConnection() enumerates no
    // device, so guard the call with a HID presence check.
    if (!isHidPresent()) {
        setError(L"No XREAL glasses found (USB VID 3318). Connect glasses directly over USB-C DisplayPort Alt Mode.");
        if (error) *error = error_;
        return false;
    }
    const int rc = startConnection_();
    if (rc != 1) {
        setError(L"StartConnection() did not report a connected XREAL sensor.");
        if (error) *error = error_;
        return false;
    }
    started_ = true;
    error_.clear();
    return true;
}

SensorFrame AirSensor::read() const {
    SensorFrame f;
    if (!started_ || !getEuler_) return f;

    if (getQuaternion_) {
        const float* p = getQuaternion_();
        if (p) {
            Quat q{p[0], p[1], p[2], p[3]};
            const float len = q.length();
            if (len > 0.5f && std::isfinite(len) && finiteQuat(q)) {
                f.quat = q.normalized();
                f.valid = true;
            }
        }
    }

    const float* e = getEuler_();
    if (e) {
        // The DLL bundled with PhoenixHeadTracker returns [pitch, roll, yaw] in
        // degrees (FusionEuler is stored as [roll, pitch, yaw], but GetEuler
        // explicitly copies pitch, roll, yaw).
        f.pitchDeg = e[0];
        f.rollDeg = e[1];
        f.yawDeg = e[2];
        if (!f.valid && std::isfinite(e[0]) && std::isfinite(e[1]) && std::isfinite(e[2])) {
            f.quat = Quat::fromEuler(degToRad(f.pitchDeg), degToRad(f.yawDeg), degToRad(f.rollDeg));
            f.valid = true;
        }
    }
    if (f.valid) {
        // Derive consistent debug angles from the quaternion when available.
        const Quat& q = f.quat;
        f.rollDeg = radToDeg(std::atan2(2.0f * (q.w * q.x + q.y * q.z), 1.0f - 2.0f * (q.x * q.x + q.y * q.y)));
        f.pitchDeg = radToDeg(std::asin(clampf(2.0f * (q.w * q.y - q.z * q.x), -1.0f, 1.0f)));
        f.yawDeg = radToDeg(std::atan2(2.0f * (q.w * q.z + q.x * q.y), 1.0f - 2.0f * (q.y * q.y + q.z * q.z)));
    }
    return f;
}

TrackerMode resolveTrackerMode(TrackerMode requested, bool hidPresent) {
    if (requested == TrackerMode::Simulator) return TrackerMode::Simulator;
    if (requested == TrackerMode::AirApi) return TrackerMode::AirApi;
    return hidPresent ? TrackerMode::AirApi : TrackerMode::Simulator;
}

Quat airSensorCameraQuat(const Quat& relativeOrientation) {
    const Quat a = sensorToWorldQuat();
    return (a * relativeOrientation.normalized() * a.conjugate()).normalized();
}

Vec3 rotationVectorFromQuat(const Quat& qIn) {
    Quat q = qIn.normalized();
    if (q.w < 0.0f) q = {-q.w, -q.x, -q.y, -q.z};
    const float vlen = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z);
    if (vlen < 1e-7f) {
        return {2.0f * q.x, 2.0f * q.y, 2.0f * q.z};
    }
    const float angle = 2.0f * std::atan2(vlen, q.w);
    const float scale = angle / vlen;
    return {q.x * scale, q.y * scale, q.z * scale};
}

Quat removeBodyDrift(const Quat& delta, const Vec3& biasRadPerSec, float dtSeconds) {
    const float magnitude = biasRadPerSec.length();
    if (magnitude < 1e-8f || dtSeconds <= 0.0f) return delta.normalized();
    const Quat correction = Quat::fromAxisAngle(biasRadPerSec / magnitude, -magnitude * dtSeconds);
    return (delta * correction).normalized();
}

void DriftEstimator::reset() {
    rotationSum_ = {};
    elapsedSeconds_ = 0.0;
    maxRateRadPerSec_ = 0.0f;
    sampleCount_ = 0;
}

void DriftEstimator::addSample(const Quat& previous, const Quat& current, float dtSeconds) {
    if (dtSeconds <= 1e-5f) return;
    const Quat delta = (previous.conjugate() * current).normalized();
    const Vec3 rotation = rotationVectorFromQuat(delta);
    rotationSum_ += rotation;
    elapsedSeconds_ += dtSeconds;
    const float rate = rotation.length() / dtSeconds;
    maxRateRadPerSec_ = std::max(maxRateRadPerSec_, rate);
    ++sampleCount_;
}

Vec3 DriftEstimator::biasRadPerSec() const {
    if (elapsedSeconds_ <= 0.0 || sampleCount_ == 0) return {};
    return rotationSum_ / (float)elapsedSeconds_;
}

} // namespace nebula
