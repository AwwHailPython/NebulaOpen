// SPDX-License-Identifier: GPL-3.0-or-later
// Verifies the IMU-to-camera axis mapping and sensitivity decomposition without
// requiring glasses. Build with: cmake --build NebulaWindows/build --target tracking_math_test
#include "math.h"
#include "tracker.h"

#include <cmath>
#include <cstdio>

using namespace nebula;

namespace {

int gFailures = 0;

void check(bool condition, const char* what) {
    if (!condition) {
        std::printf("FAIL: %s\n", what);
        ++gFailures;
    }
}

bool nearValue(float a, float b, float tolerance = 0.08f) {
    return std::fabs(a - b) <= tolerance;
}

void checkEuler(const Quat& camera, float yaw, float pitch, float roll, const char* label) {
    const CameraEuler e = cameraEulerFromQuat(camera);
    if (!nearValue(e.yawDeg, yaw) || !nearValue(e.pitchDeg, pitch) || !nearValue(e.rollDeg, roll)) {
        std::printf("FAIL: %s -> yaw=%.3f pitch=%.3f roll=%.3f, expected %.3f/%.3f/%.3f\n", label,
                    e.yawDeg, e.pitchDeg, e.rollDeg, yaw, pitch, roll);
        ++gFailures;
    }
}

void checkVec(const Vec3& a, const Vec3& b, float tolerance, const char* label) {
    if ((a - b).length() > tolerance) {
        std::printf("FAIL: %s -> (%.5f, %.5f, %.5f), expected (%.5f, %.5f, %.5f)\n", label,
                    a.x, a.y, a.z, b.x, b.y, b.z);
        ++gFailures;
    }
}

} // namespace

int main() {
    // AirAPI's IMU frame on this hardware is +X left, +Y backward, +Z up.
    // A head nod up is a negative rotation about sensor X and must raise the
    // camera (positive pitch) without producing any roll.
    checkEuler(airSensorCameraQuat(Quat::fromAxisAngle({1, 0, 0}, degToRad(-20.0f))),
               0.0f, 20.0f, 0.0f, "head up -> camera pitch up");
    checkEuler(airSensorCameraQuat(Quat::fromAxisAngle({1, 0, 0}, degToRad(20.0f))),
               0.0f, -20.0f, 0.0f, "head down -> camera pitch down");
    // A left turn is a positive rotation about sensor Z (up).
    checkEuler(airSensorCameraQuat(Quat::fromAxisAngle({0, 0, 1}, degToRad(30.0f))),
               30.0f, 0.0f, 0.0f, "head left -> camera yaw left");
    // A roll to the wearer's right is a negative rotation about sensor Y (back).
    checkEuler(airSensorCameraQuat(Quat::fromAxisAngle({0, 1, 0}, degToRad(-12.0f))),
               0.0f, 0.0f, 12.0f, "head roll right -> camera roll right");
    checkEuler(airSensorCameraQuat(Quat::fromAxisAngle({0, 1, 0}, degToRad(12.0f))),
               0.0f, 0.0f, -12.0f, "head roll left -> camera roll left");

    checkEuler(simulatorCameraQuat(25.0f, -18.0f, 9.0f), 25.0f, -18.0f, 9.0f,
               "simulator Euler round trip");

    const Quat base = simulatorCameraQuat(20.0f, 10.0f, 5.0f);
    checkEuler(cameraQuatWithGains(base, 2.0f, 0.5f, 0.0f), 40.0f, 5.0f, 0.0f,
               "per-axis gains");
    checkEuler(cameraQuatWithGains(simulatorCameraQuat(0.0f, 50.0f, 0.0f), 1.0f, 3.0f, 1.0f),
               0.0f, 89.0f, 0.0f, "pitch clamp");
    checkEuler(cameraQuatWithGains(base, 1.0f, 1.0f, 1.0f), 20.0f, 10.0f, 5.0f,
               "unit gain identity");

    // A nod must remain roll-free even when the other two axes are amplified.
    const Quat nodUp = airSensorCameraQuat(Quat::fromAxisAngle({1, 0, 0}, degToRad(-20.0f)));
    checkEuler(cameraQuatWithGains(nodUp, 2.0f, 2.0f, 3.0f), 0.0f, 40.0f, 0.0f,
               "nod isolated from amplified yaw/roll");
    const Quat tiltRight = airSensorCameraQuat(Quat::fromAxisAngle({0, 1, 0}, degToRad(-12.0f)));
    checkEuler(cameraQuatWithGains(tiltRight, 2.0f, 2.0f, 3.0f), 0.0f, 0.0f, 36.0f,
               "tilt isolated from amplified yaw/pitch");

    // A stationary sensor with a constant body-frame bias must produce that
    // bias as the per-second rotation vector.
    const float stepDt = 1.0f / 120.0f;
    const Vec3 bias{degToRad(0.50f), degToRad(-0.25f), degToRad(0.35f)};
    DriftEstimator estimator;
    estimator.reset();
    Quat sensor = Quat::identity();
    Quat previous = sensor;
    for (int i = 0; i < 360; ++i) {
        sensor = (sensor * Quat::fromAxisAngle(bias.normalized(), bias.length() * stepDt)).normalized();
        estimator.addSample(previous, sensor, stepDt);
        previous = sensor;
    }
    checkVec(estimator.biasRadPerSec(), bias, 0.003f, "drift estimator recovers constant bias");
    check(nearValue(radToDeg(estimator.maxRateRadPerSec()), radToDeg(bias.length()), 0.05f),
          "drift estimator max rate");

    // Removing the bias from a biased stationary increment must leave identity.
    const Quat biasedStep = Quat::fromAxisAngle(bias.normalized(), bias.length() * stepDt);
    checkEuler(removeBodyDrift(biasedStep, bias, stepDt), 0.0f, 0.0f, 0.0f,
               "bias removed from stationary increment");

    // With a moving head and a constant body bias, removing the bias from every
    // measured increment must reconstruct the true relative orientation.
    const Quat trueSteps[] = {
        Quat::fromAxisAngle({0, 0, 1}, degToRad(2.0f)),
        Quat::fromAxisAngle({1, 0, 0}, degToRad(-1.5f)),
        Quat::fromAxisAngle({0, 1, 0}, degToRad(1.0f)),
        Quat::fromAxisAngle({0, 0, 1}, degToRad(-1.2f)),
    };
    Quat trueRelative = Quat::identity();
    Quat measured = Quat::identity();
    Quat accumulated = Quat::identity();
    Quat measuredPrev = measured;
    const Quat driftStep = Quat::fromAxisAngle(bias.normalized(), bias.length() * stepDt);
    for (int i = 0; i < 120; ++i) {
        const Quat& trueStep = trueSteps[i % 4];
        trueRelative = (trueRelative * trueStep).normalized();
        measured = (measured * trueStep * driftStep).normalized();
        const Quat delta = (measuredPrev.conjugate() * measured).normalized();
        const Quat corrected = removeBodyDrift(delta, bias, stepDt);
        accumulated = (accumulated * corrected).normalized();
        measuredPrev = measured;
    }
    const CameraEuler expectedEuler = cameraEulerFromQuat(trueRelative);
    checkEuler(accumulated, expectedEuler.yawDeg, expectedEuler.pitchDeg, expectedEuler.rollDeg,
               "moving head: drift-corrected integration matches truth");

    // Anti-shake: a larger time constant must reduce high-frequency yaw jitter.
    Quat fast = Quat::identity();
    Quat strong = Quat::identity();
    float fastVariation = 0.0f;
    float strongVariation = 0.0f;
    float previousFastYaw = 0.0f;
    float previousStrongYaw = 0.0f;
    for (int i = 0; i < 240; ++i) {
        const float jitter = ((i / 3) % 2 == 0) ? 0.30f : -0.30f;
        const Quat jitterTarget = simulatorCameraQuat(jitter, 0.0f, 0.0f);
        fast = smoothOrientation(fast, jitterTarget, stepDt, 0.014f);
        strong = smoothOrientation(strong, jitterTarget, stepDt, 0.062f);
        const float fastYaw = cameraEulerFromQuat(fast).yawDeg;
        const float strongYaw = cameraEulerFromQuat(strong).yawDeg;
        if (i >= 120) {
            fastVariation += std::fabs(fastYaw - previousFastYaw);
            strongVariation += std::fabs(strongYaw - previousStrongYaw);
        }
        previousFastYaw = fastYaw;
        previousStrongYaw = strongYaw;
    }
    check(strongVariation < fastVariation * 0.80f, "anti-shake reduces high-frequency jitter");

    if (gFailures == 0) {
        std::printf("tracking_math_test: all checks passed\n");
        return 0;
    }
    std::printf("tracking_math_test: %d failure(s)\n", gFailures);
    return 1;
}
