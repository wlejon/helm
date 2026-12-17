// The helpers bro.apps's natives use to ask the host's access gate
// (embed/embed_access.h; what each native asks is in api.h, "Access").

#include "api.h"
#include "host_apps_internal.h"
#include "embed/embed_access.h"

#include <vector>

namespace broapps::api {

namespace {

// The walk every library asks the gate with (bronze embed_access.h, "Paths"):
// symlinks followed component by component, dangling ones too, `..` taken
// from the folder reached, a loop reported rather than passed through.
ev::ResolvedAccessPath resolveForGate(const std::filesystem::path& input) {
    const std::u8string u = input.u8string();
    return ev::resolveAccessPath(std::string_view(reinterpret_cast<const char*>(u.data()), u.size()));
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
    ev::ResolvedAccessPath r = resolveForGate(utf8Path(path));
    if (absolute) *absolute = r.path;
    if (r.loop) return "Too many levels of symbolic links";
    return ev::checkAccess(ev::AccessKind::Read, r.path);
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
