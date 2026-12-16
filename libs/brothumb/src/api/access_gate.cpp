// The helpers bro.thumb's natives use to ask the host's access gate
// (embed/embed_access.h; what each native asks is in api.h, "Access").

#include "host_thumb_internal.h"
#include "embed/embed_access.h"

#include <algorithm>
#include <vector>

namespace brothumb::api {

namespace {

std::filesystem::path canonicalizeForGate(const std::filesystem::path& input) {
    if (input.empty()) return input;
    std::error_code ec;
    std::filesystem::path cur = std::filesystem::absolute(input, ec);
    if (ec) cur = input;

    constexpr int kMaxSymlinks = 40;
    int symlinks = 0;
    std::filesystem::path resolved;
    std::vector<std::filesystem::path> pending;
    for (const auto& part : cur) {
        pending.push_back(part);
    }
    std::reverse(pending.begin(), pending.end());

    while (!pending.empty()) {
        std::filesystem::path comp = std::move(pending.back());
        pending.pop_back();
        if (comp.empty() || comp == ".") continue;
        if (comp == "..") {
            if (resolved.has_relative_path()) {
                resolved = resolved.parent_path();
            }
            continue;
        }
        std::filesystem::path candidate = resolved / comp;
        ec.clear();
        auto st = std::filesystem::symlink_status(candidate, ec);
        if (!ec && std::filesystem::is_symlink(st)) {
            if (++symlinks > kMaxSymlinks) {
                std::error_code wcec;
                auto wc = std::filesystem::weakly_canonical(cur, wcec);
                return wcec ? cur.lexically_normal() : wc;
            }
            ec.clear();
            std::filesystem::path target = std::filesystem::read_symlink(candidate, ec);
            if (!ec) {
                if (target.is_absolute()) {
                    resolved.clear();
                } else if (target.has_root_directory()) {
                    resolved = resolved.root_name();
                }
                std::vector<std::filesystem::path> target_parts;
                for (const auto& tp : target) target_parts.push_back(tp);
                for (auto it = target_parts.rbegin(); it != target_parts.rend(); ++it) {
                    pending.push_back(*it);
                }
                continue;
            }
        }
        resolved = std::move(candidate);
    }
    return resolved.empty() ? cur.lexically_normal() : resolved.lexically_normal();
}

std::string absoluteUtf8(const std::filesystem::path& p) {
    std::u8string u = canonicalizeForGate(p).u8string();
    return std::string(u.begin(), u.end());
}

} // namespace

PathRefusal checkPath(const std::filesystem::path& p, PathAccess access) {
    std::string raw = absoluteUtf8(p);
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
