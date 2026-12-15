// Biometric hardware availability and capabilities query API.
#pragma once

#include "brocred/common.h"
#include "brocred/events.h"

#include <atomic>
#include <string>

namespace brocred {

struct BiometricCapabilities {
    bool supported = false;
    BiometricAvailability availability = BiometricAvailability::Unknown;
    BiometricType primary_type = BiometricType::None;
    bool has_fingerprint = false;
    bool has_face = false;
    bool has_iris = false;
    std::string sensor_name;
    std::string details;

    bool operator==(const BiometricCapabilities& other) const = default;
};

struct BiometricAuthResult {
    bool success = false;
    bool cancelled = false;
    BiometricType method = BiometricType::None;
    BiometricAvailability availability = BiometricAvailability::Unknown;
    std::string status;
    std::string details;
    std::string error;

    bool operator==(const BiometricAuthResult& other) const = default;
};

// Queries and reports real biometric capabilities honestly for the current platform.
// (Windows: Windows Hello / WinBio, macOS: LocalAuthentication / LAContext, Linux: fprintd).
BiometricCapabilities get_biometric_capabilities();

// Performs interactive biometric verification with the platform backend:
// - Linux: fprintd Claim -> VerifyStart -> VerifyStatus -> VerifyStop -> Release
// - Windows: Windows Hello UserConsentVerifier::RequestVerificationAsync
// - macOS: LocalAuthentication LAContext evaluatePolicy
// Respects *cancel_flag (when non-null) and timeout_ms.
BiometricAuthResult verify_biometric(const std::string& reason = "Authenticate",
                                     const std::atomic<bool>* cancel_flag = nullptr,
                                     int timeout_ms = 30000);

// Asynchronously inspects biometric state and posts BiometricStatusEvent to the queue.
void check_biometrics_async(EventQueue& queue);

}  // namespace brocred
