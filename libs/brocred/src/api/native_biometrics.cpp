#include "host_cred_internal.h"
#include "brocred/biometrics.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace brocred::api {

namespace {

struct PendingBioAuth {
    ev::Persistent promise;
    std::shared_ptr<std::atomic<bool>> cancelled = std::make_shared<std::atomic<bool>>(false);
    std::atomic<bool> done{false};
    std::thread worker;
    brocred::BiometricAuthResult result;
};

std::mutex g_bioMu;
std::vector<std::shared_ptr<PendingBioAuth>> g_pendingBioAuth;

} // namespace

void handleBiometricEvent(const brocred::BiometricStatusEvent& /*evItem*/) {
    // Capability probe events no longer auto-settle startBiometricAuth();
    // interactive verification settles directly from verify_biometric().
}

void drainBiometrics() {
    std::vector<std::shared_ptr<PendingBioAuth>> completed;
    {
        std::lock_guard lock(g_bioMu);
        std::vector<std::shared_ptr<PendingBioAuth>> stillPending;
        for (auto& item : g_pendingBioAuth) {
            if (item->done.load(std::memory_order_acquire)) {
                completed.push_back(std::move(item));
            } else {
                stillPending.push_back(std::move(item));
            }
        }
        g_pendingBioAuth = std::move(stillPending);
    }

    for (auto& item : completed) {
        if (item->worker.joinable()) {
            item->worker.join();
        }
        ObjectBuilder res;
        res.set("success", item->result.success);
        res.set("method", brocred::to_string(item->result.method));
        res.set("availability", brocred::to_string(item->result.availability));
        res.set("status", item->result.status);
        res.set("details", item->result.details);
        if (item->result.cancelled) {
            res.set("cancelled", true);
        }
        if (!item->result.error.empty()) {
            res.set("error", item->result.error);
        }
        ev::resolvePromise(item->promise.get(), res.get());
    }
}

void shutdownBiometrics() {
    // Dropped, not settled: the page that asked is going, and its promises'
    // reactions would run after its modules are unloaded. Cancel and join
    // active worker threads cleanly so no background thread outlives teardown.
    std::vector<std::shared_ptr<PendingBioAuth>> pending;
    {
        std::lock_guard lock(g_bioMu);
        pending.swap(g_pendingBioAuth);
    }
    for (auto& item : pending) {
        item->cancelled->store(true, std::memory_order_release);
    }
    for (auto& item : pending) {
        if (item->worker.joinable()) {
            item->worker.join();
        }
    }
}

void installBiometricsOnto(Value credObj) {
    ObjectBuilder cred(credObj);

    // bro.cred.getBiometrics() -> { hasFingerprint: boolean, hasFace: boolean, ... }
    cred.def("getBiometrics", 0, [](Value, std::span<const Value>) -> Value {
        brocred::BiometricCapabilities caps = brocred::get_biometric_capabilities();
        ObjectBuilder b;
        b.set("supported", caps.supported);
        b.set("hasFingerprint", caps.has_fingerprint);
        b.set("hasFace", caps.has_face);
        b.set("hasIris", caps.has_iris);
        b.set("has_fingerprint", caps.has_fingerprint);
        b.set("has_face", caps.has_face);
        b.set("has_iris", caps.has_iris);
        b.set("availability", brocred::to_string(caps.availability));
        b.set("primaryType", brocred::to_string(caps.primary_type));
        b.set("primary_type", brocred::to_string(caps.primary_type));
        b.set("sensorName", caps.sensor_name);
        b.set("sensor_name", caps.sensor_name);
        b.set("details", caps.details);
        return b.get();
    });

    // bro.cred.startBiometricAuth(reason?) -> Promise<{ success, method, availability, status, details, cancelled?, error? }>
    cred.def("startBiometricAuth", 0, [](Value, std::span<const Value> args) -> Value {
        ev::Persistent promise(ev::createPromise());

        std::string reason = "Authenticate";
        if (!args.empty() && ev::isString(args[0])) {
            std::string s = ev::toUtf8(args[0]);
            if (!s.empty()) reason = std::move(s);
        }

        auto item = std::make_shared<PendingBioAuth>();
        item->promise.set(promise.get());

        auto cancelFlag = item->cancelled;
        item->worker = std::thread([item, cancelFlag, reason = std::move(reason)]() {
            item->result = brocred::verify_biometric(reason, cancelFlag.get());
            item->done.store(true, std::memory_order_release);
        });

        {
            std::lock_guard lock(g_bioMu);
            g_pendingBioAuth.push_back(std::move(item));
        }

        return promise.get();
    });

    // bro.cred.cancelBiometricAuth() -> void
    cred.def("cancelBiometricAuth", 0, [](Value, std::span<const Value>) -> Value {
        std::lock_guard lock(g_bioMu);
        for (auto& item : g_pendingBioAuth) {
            item->cancelled->store(true, std::memory_order_release);
        }
        return ev::undefined();
    });
}

} // namespace brocred::api
