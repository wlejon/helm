#include "linux_launcher.h"
#include "desktop_entry.h"

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <random>
#include <sstream>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace broapps::linux_backend {

namespace {

std::string sanitize_unit_name(std::string_view name) {
    std::string out;
    for (char c : name) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_') {
            out.push_back(c);
        } else {
            out.push_back('_');
        }
    }
    if (out.empty()) out = "app";
    if (out.front() == '-') out.front() = '_';
    return out;
}

#ifndef _WIN32
void close_fds_from_3(int keep_fd) {
#ifdef SYS_close_range
    bool ok = true;
    if (keep_fd > 3) {
        if (::syscall(SYS_close_range, 3u, static_cast<unsigned int>(keep_fd - 1), 0u) != 0) {
            ok = false;
        }
    }
    if (ok) {
        unsigned int start = (keep_fd >= 3) ? static_cast<unsigned int>(keep_fd + 1) : 3u;
        if (::syscall(SYS_close_range, start, ~0u, 0u) == 0) {
            return;
        }
    }
#endif
    long max_fd = ::sysconf(_SC_OPEN_MAX);
    if (max_fd < 0 || max_fd > 65536) max_fd = 65536;
    for (int fd = 3; fd < static_cast<int>(max_fd); ++fd) {
        if (fd != keep_fd) ::close(fd);
    }
}

int run_quiet_command(std::vector<std::string> args) {
    if (args.empty()) return -1;
    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (auto& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);

    pid_t pid = ::fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        int devnull = ::open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            ::dup2(devnull, STDIN_FILENO);
            ::dup2(devnull, STDOUT_FILENO);
            ::dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) ::close(devnull);
        }
        close_fds_from_3(-1);
        ::execvp(argv[0], argv.data());
        ::_exit(127);
    }
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return -1;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}
#endif

std::string generate_random_suffix() {
    static std::mt19937_64 rng(std::random_device{}());
    uint64_t val = rng();
    std::ostringstream ss;
    ss << std::hex << val;
    return ss.str().substr(0, 8);
}

std::vector<std::string> find_terminal_command() {
    static const char* candidates[] = {
        "x-terminal-emulator",
        "foot",
        "kitty",
        "alacritty",
        "gnome-terminal",
        "konsole",
        "xfce4-terminal",
        "xterm"
    };

    const char* path_env = std::getenv("PATH");
    if (!path_env) path_env = "/usr/bin:/bin";

    std::istringstream stream(path_env);
    std::string dir;
    std::vector<std::string> path_dirs;
    while (std::getline(stream, dir, ':')) {
        if (!dir.empty()) path_dirs.push_back(dir);
    }

    for (const char* term : candidates) {
        for (const auto& d : path_dirs) {
            std::filesystem::path p = std::filesystem::path(d) / term;
            std::error_code ec;
            if (std::filesystem::exists(p, ec)) {
                return {p.string(), "-e"};
            }
        }
    }
    return {};
}

}  // namespace

LinuxProcessHandle::LinuxProcessHandle(
    uint64_t launch_id,
    int64_t pid,
    std::string scope_id,
    bool is_systemd_scope)
    : ProcessHandleBase(launch_id, pid, std::move(scope_id)),
      is_systemd_scope_(is_systemd_scope) {}

LinuxProcessHandle::~LinuxProcessHandle() = default;

bool LinuxProcessHandle::terminate() {
#ifndef _WIN32
    int64_t p = pid_.load();
    if (p <= 0 || !is_running_.load()) return false;

    if (is_systemd_scope_ && !scope_id_.empty()) {
        run_quiet_command({"systemctl", "--user", "stop", "--", scope_id_});
    }

    // Send SIGTERM to process group if negative, else direct pid
    ::kill(-static_cast<pid_t>(p), SIGTERM);
    ::kill(static_cast<pid_t>(p), SIGTERM);
    return true;
#else
    return false;
#endif
}

bool LinuxProcessHandle::kill() {
#ifndef _WIN32
    int64_t p = pid_.load();
    if (p <= 0 || !is_running_.load()) return false;

    if (is_systemd_scope_ && !scope_id_.empty()) {
        run_quiet_command({"systemctl", "--user", "kill", "--signal=SIGKILL", "--", scope_id_});
    }

    ::kill(-static_cast<pid_t>(p), SIGKILL);
    ::kill(static_cast<pid_t>(p), SIGKILL);
    return true;
#else
    return false;
#endif
}

LinuxLauncher::LinuxLauncher(LauncherConfig config)
    : config_(config) {}

LinuxLauncher::~LinuxLauncher() = default;

bool LinuxLauncher::is_systemd_user_available() {
#ifndef _WIN32
    static int cached_status = -1;
    if (cached_status != -1) return cached_status == 1;

    // Fast check: is systemd-run available and can we talk to systemd user manager?
    int ret = run_quiet_command({"systemd-run", "--user", "--scope", "true"});
    cached_status = (ret == 0) ? 1 : 0;
    return cached_status == 1;
#else
    return false;
#endif
}

std::shared_ptr<ProcessHandle> LinuxLauncher::launch(
    const AppInfo& app,
    const LaunchScope& scope) {

    auto argv = expand_exec(app, scope);
    if (argv.empty()) {
        uint64_t lid = next_launch_id_++;
        events_->push(AppFailed{lid, app.id, "Empty command line or invalid desktop entry", std::chrono::system_clock::now()});
        auto h = std::make_shared<LinuxProcessHandle>(lid, 0, "", false);
        h->notify_exited(127);
        return h;
    }

    bool terminal = app.is_terminal || scope.terminal;
    return launch_argv(app.id, argv, scope, terminal);
}

std::shared_ptr<ProcessHandle> LinuxLauncher::launch_executable(
    const std::string& exec_path,
    const LaunchScope& scope) {

    std::vector<std::string> argv;
    argv.push_back(exec_path);
    for (const auto& a : scope.arguments) {
        argv.push_back(a);
    }
    for (const auto& f : scope.files_to_open) {
        argv.push_back(f);
    }

    std::string app_id;
    try {
        app_id = std::filesystem::path(exec_path).filename().string();
    } catch (...) {
        app_id = exec_path;
    }

    return launch_argv(app_id, argv, scope, scope.terminal);
}

std::shared_ptr<ProcessHandle> LinuxLauncher::launch_argv(
    const std::string& app_id,
    const std::vector<std::string>& argv,
    const LaunchScope& scope,
    bool is_terminal) {

    uint64_t lid = next_launch_id_++;

#ifndef _WIN32
    std::vector<std::string> final_argv;

    if (is_terminal) {
        auto term_cmd = find_terminal_command();
        if (!term_cmd.empty()) {
            final_argv.insert(final_argv.end(), term_cmd.begin(), term_cmd.end());
        }
    }
    final_argv.insert(final_argv.end(), argv.begin(), argv.end());

    std::string scope_id;
    bool use_systemd = config_.prefer_systemd_scope && is_systemd_user_available();

    if (use_systemd) {
        std::string unit_base = scope.scope_name_hint.empty()
            ? ("app-" + sanitize_unit_name(app_id))
            : sanitize_unit_name(scope.scope_name_hint);
        scope_id = unit_base + "-" + generate_random_suffix() + ".scope";

        std::vector<std::string> sysd_argv = {
            "systemd-run",
            "--user",
            "--scope",
            "--unit=" + scope_id,
            "--quiet",
            "--"
        };
        sysd_argv.insert(sysd_argv.end(), final_argv.begin(), final_argv.end());
        final_argv = std::move(sysd_argv);
    }

    // Build execv argv and envp before fork() (no heap allocation / setenv in child).
    std::vector<char*> c_argv;
    c_argv.reserve(final_argv.size() + 1);
    for (auto& s : final_argv) {
        c_argv.push_back(s.data());
    }
    c_argv.push_back(nullptr);

    std::vector<std::string> env_storage;
    std::vector<char*> c_envp;
    const bool has_custom_env = !scope.environment.empty();
    if (has_custom_env) {
        if (::environ) {
            for (char** e = ::environ; *e; ++e) {
                std::string_view entry(*e);
                size_t eq = entry.find('=');
                std::string_view key = (eq != std::string_view::npos) ? entry.substr(0, eq) : entry;
                bool overridden = false;
                for (const auto& [k, _] : scope.environment) {
                    if (k == key) { overridden = true; break; }
                }
                if (!overridden) {
                    env_storage.emplace_back(*e);
                }
            }
        }
        for (const auto& [k, v] : scope.environment) {
            env_storage.push_back(k + "=" + v);
        }
        c_envp.reserve(env_storage.size() + 1);
        for (auto& s : env_storage) {
            c_envp.push_back(s.data());
        }
        c_envp.push_back(nullptr);
    }
    const char* workdir = scope.working_directory.empty() ? nullptr : scope.working_directory.c_str();

    // Set up pipe to detect exec failures
    int pipefd[2];
    if (pipe2(pipefd, O_CLOEXEC) < 0) {
        events_->push(AppFailed{lid, app_id, std::strerror(errno), std::chrono::system_clock::now()});
        auto h = std::make_shared<LinuxProcessHandle>(lid, 0, scope_id, use_systemd);
        h->notify_exited(127);
        return h;
    }

    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        events_->push(AppFailed{lid, app_id, std::strerror(errno), std::chrono::system_clock::now()});
        auto h = std::make_shared<LinuxProcessHandle>(lid, 0, scope_id, use_systemd);
        h->notify_exited(127);
        return h;
    }

    if (pid == 0) {
        // Child process (async-signal-safe only)
        close(pipefd[0]);
        int err_fd = pipefd[1];
        if (err_fd < 3) {
            int moved = ::fcntl(err_fd, F_DUPFD_CLOEXEC, 3);
            if (moved >= 0) {
                ::close(err_fd);
                err_fd = moved;
            }
        }

        // Create new process group
        setpgid(0, 0);

        if (scope.detached) {
            setsid();
            int devnull = open("/dev/null", O_RDWR);
            if (devnull >= 0) {
                dup2(devnull, STDIN_FILENO);
                dup2(devnull, STDOUT_FILENO);
                dup2(devnull, STDERR_FILENO);
                if (devnull > STDERR_FILENO) close(devnull);
            }
        }

        // Apply working directory
        if (workdir) {
            if (chdir(workdir) != 0) {
                // Warning/ignored
            }
        }

        close_fds_from_3(err_fd);

        if (has_custom_env) {
            ::environ = c_envp.data();
        }
        execvp(c_argv[0], c_argv.data());

        // If execvp failed:
        int err = errno;
        ssize_t written = write(err_fd, &err, sizeof(err));
        (void)written;
        close(err_fd);
        _exit(127);
    }

    // Parent process
    close(pipefd[1]);

    int child_err = 0;
    ssize_t bytes_read = read(pipefd[0], &child_err, sizeof(child_err));
    close(pipefd[0]);

    if (bytes_read > 0) {
        // execvp failed
        waitpid(pid, nullptr, 0);
        std::string err_msg = "exec failed: ";
        err_msg += std::strerror(child_err);
        events_->push(AppFailed{lid, app_id, err_msg, std::chrono::system_clock::now()});
        auto h = std::make_shared<LinuxProcessHandle>(lid, 0, scope_id, use_systemd);
        h->notify_exited(127);
        return h;
    }

    auto handle = std::make_shared<LinuxProcessHandle>(lid, pid, scope_id, use_systemd);

    events_->push(AppStarted{
        lid,
        app_id,
        static_cast<int64_t>(pid),
        scope_id,
        std::chrono::system_clock::now()
    });

    // Start background monitoring thread (shares events_ to avoid UAF if launcher is destroyed)
    auto events = events_;
    std::thread([events = std::move(events), handle, lid, app_id, pid]() {
        int status = 0;
        pid_t res = waitpid(pid, &status, 0);
        if (res > 0) {
            int exit_code = 0;
            bool killed = false;
            std::string sig_name;

            if (WIFEXITED(status)) {
                exit_code = WEXITSTATUS(status);
            } else if (WIFSIGNALED(status)) {
                int sig = WTERMSIG(status);
                exit_code = 128 + sig;
                killed = true;
                const char* desc = strsignal(sig);
                sig_name = desc ? desc : ("Signal " + std::to_string(sig));
            }

            events->push(AppExited{
                lid,
                app_id,
                static_cast<int64_t>(pid),
                exit_code,
                killed,
                sig_name,
                std::chrono::system_clock::now()
            });

            handle->notify_exited(exit_code);
        }
    }).detach();

    return handle;
#else
    (void)argv;
    (void)scope;
    (void)is_terminal;
    events_->push(AppFailed{lid, app_id, "LinuxLauncher not supported on Windows", std::chrono::system_clock::now()});
    auto h = std::make_shared<LinuxProcessHandle>(lid, 0, "", false);
    h->notify_exited(1);
    return h;
#endif
}

}  // namespace broapps::linux_backend

#if defined(__linux__)
namespace broapps {

std::unique_ptr<AppLauncher> AppLauncher::create(const LauncherConfig& config) {
    return std::make_unique<linux_backend::LinuxLauncher>(config);
}

}  // namespace broapps
#endif
