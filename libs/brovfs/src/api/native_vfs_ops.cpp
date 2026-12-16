#include "host_vfs_internal.h"
#include "brovfs/file_ops.h"
#include "brovfs/undo.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <optional>

namespace brovfs::api {

namespace {

std::vector<std::filesystem::path> parsePaths(Value val) {
    std::vector<std::filesystem::path> paths;
    if (ev::isString(val)) {
        paths.push_back(std::filesystem::path(ev::toUtf8(val)));
        return paths;
    }

    if (ev::isObject(val)) {
        ev::Persistent arr(val);
        ev::Persistent lenVal(ev::getProperty(arr.get(), "length"));
        if (ev::isNumber(lenVal.get())) {
            double rawLen = ev::toDouble(lenVal.get());
            if (std::isfinite(rawLen) && rawLen > 0.0) {
                constexpr uint32_t kMaxPaths = 65536;
                uint32_t len = static_cast<uint32_t>(std::min(rawLen, static_cast<double>(kMaxPaths)));
                for (uint32_t i = 0; i < len; ++i) {
                    ev::Persistent elem(ev::getElement(arr.get(), i));
                    if (ev::isString(elem.get())) {
                        paths.push_back(std::filesystem::path(ev::toUtf8(elem.get())));
                    }
                }
            }
        }
    }
    return paths;
}


bro::vfs::FileOpOptions parseFileOpOptions(Value optVal) {
    bro::vfs::FileOpOptions opts;
    if (!ev::isObject(optVal)) return opts;
    ev::Persistent opt(optVal);

    Value conflictVal = ev::getProperty(opt.get(), "conflict");
    if (ev::isString(conflictVal)) {
        std::string s = ev::toUtf8(conflictVal);
        if (s == "overwrite") opts.conflict = bro::vfs::ConflictPolicy::Overwrite;
        else if (s == "skip") opts.conflict = bro::vfs::ConflictPolicy::Skip;
        else if (s == "keepBoth") opts.conflict = bro::vfs::ConflictPolicy::KeepBoth;
        else if (s == "keepNewer") opts.conflict = bro::vfs::ConflictPolicy::KeepNewer;
        else if (s == "ask") opts.conflict = bro::vfs::ConflictPolicy::Ask;
    }

    Value owVal = ev::getProperty(opt.get(), "overwrite");
    if (ev::isBool(owVal) && ev::toBool(owVal)) {
        opts.conflict = bro::vfs::ConflictPolicy::Overwrite;
    }

    Value pmVal = ev::getProperty(opt.get(), "preserveMetadata");
    if (ev::isBool(pmVal)) opts.preserve_metadata = ev::toBool(pmVal);

    Value arVal = ev::getProperty(opt.get(), "allowReflink");
    if (ev::isBool(arVal)) opts.allow_reflink = ev::toBool(arVal);

    Value syncVal = ev::getProperty(opt.get(), "sync");
    if (ev::isBool(syncVal)) opts.sync = ev::toBool(syncVal);

    return opts;
}

bool isDirectoryDestination(const std::filesystem::path& p, const std::string& raw) {
    if (raw.ends_with('/') || raw.ends_with('\\')) return true;
    std::error_code ec;
    return std::filesystem::is_directory(p, ec);
}

// The gate's answer for what reversing (undo) or replaying (redo) `rec` touches.
// Undoing a copy removes the copy; redoing it reads the source and writes the
// copy again. A move, either way, takes the item from one end to the other. A
// trashed item comes back to (undo) or leaves (redo) its original path.
PathRefusal checkJournalRecord(const bro::vfs::UndoRecord& rec, bool redo) {
    using Action = bro::vfs::DoneItem::Action;
    for (const auto& step : rec.steps) {
        const auto& item = step.item;
        PathRefusal r;
        switch (item.action) {
        case Action::Copied:
            if (redo && (r = checkPath(item.source, PathAccess::Read))) return r;
            if ((r = checkPath(item.destination, PathAccess::Write))) return r;
            break;
        case Action::Moved:
            if ((r = checkPath(item.source, PathAccess::Write))) return r;
            if ((r = checkPath(item.destination, PathAccess::Write))) return r;
            break;
        case Action::Trashed:
            if ((r = checkPath(item.source, PathAccess::Write))) return r;
            break;
        }
    }
    return {};
}

std::optional<bro::vfs::UndoRecord> nextRecord(const bro::vfs::UndoJournal& j, bool redo) {
    return redo ? j.peek_redo() : j.peek_undo();
}

// bro.vfs.undo() / redo(). Under a gate the record is checked here, on the JS
// thread, and the worker acts only if it is still the next one: a record that
// took its place meanwhile (another undo, a copy that finished) was never asked
// about, so the step fails rather than act on it.
Value journalStep(bool redo) {
    ev::Persistent promise(ev::createPromise());

    std::optional<uint64_t> checkedId;
    if (pathGateActive()) {
        auto j = activeJournal();
        auto rec = j ? nextRecord(*j, redo) : std::nullopt;
        if (rec) {
            if (auto refused = checkJournalRecord(*rec, redo)) {
                return rejectWithAccessError(promise.get(), refused);
            }
        }
        checkedId = rec ? rec->id : 0;
    }

    auto job = std::make_shared<VfsAsyncJob>();
    job->promise.set(promise.get());

    auto resPtr = std::make_shared<bro::vfs::OpResult>();
    job->run = [resPtr, redo, checkedId]() {
        auto j = activeJournal();
        if (!j) {
            resPtr->outcome = bro::vfs::Outcome::Failed;
            return;
        }
        if (checkedId) {
            if (*checkedId == 0) {
                resPtr->outcome = bro::vfs::Outcome::Failed;
                return;
            }
            *resPtr = redo ? j->redo_if(*checkedId) : j->undo_if(*checkedId);
            return;
        }
        *resPtr = redo ? j->redo() : j->undo();
    };

    job->settle = [resPtr](Value pVal) {
        ev::Persistent p(pVal);
        ev::resolvePromise(p.get(), ev::fromBool(resPtr->ok()));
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
}

} // namespace

void installOpsOnto(Value vfsObj) {
    ObjectBuilder vfs(vfsObj);

    // bro.vfs.copy(src, dst, options?) -> Promise<OpResult>
    vfs.def("copy", 2, [](Value, std::span<const Value> args) -> Value {
        ev::Persistent arg0(args.size() > 0 ? args[0] : ev::undefined());
        ev::Persistent arg1(args.size() > 1 ? args[1] : ev::undefined());
        ev::Persistent arg2(args.size() > 2 ? args[2] : ev::undefined());

        const bool hasValidDst = args.size() >= 2 && ev::isString(arg1.get());
        std::vector<std::filesystem::path> sources;
        std::string dstStr;
        bro::vfs::FileOpOptions opts;
        if (hasValidDst) {
            sources = parsePaths(arg0.get());
            dstStr = ev::toUtf8(arg1.get());
            if (args.size() > 2) opts = parseFileOpOptions(arg2.get());
        }

        ev::Persistent promise(ev::createPromise());

        if (!hasValidDst) {
            ev::Persistent err(makeError("bro.vfs.copy requires source and destination arguments"));
            ev::rejectPromise(promise.get(), err.get());
            return promise.get();
        }

        if (sources.empty()) {
            ev::Persistent err(makeError("bro.vfs.copy: no valid source paths provided"));
            ev::rejectPromise(promise.get(), err.get());
            return promise.get();
        }

        std::filesystem::path dstPath = std::filesystem::path(dstStr);

        if (auto refused = checkPaths(sources, PathAccess::Read)) {
            return rejectWithAccessError(promise.get(), refused);
        }
        if (auto refused = checkPath(dstPath, PathAccess::Write)) {
            return rejectWithAccessError(promise.get(), refused);
        }

        auto job = std::make_shared<VfsAsyncJob>();
        job->promise.set(promise.get());

        auto resPtr = std::make_shared<bro::vfs::OpResult>();
        job->run = [sources, dstPath, dstStr, opts, resPtr]() {
            bool isDir = isDirectoryDestination(dstPath, dstStr);
            if (sources.size() == 1 && !isDir) {
                *resPtr = bro::vfs::copy_to(sources[0], dstPath, opts);
            } else {
                *resPtr = bro::vfs::copy_into(sources, dstPath, opts);
            }
            if (resPtr->ok()) {
                activeJournal()->record(bro::vfs::UndoKind::Copy, *resPtr, "Copy");
            }
        };

        job->settle = [resPtr](Value pVal) {
            ev::Persistent p(pVal);
            ev::Persistent rVal(opResultToJs(*resPtr));
            ev::resolvePromise(p.get(), rVal.get());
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

    // bro.vfs.move(src, dst, options?) -> Promise<OpResult>
    vfs.def("move", 2, [](Value, std::span<const Value> args) -> Value {
        ev::Persistent arg0(args.size() > 0 ? args[0] : ev::undefined());
        ev::Persistent arg1(args.size() > 1 ? args[1] : ev::undefined());
        ev::Persistent arg2(args.size() > 2 ? args[2] : ev::undefined());

        const bool hasValidDst = args.size() >= 2 && ev::isString(arg1.get());
        std::vector<std::filesystem::path> sources;
        std::string dstStr;
        bro::vfs::FileOpOptions opts;
        if (hasValidDst) {
            sources = parsePaths(arg0.get());
            dstStr = ev::toUtf8(arg1.get());
            if (args.size() > 2) opts = parseFileOpOptions(arg2.get());
        }

        ev::Persistent promise(ev::createPromise());

        if (!hasValidDst) {
            ev::Persistent err(makeError("bro.vfs.move requires source and destination arguments"));
            ev::rejectPromise(promise.get(), err.get());
            return promise.get();
        }

        if (sources.empty()) {
            ev::Persistent err(makeError("bro.vfs.move: no valid source paths provided"));
            ev::rejectPromise(promise.get(), err.get());
            return promise.get();
        }

        std::filesystem::path dstPath = std::filesystem::path(dstStr);

        // A move removes each source as well as writing the destination.
        if (auto refused = checkPaths(sources, PathAccess::Write)) {
            return rejectWithAccessError(promise.get(), refused);
        }
        if (auto refused = checkPath(dstPath, PathAccess::Write)) {
            return rejectWithAccessError(promise.get(), refused);
        }

        auto job = std::make_shared<VfsAsyncJob>();
        job->promise.set(promise.get());

        auto resPtr = std::make_shared<bro::vfs::OpResult>();
        job->run = [sources, dstPath, dstStr, opts, resPtr]() {
            bool isDir = isDirectoryDestination(dstPath, dstStr);
            if (sources.size() == 1 && !isDir) {
                *resPtr = bro::vfs::move_to(sources[0], dstPath, opts);
            } else {
                *resPtr = bro::vfs::move_into(sources, dstPath, opts);
            }
            if (resPtr->ok()) {
                activeJournal()->record(bro::vfs::UndoKind::Move, *resPtr, "Move");
            }
        };

        job->settle = [resPtr](Value pVal) {
            ev::Persistent p(pVal);
            ev::Persistent rVal(opResultToJs(*resPtr));
            ev::resolvePromise(p.get(), rVal.get());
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

    // bro.vfs.remove(path, options?) -> Promise<OpResult>
    vfs.def("remove", 1, [](Value, std::span<const Value> args) -> Value {
        ev::Persistent arg0(args.empty() ? ev::undefined() : args[0]);
        const bool hasArg = !args.empty();
        std::vector<std::filesystem::path> paths;
        if (hasArg) {
            paths = parsePaths(arg0.get());
        }

        ev::Persistent promise(ev::createPromise());

        if (!hasArg) {
            ev::Persistent err(makeError("bro.vfs.remove requires path argument"));
            ev::rejectPromise(promise.get(), err.get());
            return promise.get();
        }

        if (paths.empty()) {
            ev::Persistent err(makeError("bro.vfs.remove: no valid paths provided"));
            ev::rejectPromise(promise.get(), err.get());
            return promise.get();
        }
        if (auto refused = checkPaths(paths, PathAccess::Write)) {
            return rejectWithAccessError(promise.get(), refused);
        }

        auto job = std::make_shared<VfsAsyncJob>();
        job->promise.set(promise.get());

        auto resPtr = std::make_shared<bro::vfs::OpResult>();
        job->run = [paths, resPtr]() {
            *resPtr = bro::vfs::remove(paths);
        };

        job->settle = [resPtr](Value pVal) {
            ev::Persistent p(pVal);
            ev::Persistent rVal(opResultToJs(*resPtr));
            ev::resolvePromise(p.get(), rVal.get());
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

    // bro.vfs.canUndo() -> boolean
    vfs.def("canUndo", 0, [](Value, std::span<const Value>) -> Value {
        auto j = activeJournal();
        return ev::fromBool(j && j->peek_undo().has_value());
    });

    // bro.vfs.canRedo() -> boolean
    vfs.def("canRedo", 0, [](Value, std::span<const Value>) -> Value {
        auto j = activeJournal();
        return ev::fromBool(j && j->peek_redo().has_value());
    });

    // bro.vfs.undo() -> Promise<boolean>
    vfs.def("undo", 0, [](Value, std::span<const Value>) -> Value { return journalStep(false); });

    // bro.vfs.redo() -> Promise<boolean>
    vfs.def("redo", 0, [](Value, std::span<const Value>) -> Value { return journalStep(true); });
}

} // namespace brovfs::api
