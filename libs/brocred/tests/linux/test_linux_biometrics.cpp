#include "check.h"
#include "brocred/biometrics.h"
#include "brocred/event_queue.h"
#include "brocred/features.h"

#if defined(BROCRED_HAVE_SDBUS)
#include "linux/dbus/dbus_bus.h"
#include "test_private_bus.h"

#include <systemd/sd-bus.h>

#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>
#endif

using namespace brocred;

static void test_fprint_capabilities() {
    BiometricCapabilities caps = get_biometric_capabilities();
    const char* str = to_string(caps.availability);
    REQUIRE(str != nullptr);
    CHECK(std::string(str) != "Unknown");

    EventQueue queue;
    check_biometrics_async(queue);
    bool received = queue.wait_for(std::chrono::milliseconds(5000));
    CHECK(received);

    auto events = queue.drain();
    REQUIRE(events.size() == 1);
    auto* bio_ev = std::get_if<BiometricStatusEvent>(&events[0]);
    REQUIRE(bio_ev != nullptr);
    CHECK_EQ(bio_ev->availability, caps.availability);
}

#if defined(BROCRED_HAVE_SDBUS)

struct MockFprintServer {
    enum class Mode { RetryThenMatch, NoMatch, HangForCancel };

    sd_bus* bus = nullptr;
    sd_bus_slot* mgr_slot = nullptr;
    sd_bus_slot* dev_slot = nullptr;
    std::thread thread;
    std::atomic<bool> stop{false};
    std::atomic<bool> ready{false};
    std::atomic<Mode> mode{Mode::RetryThenMatch};

    std::atomic<int> claim_calls{0};
    std::atomic<int> release_calls{0};
    std::atomic<int> verify_start_calls{0};
    std::atomic<int> verify_stop_calls{0};
    std::atomic<bool> emit_pending{false};

    static int on_get_devices(sd_bus_message* m, void*, sd_bus_error*) {
        sd_bus_message* reply = nullptr;
        int r = sd_bus_message_new_method_return(m, &reply);
        if (r < 0) return r;
        r = sd_bus_message_open_container(reply, 'a', "o");
        if (r < 0) { sd_bus_message_unref(reply); return r; }
        r = sd_bus_message_append(reply, "o", "/net/reactivated/Fprint/Device/0");
        if (r < 0) { sd_bus_message_unref(reply); return r; }
        r = sd_bus_message_close_container(reply);
        if (r < 0) { sd_bus_message_unref(reply); return r; }
        r = sd_bus_send(sd_bus_message_get_bus(m), reply, nullptr);
        sd_bus_message_unref(reply);
        return r;
    }

    static int on_list_enrolled(sd_bus_message* m, void*, sd_bus_error*) {
        const char* user = nullptr;
        int r = sd_bus_message_read(m, "s", &user);
        if (r < 0) return r;
        sd_bus_message* reply = nullptr;
        r = sd_bus_message_new_method_return(m, &reply);
        if (r < 0) return r;
        r = sd_bus_message_open_container(reply, 'a', "s");
        if (r < 0) { sd_bus_message_unref(reply); return r; }
        r = sd_bus_message_append(reply, "s", "right-index-finger");
        if (r < 0) { sd_bus_message_unref(reply); return r; }
        r = sd_bus_message_close_container(reply);
        if (r < 0) { sd_bus_message_unref(reply); return r; }
        r = sd_bus_send(sd_bus_message_get_bus(m), reply, nullptr);
        sd_bus_message_unref(reply);
        return r;
    }

    static int on_claim(sd_bus_message* m, void* userdata, sd_bus_error*) {
        auto* self = static_cast<MockFprintServer*>(userdata);
        const char* user = nullptr;
        sd_bus_message_read(m, "s", &user);
        self->claim_calls.fetch_add(1);
        return sd_bus_reply_method_return(m, "");
    }

    static int on_release(sd_bus_message* m, void* userdata, sd_bus_error*) {
        auto* self = static_cast<MockFprintServer*>(userdata);
        self->release_calls.fetch_add(1);
        return sd_bus_reply_method_return(m, "");
    }

    static int on_verify_start(sd_bus_message* m, void* userdata, sd_bus_error*) {
        auto* self = static_cast<MockFprintServer*>(userdata);
        const char* finger = nullptr;
        sd_bus_message_read(m, "s", &finger);
        self->verify_start_calls.fetch_add(1);
        self->emit_pending.store(true);
        return sd_bus_reply_method_return(m, "");
    }

    static int on_verify_stop(sd_bus_message* m, void* userdata, sd_bus_error*) {
        auto* self = static_cast<MockFprintServer*>(userdata);
        self->verify_stop_calls.fetch_add(1);
        return sd_bus_reply_method_return(m, "");
    }

    bool start(const std::string& address) {
        static const sd_bus_vtable mgr_vtable[] = {
            SD_BUS_VTABLE_START(0),
            SD_BUS_METHOD("GetDevices", "", "ao", on_get_devices, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_VTABLE_END
        };
        static const sd_bus_vtable dev_vtable[] = {
            SD_BUS_VTABLE_START(0),
            SD_BUS_METHOD("ListEnrolledFingers", "s", "as", on_list_enrolled, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("Claim", "s", "", on_claim, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("Release", "", "", on_release, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("VerifyStart", "s", "", on_verify_start, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("VerifyStop", "", "", on_verify_stop, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_SIGNAL("VerifyStatus", "sb", 0),
            SD_BUS_VTABLE_END
        };

        if (sd_bus_new(&bus) < 0) return false;
        if (sd_bus_set_address(bus, address.c_str()) < 0) return false;
        if (sd_bus_set_bus_client(bus, 1) < 0) return false;
        if (sd_bus_start(bus) < 0) return false;
        if (sd_bus_add_object_vtable(bus, &mgr_slot, "/net/reactivated/Fprint/Manager",
                                     "net.reactivated.Fprint.Manager", mgr_vtable, this) < 0) {
            return false;
        }
        if (sd_bus_add_object_vtable(bus, &dev_slot, "/net/reactivated/Fprint/Device/0",
                                     "net.reactivated.Fprint.Device", dev_vtable, this) < 0) {
            return false;
        }
        if (sd_bus_request_name(bus, "net.reactivated.Fprint", 0) < 0) return false;

        ready.store(true);
        thread = std::thread([this]() {
            while (!stop.load()) {
                int r = sd_bus_process(bus, nullptr);
                if (r < 0) break;
                if (emit_pending.exchange(false)) {
                    Mode m = mode.load();
                    if (m == Mode::RetryThenMatch) {
                        sd_bus_emit_signal(bus, "/net/reactivated/Fprint/Device/0",
                                           "net.reactivated.Fprint.Device", "VerifyStatus",
                                           "sb", "verify-retry-scan", 0);
                        sd_bus_flush(bus);
                        std::this_thread::sleep_for(std::chrono::milliseconds(15));
                        sd_bus_emit_signal(bus, "/net/reactivated/Fprint/Device/0",
                                           "net.reactivated.Fprint.Device", "VerifyStatus",
                                           "sb", "verify-match", 1);
                        sd_bus_flush(bus);
                    } else if (m == Mode::NoMatch) {
                        sd_bus_emit_signal(bus, "/net/reactivated/Fprint/Device/0",
                                           "net.reactivated.Fprint.Device", "VerifyStatus",
                                           "sb", "verify-no-match", 1);
                        sd_bus_flush(bus);
                    }
                }
                if (r == 0) {
                    sd_bus_wait(bus, 10000);
                }
            }
        });
        return true;
    }

    void shutdown() {
        stop.store(true);
        if (thread.joinable()) thread.join();
        if (mgr_slot) sd_bus_slot_unref(mgr_slot);
        if (dev_slot) sd_bus_slot_unref(dev_slot);
        if (bus) sd_bus_flush_close_unref(bus);
    }

    ~MockFprintServer() { shutdown(); }
};

static void test_fprint_interactive_protocol() {
    brocred::test::PrivateBus pbus;
    if (!pbus.ok()) {
        return;  // dbus-daemon unavailable in this environment
    }

    MockFprintServer server;
    REQUIRE(server.start(pbus.address()));

    auto client = linux_dbus::BusConnection::open(linux_dbus::BusType::Address, pbus.address());
    REQUIRE(client != nullptr && client->valid());

    std::vector<std::string> devices;
    REQUIRE(client->fprint_get_devices(devices));
    REQUIRE(devices.size() == 1);
    CHECK_EQ(devices[0], std::string("/net/reactivated/Fprint/Device/0"));

    std::vector<std::string> fingers;
    REQUIRE(client->fprint_list_enrolled_fingers(devices[0], "alice", fingers));
    REQUIRE(fingers.size() == 1);

    // 1. Retry scan (done=false) followed by verify-match (done=true)
    server.mode.store(MockFprintServer::Mode::RetryThenMatch);
    auto r1 = client->fprint_verify_interactive(devices[0], "alice", nullptr, 3000);
    CHECK(r1.matched);
    CHECK(!r1.cancelled);
    CHECK_EQ(r1.status, std::string("verify-match"));
    CHECK_EQ(server.claim_calls.load(), 1);
    CHECK_EQ(server.verify_start_calls.load(), 1);
    CHECK_EQ(server.verify_stop_calls.load(), 1);
    CHECK_EQ(server.release_calls.load(), 1);

    // 2. Non-matching finger fails cleanly and still releases device
    server.mode.store(MockFprintServer::Mode::NoMatch);
    auto r2 = client->fprint_verify_interactive(devices[0], "alice", nullptr, 3000);
    CHECK(!r2.matched);
    CHECK(!r2.cancelled);
    CHECK_EQ(r2.status, std::string("verify-no-match"));
    CHECK_EQ(server.verify_stop_calls.load(), 2);
    CHECK_EQ(server.release_calls.load(), 2);

    // 3. Mid-flight cancellation stops verification and releases device
    server.mode.store(MockFprintServer::Mode::HangForCancel);
    std::atomic<bool> cancel{false};
    std::thread canceller([&cancel]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        cancel.store(true, std::memory_order_release);
    });
    auto r3 = client->fprint_verify_interactive(devices[0], "alice", &cancel, 5000);
    canceller.join();
    CHECK(!r3.matched);
    CHECK(r3.cancelled);
    CHECK_EQ(r3.status, std::string("cancelled"));
    CHECK_EQ(server.verify_stop_calls.load(), 3);
    CHECK_EQ(server.release_calls.load(), 3);
}

#endif

int main() {
    if (!compiled_features().biometrics_query) {
        bstest::skip("test_linux_biometrics", "built without sd-bus; test_linux_features covers that configuration");
    }
    test_fprint_capabilities();
#if defined(BROCRED_HAVE_SDBUS)
    test_fprint_interactive_protocol();
#endif
    return bstest::finish("test_linux_biometrics");
}
