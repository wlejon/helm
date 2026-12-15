#import "brocred/biometrics.h"

#import <Foundation/Foundation.h>
#import <LocalAuthentication/LocalAuthentication.h>

#include <chrono>

namespace brocred {

BiometricCapabilities get_biometric_capabilities() {
    BiometricCapabilities caps;
    caps.supported = false;
    caps.availability = BiometricAvailability::NotAvailable;
    caps.primary_type = BiometricType::None;

    @autoreleasepool {
        LAContext* ctx = [[LAContext alloc] init];
        NSError* error = nil;
        BOOL can = [ctx canEvaluatePolicy:LAPolicyDeviceOwnerAuthenticationWithBiometrics error:&error];

        if (ctx.biometryType == LABiometryTypeTouchID) {
            caps.has_fingerprint = true;
            caps.primary_type = BiometricType::Fingerprint;
            caps.sensor_name = "Apple Touch ID";
        } else if (ctx.biometryType == LABiometryTypeFaceID) {
            caps.has_face = true;
            caps.primary_type = BiometricType::Face;
            caps.sensor_name = "Apple Face ID";
        }

        if (can) {
            caps.supported = true;
            caps.availability = BiometricAvailability::Available;
            caps.details = "Biometric authentication is ready";
        } else if (error) {
            if (error.code == LAErrorBiometryNotEnrolled) {
                caps.supported = true;
                caps.availability = BiometricAvailability::NotConfigured;
                caps.details = "Biometric hardware present but no biometric identities are enrolled";
            } else if (error.code == LAErrorBiometryNotAvailable) {
                caps.supported = false;
                caps.availability = BiometricAvailability::NotAvailable;
                caps.details = "Biometric hardware not available on this device";
            } else if (error.code == LAErrorPasscodeNotSet) {
                caps.supported = true;
                caps.availability = BiometricAvailability::NotConfigured;
                caps.details = "Device passcode is not set";
            } else {
                caps.supported = (ctx.biometryType != LABiometryTypeNone);
                caps.availability = caps.supported ? BiometricAvailability::NotConfigured : BiometricAvailability::NotAvailable;
                caps.details = error.localizedDescription ? [error.localizedDescription UTF8String] : "Biometrics check failed";
            }
        }
    }

    return caps;
}

BiometricAuthResult verify_biometric(const std::string& reason,
                                     const std::atomic<bool>* cancel_flag,
                                     int timeout_ms) {
    BiometricAuthResult res;
    BiometricCapabilities caps = get_biometric_capabilities();
    res.method = caps.primary_type;
    res.availability = caps.availability;
    res.details = caps.details;

    if (cancel_flag && cancel_flag->load(std::memory_order_acquire)) {
        res.cancelled = true;
        res.status = "cancelled";
        res.error = "Biometric authentication cancelled";
        return res;
    }
    if (caps.availability != BiometricAvailability::Available) {
        res.status = "unavailable";
        res.error = caps.details.empty() ? "Biometrics are not available" : caps.details;
        return res;
    }

    @autoreleasepool {
        LAContext* ctx = [[LAContext alloc] init];
        NSString* nsReason = [NSString stringWithUTF8String:(reason.empty() ? "Authenticate" : reason.c_str())];
        dispatch_semaphore_t sem = dispatch_semaphore_create(0);
        __block BOOL evalOk = NO;
        __block BOOL evalCancelled = NO;
        __block std::string evalError;

        [ctx evaluatePolicy:LAPolicyDeviceOwnerAuthenticationWithBiometrics
            localizedReason:nsReason
                      reply:^(BOOL success, NSError* error) {
                          evalOk = success;
                          if (!success && error) {
                              if (error.code == LAErrorUserCancel || error.code == LAErrorSystemCancel ||
                                  error.code == LAErrorAppCancel) {
                                  evalCancelled = YES;
                              }
                              if (error.localizedDescription) {
                                  evalError = [error.localizedDescription UTF8String];
                              }
                          }
                          dispatch_semaphore_signal(sem);
                      }];

        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::milliseconds(timeout_ms > 0 ? timeout_ms : 30000);
        while (true) {
            if (dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, 50 * NSEC_PER_MSEC)) == 0) {
                break;
            }
            if ((cancel_flag && cancel_flag->load(std::memory_order_acquire)) ||
                std::chrono::steady_clock::now() >= deadline) {
                [ctx invalidate];
                evalCancelled = (cancel_flag && cancel_flag->load(std::memory_order_acquire));
                evalError = evalCancelled ? "Biometric authentication cancelled"
                                          : "Biometric authentication timed out";
                dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, 1000 * NSEC_PER_MSEC));
                break;
            }
        }

        res.success = (evalOk == YES);
        res.cancelled = (evalCancelled == YES);
        res.status = res.success ? "verified" : (res.cancelled ? "cancelled" : "failed");
        res.error = res.success ? "" : (evalError.empty() ? "Biometric authentication failed" : evalError);
        res.details = res.success ? "Verified via LocalAuthentication" : res.error;
    }
    return res;
}

}  // namespace brocred
