// sanctuary: see log.h.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include "common/logging/log.h"

namespace Common::Log {
static Level threshold() {
    static const Level level = [] {
        const char* v = std::getenv("SANCTUARY_GPU_LOG");
        if (!v) return Level::warn;
        static const char* names[] = {"trace", "debug", "info", "warning", "error", "critical"};
        for (int i = 0; i < 6; ++i)
            if (!std::strcmp(v, names[i])) return Level(i);
        return Level::warn;
    }();
    return level;
}
bool ShouldLog(Level level) { return level >= threshold(); }

// A message logged on every draw (DW8XL's fire event: two warnings for each geometry shader draw
// it skips, thousands a second) cost the GPU thread half its time in unbuffered writes to the
// log. Each call site prints its first PerSite messages; after that, a count every 10 s.
// SANCTUARY_GPU_LOG_ALL=1 prints everything.
namespace {
constexpr unsigned PerSite = 20;
struct Site {
    unsigned long long count = 0, quiet = 0;
    std::string where, log_class, function, last;
    Level level{};
};
} // namespace

void Write(std::string_view log_class, Level level, const char* file, int line, const char* function,
           std::string&& message) {
    static std::mutex mutex;
    static const bool all = [] {
        const char* v = std::getenv("SANCTUARY_GPU_LOG_ALL");
        return v && *v == '1';
    }();
    static std::unordered_map<unsigned long long, Site> sites; // by file name pointer and line
    static auto summary = std::chrono::steady_clock::now();
    static const char* names[] = {"Trace", "Debug", "Info", "Warning", "Error", "Critical"};
    const char* base = std::strrchr(file, '/');
    const char* name = base ? base + 1 : file;
    std::scoped_lock lock{mutex};
    if (!all) {
        const auto now = std::chrono::steady_clock::now();
        if (now - summary >= std::chrono::seconds(10)) {
            summary = now;
            for (auto& [key, s] : sites) {
                if (s.quiet) {
                    std::fprintf(stderr, "GPU [%s] <%s> %s %s: %llu more in 10 s, last: %s\n",
                                 s.log_class.c_str(), names[int(s.level)], s.where.c_str(),
                                 s.function.c_str(), s.quiet, s.last.c_str());
                    s.quiet = 0;
                }
            }
        }
        const auto key = reinterpret_cast<unsigned long long>(file) * 31 + unsigned(line);
        auto& site = sites[key];
        if (++site.count > PerSite) {
            if (site.where.empty()) {
                site.where = std::string{name} + ':' + std::to_string(line);
                site.log_class.assign(log_class);
                site.function = function;
                site.level = level;
            }
            ++site.quiet;
            site.last = std::move(message);
            return;
        }
        if (site.count == PerSite) {
            message += " (more from here: a count every 10 s)";
        }
    }
    std::fprintf(stderr, "GPU [%.*s] <%s> %s:%d %s: %s\n", int(log_class.size()), log_class.data(),
                 names[int(level)], name, line, function, message.c_str());
}
} // namespace Common::Log
