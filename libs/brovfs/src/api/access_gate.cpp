// The helpers bro.vfs's natives use to ask the host's access gate
// (embed/embed_access.h; what each native asks is in api.h, "Access").

#include "host_vfs_internal.h"
#include "brovfs/path.h"
#include "embed/embed_access.h"

#include <vector>

namespace brovfs::api {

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

bool pathGateActive() {
    return ev::accessGateActive();
}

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

PathRefusal checkPaths(const std::vector<std::filesystem::path>& paths, PathAccess access) {
    if (!ev::accessGateActive()) return {};
    for (const auto& p : paths) {
        PathRefusal r = checkPath(p, access);
        if (r) return r;
    }
    return {};
}

Value newAccessError(const PathRefusal& refusal) {
    return ev::newAccessError(refusal.message, "EACCES", refusal.path);
}

Value throwAccessError(const PathRefusal& refusal) {
    return ev::throwAccessError(refusal.message, "EACCES", refusal.path);
}

uint64_t holdPath(const std::filesystem::path& p, std::function<void(const std::string& refusal)> revoke) {
    if (!ev::accessGateActive()) return 0;
    return ev::holdAccess(ev::AccessKind::Read, absoluteUtf8(p), std::move(revoke));
}

void releaseHeldPath(uint64_t& id) {
    if (id == 0) return;
    ev::releaseAccess(id);
    id = 0;
}

Value newRevokedError(const std::string& refusal, const std::filesystem::path& p) {
    return ev::newAccessError(refusal, "EACCES", absoluteUtf8(p));
}

Value rejectWithAccessError(Value promise, const PathRefusal& refusal) {
    ev::Persistent p(promise);
    ev::Persistent err(ev::newAccessError(refusal.message, "EACCES", refusal.path));
    ev::rejectPromise(p.get(), err.get());
    return p.get();
}

} // namespace brovfs::api
