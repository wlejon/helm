#include "brocred/biometrics.h"
#if defined(BROCRED_HAVE_SDBUS)
#include "linux/dbus/dbus_bus.h"
#else
#include "linux/dbus/dbus_unavailable.h"
#endif

#include <pwd.h>
#include <unistd.h>
#include <cstdlib>

namespace brocred {

#if defined(BROCRED_HAVE_SDBUS)
namespace {

std::string get_current_user() {
    const char* user = getlogin();
    if (user && *user) return user;
    struct passwd* pw = getpwuid(getuid());
    if (pw && pw->pw_name) return pw->pw_name;
    const char* uenv = std::getenv("USER");
    if (uenv && *uenv) return uenv;
    return "";
}

}  // namespace
#endif

BiometricCapabilities get_biometric_capabilities() {
    BiometricCapabilities caps;
    caps.supported = false;
    caps.availability = BiometricAvailability::NotAvailable;
    caps.primary_type = BiometricType::None;

#if !defined(BROCRED_HAVE_SDBUS)
    // fprintd is only reachable over D-Bus; without it the state is unknown,
    // not absent.
    caps.availability = BiometricAvailability::Unknown;
    caps.details = std::string("Cannot query fprintd: ") + linux_dbus::kNoSdBus;
    return caps;
#else

    auto bus = linux_dbus::BusConnection::open(linux_dbus::BusType::System);
    if (!bus || !bus->valid()) {
        caps.details = "System D-Bus unavailable for fprintd check";
        return caps;
    }

    std::vector<std::string> devices;
    std::string err;
    if (!bus->fprint_get_devices(devices, &err) || devices.empty()) {
        caps.details = devices.empty() ? "No fingerprint devices found by fprintd" : err;
        return caps;
    }

    caps.supported = true;
    caps.has_fingerprint = true;
    caps.primary_type = BiometricType::Fingerprint;
    caps.sensor_name = devices[0];

    std::string user = get_current_user();
    std::vector<std::string> enrolled;
    if (!user.empty() && bus->fprint_list_enrolled_fingers(devices[0], user, enrolled, &err)) {
        if (!enrolled.empty()) {
            caps.availability = BiometricAvailability::Available;
            caps.details = "Fingerprint enrolled and ready (" + std::to_string(enrolled.size()) + " fingers)";
        } else {
            caps.availability = BiometricAvailability::NotConfigured;
            caps.details = "Fingerprint hardware present but no fingers enrolled for user " + user;
        }
    } else {
        caps.availability = BiometricAvailability::NotConfigured;
        caps.details = "Fingerprint device present (unable to verify enrollments: " + err + ")";
    }

    return caps;
#endif
}

BiometricAuthResult verify_biometric(const std::string& /*reason*/,
                                     const std::atomic<bool>* cancel_flag,
                                     int timeout_ms) {
    BiometricAuthResult res;
    res.method = BiometricType::None;
    res.availability = BiometricAvailability::NotAvailable;

#if !defined(BROCRED_HAVE_SDBUS)
    res.availability = BiometricAvailability::Unknown;
    res.status = "unavailable";
    res.error = std::string("Cannot run fprintd verification: ") + linux_dbus::kNoSdBus;
    return res;
#else
    if (cancel_flag && cancel_flag->load(std::memory_order_acquire)) {
        res.cancelled = true;
        res.status = "cancelled";
        res.error = "Biometric authentication cancelled";
        return res;
    }

    auto bus = linux_dbus::BusConnection::open(linux_dbus::BusType::System);
    if (!bus || !bus->valid()) {
        res.status = "bus-unavailable";
        res.error = "System D-Bus unavailable for fprintd";
        return res;
    }

    std::vector<std::string> devices;
    std::string err;
    if (!bus->fprint_get_devices(devices, &err) || devices.empty()) {
        res.status = "no-device";
        res.error = devices.empty() ? "No fingerprint devices found by fprintd" : err;
        return res;
    }

    res.method = BiometricType::Fingerprint;
    std::string user = get_current_user();
    if (user.empty()) {
        res.availability = BiometricAvailability::NotConfigured;
        res.status = "no-user";
        res.error = "Unable to determine current username for fprintd";
        return res;
    }

    std::vector<std::string> enrolled;
    if (!bus->fprint_list_enrolled_fingers(devices[0], user, enrolled, &err) || enrolled.empty()) {
        res.availability = BiometricAvailability::NotConfigured;
        res.status = "not-enrolled";
        res.error = enrolled.empty()
                        ? ("No enrolled fingerprints for user " + user)
                        : ("Unable to query enrolled fingerprints: " + err);
        return res;
    }

    res.availability = BiometricAvailability::Available;
    auto outcome = bus->fprint_verify_interactive(devices[0], user, cancel_flag, timeout_ms);
    res.success = outcome.matched;
    res.cancelled = outcome.cancelled;
    res.status = outcome.status;
    res.error = outcome.error;
    res.details = outcome.matched ? "Fingerprint verified via fprintd" : outcome.error;
    return res;
#endif
}

}  // namespace brocred
