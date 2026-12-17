// The helpers bro.thumb's natives use to ask the host's access gate
// (embed/embed_access.h; what each native asks is in api.h, "Access").

#include "host_thumb_internal.h"
#include "embed/embed_access.h"

#include <vector>

namespace brothumb::api {

namespace {

// The walk every library asks the gate with (bronze embed_access.h, "Paths"):
// symlinks followed component by component, dangling ones too, `..` taken
// from the folder reached, a loop reported rather than passed through.
ev::ResolvedAccessPath resolveForGate(const std::filesystem::path& input) {
    const std::u8string u = input.u8string();
    return ev::resolveAccessPath(std::string_view(reinterpret_cast<const char*>(u.data()), u.size()));
}

std::string absoluteUtf8(const std::filesystem::path& p, bool* loop = nullptr) {
    ev::ResolvedAccessPath r = resolveForGate(p);
    if (loop) *loop = r.loop;
    return std::move(r.path);
}

} // namespace

PathRefusal checkPath(const std::filesystem::path& p, PathAccess access) {
    bool loop = false;
    std::string raw = absoluteUtf8(p, &loop);
    if (p.native().find('\0') != std::filesystem::path::string_type::npos ||
        raw.find('\0') != std::string::npos) {
        PathRefusal r;
        r.path = raw;
        r.message = "Path contains embedded NUL byte";
        return r;
    }
    if (!ev::accessGateActive()) return {};
    PathRefusal r;
    r.path = std::move(raw);
    if (loop) {
        r.message = "Too many levels of symbolic links";
        return r;
    }
    r.message = ev::checkAccess(access == PathAccess::Write ? ev::AccessKind::Write : ev::AccessKind::Read, r.path);
    return r;
}

void grantDerivedRead(const std::filesystem::path& p) {
    if (p.native().find('\0') != std::filesystem::path::string_type::npos) return;
    if (ev::accessGateActive()) ev::checkAccess(ev::AccessKind::ReadDerived, absoluteUtf8(p));
}

Value newAccessError(const PathRefusal& refusal) {
    return ev::newAccessError(refusal.message, "EACCES", refusal.path);
}

Value throwAccessError(const PathRefusal& refusal) {
    return ev::throwAccessError(refusal.message, "EACCES", refusal.path);
}

} // namespace brothumb::api
