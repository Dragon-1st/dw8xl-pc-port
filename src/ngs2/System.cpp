#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "ngs2_compat.hpp"
#include "Ngs2Internal.hpp"


static std::vector<Ngs2System*>& Systems() {
    static auto* const systems = new std::vector<Ngs2System*>();
    return *systems;
}

struct Ngs2ReportRegistration {
    std::uint32_t type;
    Ngs2ReportHandler handler;
    std::uintptr_t userData;
};

static std::vector<Ngs2ReportRegistration*>& ReportRegistrations() {
    static auto* const registrations = new std::vector<Ngs2ReportRegistration*>();
    return *registrations;
}

std::string Ngs2Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%x", value);
    return text;
}

std::recursive_mutex& Ngs2Mutex() {
    static auto* const mutex = new std::recursive_mutex();
    return *mutex;
}

static std::uint32_t& LockDepth() {
    thread_local std::uint32_t depth = 0;
    return depth;
}

static std::condition_variable_any& Ngs2Waiters() {
    static auto* const waiters = new std::condition_variable_any();
    return *waiters;
}

Ngs2Lock::Ngs2Lock() {
    Ngs2Mutex().lock();
    ++LockDepth();
}

Ngs2Lock::~Ngs2Lock() {
    --LockDepth();
    Ngs2Mutex().unlock();
}

Ngs2Unlocked::Ngs2Unlocked() : depth(std::exchange(LockDepth(), 0u)) {
    for (std::uint32_t i = 0; i < depth; ++i) Ngs2Mutex().unlock();
}

Ngs2Unlocked::~Ngs2Unlocked() {
    for (std::uint32_t i = 0; i < depth; ++i) Ngs2Mutex().lock();
    LockDepth() = depth;
}

struct HeldNgs2Lock {
    std::uint32_t depth = 0;

    void unlock() {
        depth = std::exchange(LockDepth(), 0u);
        for (std::uint32_t i = 0; i < depth; ++i) Ngs2Mutex().unlock();
    }

    void lock() {
        for (std::uint32_t i = 0; i < depth; ++i) Ngs2Mutex().lock();
        LockDepth() = depth;
    }
};

struct ExclusiveState {
    std::thread::id owner;
    std::uint32_t depth = 0;
};

static ExclusiveState& Exclusive() {
    static ExclusiveState state;
    return state;
}

bool Ngs2RenderingHere(const Ngs2System& system) {
    return system.renderDepth != 0;
}

bool Ngs2ExclusiveElsewhere() {
    return Exclusive().depth != 0 && Exclusive().owner != std::this_thread::get_id();
}

void Ngs2EnterExclusive() {
    Exclusive().owner = std::this_thread::get_id();
    ++Exclusive().depth;
}

void Ngs2LeaveExclusive(std::uint32_t depth) {
    Exclusive().depth -= depth;
    if (Exclusive().depth != 0) return;
    Exclusive().owner = {};
    Ngs2NotifyWaiters();
}

void Ngs2WaitOnce() {
    HeldNgs2Lock held;
    Ngs2Waiters().wait(held);
}

void Ngs2NotifyWaiters() {
    Ngs2Waiters().notify_all();
}

struct SystemLockState {
    std::thread::id owner;
    std::uint32_t depth = 0;
};

static std::mutex& SystemLockMutex() {
    static auto* const mutex = new std::mutex();
    return *mutex;
}

static std::condition_variable& SystemLockReleased() {
    static auto* const released = new std::condition_variable();
    return *released;
}

static std::map<Ngs2Handle, SystemLockState>& SystemLocks() {
    static auto* const locks = new std::map<Ngs2Handle, SystemLockState>();
    return *locks;
}

static void ReleaseSystemLock(SystemLockState& state) {
    if (state.depth == 0) return;
    if (--state.depth == 0) {
        state.owner = {};
        SystemLockReleased().notify_all();
    }
}

Ngs2System* Ngs2FindSystem(Ngs2Handle handle) {
    auto& systems = Systems();
    const auto found = std::find(systems.begin(), systems.end(), reinterpret_cast<Ngs2System*>(handle));
    return found == systems.end() ? nullptr : *found;
}

Ngs2Rack* Ngs2FindRack(Ngs2Handle handle) {
    for (auto* system : Systems()) {
        for (auto* rack : system->racks) {
            if (reinterpret_cast<Ngs2Handle>(rack) == handle) return rack;
        }
    }
    return nullptr;
}

Ngs2Voice* Ngs2FindVoice(Ngs2Handle handle) {
    for (auto* system : Systems()) {
        for (auto* rack : system->racks) {
            for (auto& voice : rack->voices) {
                if (reinterpret_cast<Ngs2Handle>(&voice) == handle) return &voice;
            }
        }
    }
    return nullptr;
}

void* Ngs2Place(const Ngs2ContextBufferInfo* bufferInfo, std::size_t size, std::size_t alignment) {
    if (bufferInfo == nullptr || bufferInfo->host_buffer == nullptr || bufferInfo->host_buffer_size < size) {
        ngs2_stop("NGS2: the context buffer is missing or smaller than the queried size");
    }
    if (reinterpret_cast<std::uintptr_t>(bufferInfo->host_buffer) % alignment != 0) {
        ngs2_stop("NGS2: the context buffer is not aligned to " + std::to_string(alignment) + " bytes");
    }
    return bufferInfo->host_buffer;
}

int Ngs2ReleaseBuffer(const Ngs2BufferAllocator& allocator, Ngs2ContextBufferInfo bufferInfo, Ngs2ContextBufferInfo* outBufferInfo) {
    if (outBufferInfo != nullptr) *outBufferInfo = allocator.free_handler == nullptr ? bufferInfo : Ngs2ContextBufferInfo{};
    return allocator.free_handler == nullptr ? SCE_NGS2_OK : allocator.free_handler(&bufferInfo);
}

static Ngs2ContextBufferInfo Allocate(const Ngs2BufferAllocator* allocator, std::size_t size) {
    if (allocator == nullptr || allocator->alloc_handler == nullptr || allocator->free_handler == nullptr) APS5_INVALID_ARG_EX;
    Ngs2ContextBufferInfo bufferInfo{};
    bufferInfo.host_buffer_size = size;
    bufferInfo.user_data = allocator->user_data;
    const int result = allocator->alloc_handler(&bufferInfo);
    if (result != SCE_NGS2_OK) ngs2_stop("NGS2: the allocator handler failed with " + std::to_string(result));
    return bufferInfo;
}

static Ngs2SystemOption DefaultSystemOption() {
    Ngs2SystemOption option{};
    option.size = sizeof(Ngs2SystemOption);
    option.max_grain_samples = 512;
    option.num_grain_samples = 256;
    option.sample_rate = 48000;
    return option;
}

static Ngs2SystemOption CheckedSystemOption(const Ngs2SystemOption* option) {
    if (option == nullptr) return DefaultSystemOption();
    if (option->size != sizeof(Ngs2SystemOption)) ngs2_stop("NGS2: unexpected system option size " + std::to_string(option->size));
    if (option->flags != 0) ngs2_stop("NGS2: system option flags are not implemented");
    if (option->sample_rate == 0 || option->max_grain_samples < MIN_GRAIN_SAMPLES || option->num_grain_samples == 0 ||
        option->num_grain_samples > option->max_grain_samples) {
        ngs2_stop("NGS2: invalid system grain or sample rate");
    }
    return *option;
}

static int CreateSystem(const Ngs2SystemOption& option, const Ngs2ContextBufferInfo& bufferInfo, const Ngs2BufferAllocator& allocator, Ngs2Handle* handle) {
    static std::uint32_t nextUid = 1;
    auto* system = new (Ngs2Place(&bufferInfo, sizeof(Ngs2System), alignof(Ngs2System))) Ngs2System{};
    system->option = option;
    system->bufferInfo = bufferInfo;
    system->allocator = allocator;
    system->uid = nextUid++;
    Systems().push_back(system);
    *handle = reinterpret_cast<Ngs2Handle>(system);
    std::lock_guard lock(SystemLockMutex());
    SystemLocks()[*handle] = {};
    return SCE_NGS2_OK;
}

#pragma GCC visibility push(default)

extern "C" {

int APS5_VABI sceNgs2SystemQueryBufferSize(const Ngs2SystemOption* option, Ngs2ContextBufferInfo* buffer_info) {
    if (buffer_info == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    CheckedSystemOption(option);
    *buffer_info = {};
    buffer_info->host_buffer_size = sizeof(Ngs2System);
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2SystemCreate(const Ngs2SystemOption* option, const Ngs2ContextBufferInfo* buffer_info, uintptr_t* handle) {
    if (handle == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    const auto checked = CheckedSystemOption(option);
    if (buffer_info == nullptr) APS5_INVALID_ARG_EX;
    const Ngs2Lock lock;
    return CreateSystem(checked, *buffer_info, {}, handle);
}

int APS5_VABI sceNgs2SystemCreateWithAllocator(const Ngs2SystemOption* option, const Ngs2BufferAllocator* allocator, uintptr_t* handle) {
    if (handle == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    const auto checked = CheckedSystemOption(option);
    const auto bufferInfo = Allocate(allocator, sizeof(Ngs2System));
    const Ngs2Lock lock;
    return CreateSystem(checked, bufferInfo, *allocator, handle);
}

int APS5_VABI sceNgs2SystemDestroy(uintptr_t system_handle, Ngs2ContextBufferInfo* buffer_info) {
    const Ngs2Lock lock;
    if (buffer_info != nullptr) *buffer_info = {};
    auto* system = Ngs2FindSystem(system_handle);
    while (system != nullptr && Ngs2ExclusiveElsewhere()) {
        Ngs2WaitOnce();
        system = Ngs2FindSystem(system_handle);
    }
    if (system == nullptr) return SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE;
    if (Ngs2RenderingHere(*system)) ngs2_stop("NGS2: destroying a system from its own render (a voice callback) is not implemented");
    while (!system->racks.empty()) {
        const int result = Ngs2DestroyRack(*system->racks.back(), nullptr);
        if (result != SCE_NGS2_OK) return result;
    }
    std::erase(Systems(), system);
    {
        std::lock_guard locks(SystemLockMutex());
        SystemLocks().erase(system_handle);
        SystemLockReleased().notify_all();
    }
    const auto bufferInfo = system->bufferInfo;
    const auto allocator = system->allocator;
    std::destroy_at(system);
    return Ngs2ReleaseBuffer(allocator, bufferInfo, buffer_info);
}

int APS5_VABI sceNgs2SystemGetInfo(uintptr_t system_handle, Ngs2SystemInfo* info, size_t info_size) {
    if (info == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    if (info_size != sizeof(Ngs2SystemInfo)) return SCE_NGS2_ERROR_INVALID_OUT_SIZE;
    const Ngs2Lock lock;
    const auto* system = Ngs2FindSystem(system_handle);
    if (system == nullptr) return SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE;
    *info = {};
    std::memcpy(info->name, system->option.name, sizeof(info->name));
    info->system_handle = system_handle;
    info->buffer_info = system->bufferInfo;
    info->uid = system->uid;
    info->min_grain_samples = MIN_GRAIN_SAMPLES;
    info->max_grain_samples = system->option.max_grain_samples;
    info->state_flags = 1;
    info->rack_count = static_cast<std::uint32_t>(system->racks.size());
    info->render_count = system->renderCount;
    info->sample_rate = system->option.sample_rate;
    info->num_grain_samples = system->option.num_grain_samples;
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2SystemSetGrainSamples(uintptr_t system_handle, uint32_t num_samples) {
    const Ngs2Lock lock;
    auto* system = Ngs2FindSystem(system_handle);
    if (system == nullptr) return SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE;
    if (num_samples == 0 || num_samples > system->option.max_grain_samples) APS5_INVALID_ARG_EX;
    system->option.num_grain_samples = num_samples;
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2SystemSetSampleRate(uintptr_t system_handle, uint32_t sample_rate) {
    const Ngs2Lock lock;
    auto* system = Ngs2FindSystem(system_handle);
    if (system == nullptr) return SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE;
    if (sample_rate == 0) APS5_INVALID_ARG_EX;
    for (const auto* rack : system->racks) {
        for (const auto& voice : rack->voices) {
            for (const auto& filter : voice.filters) {
                if (filter.enabled && sample_rate != system->option.sample_rate) {
                    ngs2_stop("NGS2: changing the sample rate under an enabled sampler filter is not implemented");
                }
            }
        }
    }
    system->option.sample_rate = sample_rate;
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2SystemSetUserData(uintptr_t system_handle, uintptr_t user_data) {
    const Ngs2Lock lock;
    auto* system = Ngs2FindSystem(system_handle);
    if (system == nullptr) return SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE;
    system->userData = user_data;
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2SystemGetUserData(uintptr_t system_handle, uintptr_t* user_data) {
    const Ngs2Lock lock;
    const auto* system = Ngs2FindSystem(system_handle);
    if (system == nullptr) return SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE;
    if (user_data == nullptr) APS5_INVALID_ARG_EX;
    *user_data = system->userData;
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2SystemLock(uintptr_t system_handle) {
    const auto self = std::this_thread::get_id();
    std::unique_lock lock(SystemLockMutex());
    auto& locks = SystemLocks();
    SystemLockReleased().wait(lock, [&] {
        const auto found = locks.find(system_handle);
        return found == locks.end() || found->second.depth == 0 || found->second.owner == self;
    });
    const auto found = locks.find(system_handle);
    if (found == locks.end()) return SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE;
    found->second.owner = self;
    found->second.depth++;
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2SystemUnlock(uintptr_t system_handle) {
    std::lock_guard lock(SystemLockMutex());
    const auto found = SystemLocks().find(system_handle);
    if (found == SystemLocks().end()) return SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE;
    ReleaseSystemLock(found->second);
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2SystemRender(uintptr_t system_handle, const Ngs2RenderBufferInfo* buffer_info, uint32_t num_buffer_info) {
    const Ngs2Lock lock;
    auto* system = Ngs2FindSystem(system_handle);
    while (system != nullptr && Ngs2ExclusiveElsewhere()) {
        Ngs2WaitOnce();
        system = Ngs2FindSystem(system_handle);
    }
    if (system == nullptr) return SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE;
    if (buffer_info == nullptr || num_buffer_info == 0) APS5_INVALID_ARG_EX;
    SystemLockState* state = nullptr;
    {
        const auto self = std::this_thread::get_id();
        std::lock_guard locks(SystemLockMutex());
        auto& found = SystemLocks().at(system_handle);
        if (found.depth != 0 && found.owner != self) {
            Ngs2RenderSilence(*system, buffer_info, num_buffer_info);
            return SCE_NGS2_OK;
        }
        found.owner = self;
        found.depth++;
        state = &found;
    }
    Ngs2EnterExclusive();
    system->renderDepth++;
    struct Release {
        SystemLockState* state;
        Ngs2System* system;
        ~Release() {
            system->renderDepth--;
            Ngs2LeaveExclusive();
            Ngs2NotifyWaiters();
            std::lock_guard locks(SystemLockMutex());
            ReleaseSystemLock(*state);
        }
    } release{state, system};
    Ngs2RenderSystem(*system, buffer_info, num_buffer_info);
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2SystemResetOption(Ngs2SystemOption* option) {
    if (option == nullptr) APS5_INVALID_ARG_EX;
    *option = DefaultSystemOption();
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2ReportRegisterHandler(uint32_t report_type, Ngs2ReportHandler handler, uintptr_t user_data, Ngs2Handle* out_handle) {
    if (out_handle == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    if (handler == nullptr) APS5_INVALID_ARG_EX;
    const Ngs2Lock lock;
    auto* registration = new Ngs2ReportRegistration{report_type, handler, user_data};
    ReportRegistrations().push_back(registration);
    *out_handle = reinterpret_cast<Ngs2Handle>(registration);
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2ReportUnregisterHandler(Ngs2Handle report_handle) {
    const Ngs2Lock lock;
    auto& registrations = ReportRegistrations();
    const auto found = std::find(registrations.begin(), registrations.end(), reinterpret_cast<Ngs2ReportRegistration*>(report_handle));
    if (found == registrations.end()) ngs2_stop("NGS2: unregistering a report handler that is not registered");
    Ngs2ReportRegistration* registration = *found;
    registrations.erase(found);
    delete registration;
    return SCE_NGS2_OK;
}

}

#pragma GCC visibility pop

// Diagnostics for a hang report (runtime_ngs2_dump, from the thread dump hotkey): the voices in use
// and the last voice events. Recorded under the NGS2 lock; the dump only reads.
namespace {
struct Ngs2TraceEntry {
    std::uint64_t ms;
    const Ngs2Voice* voice;
    const char* what;
    std::uint32_t value;
    std::uint32_t repeats; // the same entry again (stream blocks every grain)
};
constexpr std::size_t TRACE_SIZE = 256;
struct Ngs2TraceRing {
    Ngs2TraceEntry entries[TRACE_SIZE];
    std::size_t next = 0;
};
Ngs2TraceRing trace_small, trace_large; // racks of up to 16 voices (streams, movie) / the others
std::uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<std::uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}
} // namespace

// SANCTUARY_NGS2_STREAM_TRACE=1 (diagnostics): the game's calls on stream voices (racks of up to 16
// sampler voices: music, speech) in the log. Repeated block additions are summed into one line.
bool Ngs2StreamTraced(const Ngs2Voice& voice) {
    static const bool enabled = [] {
        const char* env = std::getenv("SANCTUARY_NGS2_STREAM_TRACE");
        return env && *env == '1';
    }();
    return enabled && voice.rack && voice.rack->rackId == SCE_NGS2_RACK_ID_SAMPLER && voice.rack->voices.size() <= 16;
}

void Ngs2StreamTrace(Ngs2Voice& voice, const char* format, ...) {
    static const std::uint64_t start = NowMs();
    char text[256];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    if (voice.tracedAdds) {
        std::printf("NGS2 stream %+.3f %p: %u block adds, %llu samples\n", (NowMs() - start) / 1000.0, static_cast<const void*>(&voice),
                    voice.tracedAdds, static_cast<unsigned long long>(voice.tracedSamples));
        voice.tracedAdds = 0;
        voice.tracedSamples = 0;
    }
    std::printf("NGS2 stream %+.3f %p: %s (state 0x%x flags 0x%x blocks %zu decoded %llu)\n", (NowMs() - start) / 1000.0,
                static_cast<const void*>(&voice), text, static_cast<unsigned>(voice.state), voice.stateFlags, voice.blocks.size(),
                static_cast<unsigned long long>(voice.decodedSamples));
    std::fflush(stdout);
}

void Ngs2Trace(const Ngs2Voice& voice, const char* what, std::uint32_t value) {
    if (voice.rack && voice.rack->rackId != SCE_NGS2_RACK_ID_SAMPLER && voice.rack->rackId != SCE_NGS2_RACK_ID_CUSTOM_SAMPLER) return;
    auto& ring = voice.rack && voice.rack->voices.size() <= 16 ? trace_small : trace_large;
    auto* trace_entries = ring.entries;
    auto& trace_next = ring.next;
    // Several streams feed blocks at once: an entry repeated within the last 8 is counted there.
    for (std::size_t back = 1; back <= 8 && back <= trace_next; ++back) {
        auto& last = trace_entries[(trace_next - back) % TRACE_SIZE];
        if (last.voice == &voice && last.what == what && last.value == value) {
            last.ms = NowMs();
            ++last.repeats;
            return;
        }
    }
    trace_entries[trace_next++ % TRACE_SIZE] = {NowMs(), &voice, what, value, 0};
}

extern "C" void runtime_ngs2_dump(FILE* out) {
    // Taken if free within 200 ms; otherwise read as is (a report, not game state).
    bool locked = false;
    for (int i = 0; i < 20 && !(locked = Ngs2Mutex().try_lock()); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    const std::uint64_t now = NowMs();
    std::fprintf(out, "NGS2 dump%s: %zu systems\n", locked ? "" : " (lock busy, unsynchronized)", Systems().size());
    for (const auto* system : Systems()) {
        std::fprintf(out, " system uid=%u renders=%lld rate=%u grain=%u\n", system->uid, static_cast<long long>(system->renderCount),
                     system->option.sample_rate, system->option.num_grain_samples);
        for (const auto* rack : system->racks) {
            unsigned used = 0;
            for (const auto& voice : rack->voices) used += voice.state != Ngs2PlayState::Empty;
            std::fprintf(out, "  rack id=0x%x '%s' voices=%zu in use=%u\n", rack->rackId, rack->name, rack->voices.size(), used);
            if (rack->rackId != SCE_NGS2_RACK_ID_SAMPLER && rack->rackId != SCE_NGS2_RACK_ID_CUSTOM_SAMPLER) continue;
            for (const auto& voice : rack->voices) {
                if (voice.state == Ngs2PlayState::Empty) continue;
                std::fprintf(out, "   voice %p state=0x%x flags=0x%x type=0x%x ch=%u rate=%u pitch=%.3f blocks=%zu accepts=%d ports=%zu cb=0x%x env=%zu/%zu%s decoded=%llu\n",
                             static_cast<const void*>(&voice), static_cast<unsigned>(voice.state), voice.stateFlags, voice.waveformType,
                             voice.channels, voice.sampleRate, voice.pitch, voice.blocks.size(), voice.acceptsBlocks ? 1 : 0,
                             voice.ports.size(), voice.callbackFlags, voice.envelope.forward.size(), voice.envelope.release.size(),
                             voice.envelope.releasing ? " releasing" : "", static_cast<unsigned long long>(voice.decodedSamples));
                if (!voice.blocks.empty()) {
                    const auto& b = voice.blocks.front();
                    std::fprintf(out, "    front block: size=%llu samples=%u skip=%u repeats=%u/%u cursor=%u streaming=%d available=%llu\n",
                                 static_cast<unsigned long long>(b.info.data_size), b.info.num_samples, b.info.num_skip_samples,
                                 b.numRepeated, b.info.num_repeats, b.cursor, b.streaming ? 1 : 0,
                                 static_cast<unsigned long long>(b.availableFrames));
                }
            }
        }
    }
    for (auto* ring : {&trace_large, &trace_small}) {
    auto* trace_entries = ring->entries;
    const std::size_t trace_next = ring->next;
    std::fprintf(out, " last sampler voice events, %s (ms before now):\n", ring == &trace_small ? "streams" : "sound effects");
    const std::size_t count = trace_next < TRACE_SIZE ? trace_next : TRACE_SIZE;
    for (std::size_t i = trace_next - count; i < trace_next; ++i) {
        const auto& e = trace_entries[i % TRACE_SIZE];
        std::fprintf(out, "  -%llu %p %s 0x%x", static_cast<unsigned long long>(now - e.ms), static_cast<const void*>(e.voice), e.what, e.value);
        if (e.repeats) std::fprintf(out, " (x%u, time of the last)", e.repeats + 1);
        std::fputc('\n', out);
    }
    }
    std::fflush(out);
    if (locked) Ngs2Mutex().unlock();
}
