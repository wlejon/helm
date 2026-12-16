// The helpers bro.apps's natives use to ask the host's access gate
// (embed/embed_access.h; what each native asks is in api.h, "Access").

#include "api.h"
#include "host_apps_internal.h"
#include "embed/embed_access.h"

#include <algorithm>
#include <vector>

namespace broapps::api {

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

} // namespace

std::filesystem::path utf8Path(const std::string& s) {
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

std::string spawnRefusal(const std::string& what) {
    return ev::checkAccess(ev::AccessKind::Spawn, what);
}

std::string desktopReadRefusal(const std::string& what) {
    return ev::checkAccess(ev::AccessKind::DesktopRead, what);
}

std::string desktopWriteRefusal(const std::string& what) {
    return ev::checkAccess(ev::AccessKind::DesktopWrite, what);
}

std::string pathReadRefusal(const std::string& path, std::string* absolute) {
    if (path.find('\0') != std::string::npos) {
        if (absolute) *absolute = path;
        return "Path contains embedded NUL byte";
    }
    if (!ev::accessGateActive()) return {};
    std::u8string u = canonicalizeForGate(utf8Path(path)).u8string();
    std::string norm(u.begin(), u.end());
    if (absolute) *absolute = norm;
    return ev::checkAccess(ev::AccessKind::Read, norm);
}

std::string launchDescription(const std::string& id, const std::vector<std::string>& args) {
    auto quoted = [](const std::string& s) {
        if (!s.empty() && s.find_first_of(" \t\n\"") == std::string::npos) return s;
        std::string q = "\"";
        for (char c : s) {
            if (c == '"' || c == '\\') q += '\\';
            q += c;
        }
        return q + "\"";
    };
    std::string line = quoted(id);
    for (const auto& a : args) {
        line += ' ';
        line += quoted(a);
    }
    return line;
}

Value newAccessError(const std::string& refusal, const std::string& path) {
    return ev::newAccessError(refusal, "EACCES", path);
}

Value throwAccessError(const std::string& refusal, const std::string& path) {
    return ev::throwAccessError(refusal, "EACCES", path);
}

} // namespace broapps::api
