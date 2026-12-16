#include "host_vfs_internal.h"
#include "brovfs/path.h"
#include "brovfs/scanner.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace brovfs::api {

void installScanOnto(Value vfsObj) {
    ObjectBuilder vfs(vfsObj);

    vfs.def("scan", 1, [](Value, std::span<const Value> args) -> Value {
        ev::Persistent arg0(args.size() > 0 ? args[0] : ev::undefined());
        ev::Persistent arg1(args.size() > 1 ? args[1] : ev::undefined());

        const bool hasPath = !args.empty() && ev::isString(arg0.get());
        std::string pathStr;
        bro::vfs::ScanOptions scanOpts;
        if (hasPath) {
            pathStr = ev::toUtf8(arg0.get());
            if (args.size() > 1 && ev::isObject(arg1.get())) {
                ev::Persistent recVal(ev::getProperty(arg1.get(), "recursive"));
                if (ev::isBool(recVal.get())) scanOpts.recursive = ev::toBool(recVal.get());

                ev::Persistent maxDVal(ev::getProperty(arg1.get(), "maxDepth"));
                if (ev::isNumber(maxDVal.get())) {
                    double d = ev::toDouble(maxDVal.get());
                    if (std::isfinite(d) && d >= 0.0) {
                        scanOpts.max_depth = static_cast<uint32_t>(std::min(d, static_cast<double>(UINT32_MAX)));
                    }
                }

                ev::Persistent hidVal(ev::getProperty(arg1.get(), "includeHidden"));
                if (ev::isBool(hidVal.get())) scanOpts.include_hidden = ev::toBool(hidVal.get());
            }
        }

        ev::Persistent promise(ev::createPromise());

        if (!hasPath) {
            ev::Persistent err(makeError("bro.vfs.scan requires a directory path as the first argument"));
            ev::rejectPromise(promise.get(), err.get());
            return promise.get();
        }

        if (auto refused = checkPath(bro::vfs::path_from_utf8(pathStr), PathAccess::Read)) {
            return rejectWithAccessError(promise.get(), refused);
        }

        auto job = std::make_shared<VfsAsyncJob>();
        job->promise.set(promise.get());

        auto resultPtr = std::make_shared<bro::vfs::ScanResult>();
        job->run = [pathStr, scanOpts, resultPtr]() {
            *resultPtr = bro::vfs::scan_directory(bro::vfs::path_from_utf8(pathStr), scanOpts);
        };

        job->settle = [resultPtr](Value pVal) {
            ev::Persistent p(pVal);
            if (!resultPtr->errors.empty() && resultPtr->entries.empty()) {
                const auto& firstErr = resultPtr->errors[0];
                std::string msg = "Scan failed for " + bro::vfs::path_to_utf8(firstErr.path) + ": " + firstErr.code.message();
                ev::Persistent err(makeError(msg));
                ev::rejectPromise(p.get(), err.get());
                return;
            }

            ev::Persistent arr(ev::makeArray(static_cast<uint32_t>(resultPtr->entries.size())));
            for (size_t i = 0; i < resultPtr->entries.size(); ++i) {
                ev::Persistent itemVal(entryToJs(resultPtr->entries[i]));
                arr.set(ev::setElement(arr.get(), static_cast<uint32_t>(i), itemVal.get()));
            }
            ev::resolvePromise(p.get(), arr.get());
        };

        job->worker = std::thread([job]() {
            try {
                job->run();
            } catch (const std::exception& e) {
                job->error = e.what();
            }
            job->done.store(true, std::memory_order_release);
        });

        trackAsyncJob(job);
        return promise.get();
    });
}

} // namespace brovfs::api
