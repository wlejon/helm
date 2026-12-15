#include "broportal/request.h"
#include "broportal/backend.h"

#include <iostream>

namespace broportal {

static const sd_bus_vtable request_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Close", "", "", &Request::dbus_close, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL("Response", "ua{sv}", 0),
    SD_BUS_VTABLE_END
};

Request::Request(
    PortalBackend& backend,
    const ObjectPath& handle,
    const std::string& app_id,
    CloseCallback on_close)
    : backend_(&backend),
      bus_(&backend.bus()),
      handle_(handle),
      app_id_(app_id),
      on_close_(std::move(on_close)) {
    register_vtable();
}

Request::Request(
    dbus::Bus& bus,
    const ObjectPath& handle,
    const std::string& app_id,
    CloseCallback on_close)
    : bus_(&bus),
      handle_(handle),
      app_id_(app_id),
      on_close_(std::move(on_close)) {
    register_vtable();
}

Request::~Request() {
    close();
}

Request::Request(Request&& other) noexcept {
    std::lock_guard<std::mutex> lock(other.mu_);
    backend_ = other.backend_;
    bus_ = other.bus_;
    handle_ = std::move(other.handle_);
    app_id_ = std::move(other.app_id_);
    on_close_ = std::move(other.on_close_);
    slot_ = std::move(other.slot_);
    closed_.store(other.closed_.load());

    other.backend_ = nullptr;
    other.bus_ = nullptr;
    other.closed_.store(true);
    if (slot_.is_valid()) {
        sd_bus_slot_set_userdata(slot_.get(), this);
    }
}

Request& Request::operator=(Request&& other) noexcept {
    if (this != &other) {
        close();
        std::lock_guard<std::mutex> lock(other.mu_);
        backend_ = other.backend_;
        bus_ = other.bus_;
        handle_ = std::move(other.handle_);
        app_id_ = std::move(other.app_id_);
        on_close_ = std::move(other.on_close_);
        slot_ = std::move(other.slot_);
        closed_.store(other.closed_.load());

        other.backend_ = nullptr;
        other.bus_ = nullptr;
        other.closed_.store(true);
        if (slot_.is_valid()) {
            sd_bus_slot_set_userdata(slot_.get(), this);
        }
    }
    return *this;
}

void Request::register_vtable() {
    if (!bus_ || handle_.path.empty()) return;

    slot_ = bus_->add_object_vtable(
        handle_.path,
        "org.freedesktop.impl.portal.Request",
        request_vtable,
        this);
}

bool Request::complete(ResponseCode code, const VariantMap& results) {
    PortalBackend* backend = nullptr;
    dbus::Bus* bus = nullptr;
    std::string path;
    CloseCallback cb;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (closed_.exchange(true) || handle_.path.empty()) return false;
        backend = backend_;
        bus = bus_;
        path = handle_.path;
        slot_.reset();
        cb = std::move(on_close_);
    }

    bool ok = false;
    if (backend) {
        ok = backend->emit_signal(
            path,
            "org.freedesktop.impl.portal.Request",
            "Response",
            [code, &results](dbus::Message& msg) {
                msg.append_uint32(static_cast<uint32_t>(code));
                msg.append_variant_map(results);
            });
    } else if (bus) {
        ok = bus->emit_signal(
            path,
            "org.freedesktop.impl.portal.Request",
            "Response",
            [code, &results](dbus::Message& msg) {
                msg.append_uint32(static_cast<uint32_t>(code));
                msg.append_variant_map(results);
            });
    }

    if (cb) {
        cb(*this);
    }
    return ok;
}

void Request::close() {
    CloseCallback cb;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (closed_.exchange(true)) return;
        slot_.reset();
        cb = std::move(on_close_);
    }
    if (cb) {
        cb(*this);
    }
}

int Request::dbus_close(sd_bus_message* m, void* userdata, sd_bus_error* /*ret_error*/) {
    auto* req = static_cast<Request*>(userdata);
    if (req) {
        req->close();
    }
    return sd_bus_reply_method_return(m, "");
}

} // namespace broportal
