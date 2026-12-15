#if !defined(_WIN32) && !defined(__APPLE__)

#include "brothumb/generator.h"
#include "image_io.h"
#include "image_resizer.h"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace brothumb {

namespace {

std::string find_pdftoppm_binary() {
    static const char* candidates[] = {
        "/usr/bin/pdftoppm",
        "/usr/local/bin/pdftoppm",
        "/bin/pdftoppm"
    };
    for (const char* path : candidates) {
        std::error_code ec;
        if (std::filesystem::exists(path, ec)) {
            return path;
        }
    }
    return "";
}

int run_pdftoppm(const std::string& bin,
                 const std::string& input_path,
                 const std::string& output_prefix) {
    pid_t pid = ::fork();
    if (pid < 0) {
        return -1;
    }
    if (pid == 0) {
        int devnull = ::open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            ::dup2(devnull, STDIN_FILENO);
            ::dup2(devnull, STDOUT_FILENO);
            ::dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) ::close(devnull);
        }
        std::vector<char*> argv;
        std::string a0 = bin;
        std::string a1 = "-png";
        std::string a2 = "-r";
        std::string a3 = "150";
        std::string a4 = "-f";
        std::string a5 = "1";
        std::string a6 = "-l";
        std::string a7 = "1";
        std::string a8 = "-singlefile";
        std::string a9 = input_path;
        std::string a10 = output_prefix;
        argv = {
            a0.data(), a1.data(), a2.data(), a3.data(), a4.data(),
            a5.data(), a6.data(), a7.data(), a8.data(), a9.data(),
            a10.data(), nullptr
        };
        ::execv(bin.c_str(), argv.data());
        ::_exit(127);
    }

    int status = 0;
    while (::waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            return -1;
        }
    }
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    return -1;
}

}  // namespace

PdfThumbnailGenerator::PdfThumbnailGenerator() {}

bool PdfThumbnailGenerator::is_available() {
    return !find_pdftoppm_binary().empty();
}

std::string PdfThumbnailGenerator::backend_name() {
    return is_available() ? "pdftoppm" : "none";
}

bool PdfThumbnailGenerator::can_generate(const std::filesystem::path& path,
                                        const std::string& mime_hint) const {
    if (!is_available()) return false;
    return detail::type_is_a(detail::resolve_type(path, mime_hint), "application/pdf");
}

Result PdfThumbnailGenerator::generate(const std::filesystem::path& path,
                                       int32_t target_size,
                                       Image& out_image) {
    std::string bin = find_pdftoppm_binary();
    if (bin.empty()) {
        return Result::failure("pdftoppm is not installed or available on this system");
    }

    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return Result::failure("PDF file does not exist: " + path.string());
    }
    if (path.native().find('\0') != std::filesystem::path::string_type::npos) {
        return Result::failure("PDF path contains embedded NUL byte");
    }

    // Use an absolute path so input_path never starts with '-' (prevents flag injection).
    std::filesystem::path abs_path = std::filesystem::absolute(path, ec);
    if (ec || abs_path.empty()) {
        return Result::failure("Failed to resolve absolute PDF path");
    }

    // Create a private 0700 working directory for pdftoppm output.
    std::filesystem::path temp_root = std::filesystem::temp_directory_path(ec);
    if (ec || temp_root.empty()) {
        temp_root = "/tmp";
    }
    std::string dir_template = (temp_root / "brothumb_pdf_XXXXXX").string();
    std::vector<char> dir_buf(dir_template.begin(), dir_template.end());
    dir_buf.push_back('\0');
    char* created = ::mkdtemp(dir_buf.data());
    if (!created) {
        return Result::failure("Failed to create temporary directory for pdftoppm");
    }
    std::filesystem::path work_dir(created);
    struct DirCleanup {
        std::filesystem::path dir;
        ~DirCleanup() {
            std::error_code rem_ec;
            std::filesystem::remove_all(dir, rem_ec);
        }
    } cleanup{work_dir};

    auto temp_prefix = work_dir / "page";
    auto temp_output = work_dir / "page.png";

    // Command: pdftoppm -png -r 150 -f 1 -l 1 -singlefile <abs_path> <temp_prefix>
    int ret = run_pdftoppm(bin, abs_path.string(), temp_prefix.string());
    if (ret != 0 || !std::filesystem::exists(temp_output, ec)) {
        return Result::failure("pdftoppm command failed with exit code: " + std::to_string(ret));
    }

    // Read and decode the generated PNG
    std::vector<uint8_t> png_bytes;
    Result read_res = detail::read_file_bytes(temp_output, png_bytes);
    if (!read_res) {
        return Result::failure("Failed to read pdftoppm output: " + read_res.error);
    }

    Image decoded;
    Result dec = detail::decode_image(png_bytes.data(), png_bytes.size(), decoded);
    if (!dec) {
        return Result::failure("Failed to decode pdftoppm PNG: " + dec.error);
    }
    out_image = resize_to_fit(decoded, target_size);

    return Result::success();
}

}  // namespace brothumb

#endif  // !defined(_WIN32) && !defined(__APPLE__)
