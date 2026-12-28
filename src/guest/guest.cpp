#include "guest.hpp"
#include "aot/backend.hpp"
#include "aot/camera.hpp"
#include "aot/glyphs.hpp"
#include "aot/world.hpp"
#include "gl/city_vertices.hpp"
#include <emmintrin.h>
#include "input/keyboard.hpp"
#include "input/navigation.hpp"
#include "guest/settings_overlay.hpp"
#include "guest/scene_camera.hpp"
#include "guest/scene_actors.hpp"
#include "guest/reflection.hpp"
#include "guest/sea_extension.hpp"
#include <deque>
#include "gl/format.hpp"
#include "gl/indices.hpp"
#include "mac/rbtree.hpp"
#include "mac/session_files.hpp"
#include <optional>
#include <memory>
#include <stdexcept>
#include <sstream>
#include <unordered_map>
#include <chrono>
#include <algorithm>
#include <array>
#include <unordered_set>
#include <cstring>
#include <windows.h>
#include <bcrypt.h>
#include <Xinput.h>
#include <cmath>
#include <filesystem>
#include <cctype>
#include <iomanip>
#include <map>

namespace guest {
namespace {
// The platform adapters only see 32-bit guest addresses and values.
class Cpu {
    const Query& query;
    uint32_t pixelFormat = 0;
    const PlayIntro& play;
    const Submit& submit;
    const DrawUi& drawUi;
    const PlayAudio& playAudio;
    uint32_t warmups = 0, batches = 0;
    std::unordered_map<uint32_t, uint32_t> magFilters, wrapS, wrapT;
    const mac::DatReader& dat;
    mac::DatCache streetPacks;
    std::unordered_map<uint32_t, mac::DatStream> files;
    uint64_t fileBytes = 0, bytesRead = 0;
    static constexpr uint32_t fileCookie = 0x74616467;
    mac::SessionFiles sessionFiles;
    uint64_t openCount = 0;
    unsigned firstId = 0, lastId = 0;
    unsigned emptyReads = 0;
    uint32_t recentStream = 0;
    uint32_t context = 0, current = 0, drawable = 0;
    int32_t interval = 0;
    uint32_t opacity = 1, updateSerial = 0;
    bool multithreaded = false;
    bool fixedSize = false;
    uint32_t backWidth = 0, backHeight = 0;
    wire::Display surface{};
    uint32_t pendingDisplay = 0, requestedMode = 0;
    uint32_t mainScreen = 0;
    struct Timer {
        double delay;
        uint32_t target, selector, info;
        bool repeat;
    };
    std::unordered_map<uint32_t, Timer> timers;
    struct Pending {
        double due;
        uint32_t target, sel, param;
    };
    double virtualTime = 0;
    std::vector<Pending> pending;
    std::vector<std::string> called;
    uint32_t introPath = 0, movie = 0, movieView = 0, movieDelegate = 0;
    bool movieBound = false, controls = true, muted = false;
    bool played = false;
    uint32_t endNotice = 0;
    bool acceptsTouch = false, aspect = true;
    uint32_t backgroundColor = 0;
    float fade[7]{};
    uint32_t glLocks = 0;
    uint32_t notifications = 0, workspace = 0, wsNotifications = 0;
    struct Observer {
        uint32_t center, object, selector, notification, source;
    };
    std::vector<Observer> observers;
    uint32_t trackingId = 0;
    std::unordered_set<uint32_t> tracking;
    std::unordered_map<uint32_t, uint32_t> parents, autoSizing;
    std::unordered_map<uint32_t, int> extraRefs;
    std::vector<uint32_t> deferredReleases;
    std::unordered_map<uint32_t, uint32_t> firstResponder;
    std::unordered_set<uint32_t> dirty, hidden;
    uint32_t appPolicy = 0, presentation = 0, menu = 0;
    std::unordered_map<uint32_t, bool> mouseIgnored, canMove;
    std::unordered_map<uint32_t, uint32_t> collections, styles;
    bool appActive = false;
    uint32_t cursorHidden = 0;
    float cursorPos[2] = {};
    uint32_t newObject(const char* type) {
        auto ref = allocate(16);
        instances.emplace(ref, type);
        return ref;
    }
    struct Link {
        uint32_t callback = 0, user = 0;
        bool running = false;
    };
    std::unordered_map<uint32_t, Link> links;
    Backend machine;
    // Synthetic import slots are shared with rust/image.rs.
    std::vector<std::string> names{"GMV_inputReset", "GMV_loadNext", "GMV_camera", "GMV_noticeElapsed",
                                   "GMV_world", "GMV_glyph"};
    GlyphCache glyphs;
    MouseCamera mouseCamera;
    unsigned loadSteps = 0;
    std::chrono::steady_clock::time_point loadDeadline{};
    std::optional<std::chrono::steady_clock::time_point> noticeStart;
    struct ExitHandler {
        uint32_t fn, arg, dso;
    };
    std::vector<ExitHandler> handlers;
    uint32_t streams = 0, logs = 0;
    std::unordered_set<uint32_t> stdStreams;
    std::string lastMessage;
    uint32_t offlineRequests = 0;
    uint32_t randomState = 1;
    uint32_t nextHeap = heap;
    std::map<uint32_t, uint32_t> freeBlocks;
    bool releaseBlock(uint32_t addr) {
        auto it = allocations.find(addr);
        if (it == allocations.end())
            return false;
        auto bytes = it->second;
        allocations.erase(it);
        auto right = freeBlocks.lower_bound(addr);
        if (right != freeBlocks.end() && addr + bytes == right->first) {
            bytes += right->second;
            right = freeBlocks.erase(right);
        }
        if (right != freeBlocks.begin()) {
            auto left = std::prev(right);
            if (left->first + left->second == addr) {
                addr = left->first;
                bytes += left->second;
                freeBlocks.erase(left);
            }
        }
        freeBlocks.emplace(addr, bytes);
        return true;
    }
    std::unordered_set<uint32_t> held;
    std::unordered_map<uint32_t, uint32_t> allocations;
    std::unordered_set<uint32_t> pools;
    uint32_t emptyStringRep = 0;
    bool joystickStarted = false;
    uint32_t sdl = 0;
    std::unordered_map<uint32_t, uint32_t> keyNames;
    uint32_t sink = 0, unit = 0;
    bool initialized = false, audioRunning = false;
    std::unordered_map<uint32_t, std::vector<uint8_t>> audioProperties;
    using AudioClock = std::chrono::steady_clock;
    AudioClock::time_point nextMix{};
    AudioClock::time_point audioSubmitAfter{};
    std::optional<wire::Audio> pendingAudio;
    uint32_t mixCallback = 0, mixUser = 0, mixThread = 0;
    uint64_t mixedFrames = 0, audibleBlocks = 0, storyAudio = 0;
    bool pcm16 = false;
    std::string audioCall(const std::string& name, uint32_t& pc, uint32_t sp) {
        const auto ref = word(sp + 4);
        if (name == "_AudioComponentFindNext") {
            auto desc = word(sp + 8);
            if (word(desc) != 0x61756f75)
                return "unsupported audio component type";
            if (!sink)
                sink = allocate(16);
            return completeCall(pc, sp, ref ? 0 : sink);
        }
        if (name == "_AudioComponentInstanceNew" && ref == sink && sink && !unit) {
            unit = allocate(16);
            machine.write(word(sp + 8), &unit, 4);
        } else if (!unit || ref != unit)
            return "invalid audio instance";
        else if (name == "_AudioUnitInitialize")
            initialized = true;
        else if (name == "_AudioUnitUninitialize") {
            initialized = false;
            audioRunning = false;
        } else if (name == "_AudioOutputUnitStart" && initialized) {
            if (!pcm16 || !mixCallback)
                return "missing AudioUnit format or callback";
            nextMix = {};
            audioRunning = true;
        } else if (name == "_AudioOutputUnitStop")
            audioRunning = false;
        else if (name == "_AudioComponentInstanceDispose") {
            audioProperties.clear();
            initialized = audioRunning = pcm16 = false;
            mixCallback = mixUser = 0;
            unit = 0;
        } else if (name == "_AudioUnitSetProperty" || name == "_AudioUnitGetProperty") {
            const auto prop = word(sp + 8), scope = word(sp + 12), bus = word(sp + 16), data = word(sp + 20),
                       n = word(sp + 24);
            if (bus || scope > 2 || prop > 4096)
                return "invalid audio property";
            auto& entry = audioProperties[prop + scope * 65536];
            if (name == "_AudioUnitSetProperty") {
                if (n > 1024 || n == 0)
                    return "invalid audio property size";
                entry.resize(n);
                machine.read(data, entry.data(), n);
                if (prop == 8 && scope == 1) {
                    // AudioStreamBasicDescription, packed signed little-endian stereo.
                    double rate = 0;
                    if (n != 40)
                        return "invalid AudioUnit format size";
                    std::memcpy(&rate, entry.data(), 8);
                    pcm16 = rate == wire::Audio::rate && word(data + 8) == 0x6c70636d &&
                            word(data + 12) == 12 && word(data + 16) == 4 && word(data + 20) == 1 &&
                            word(data + 24) == 4 && word(data + 28) == 2 && word(data + 32) == 16;
                    if (!pcm16)
                        return "unsupported AudioUnit format";
                } else if (prop == 23 && scope == 0) {
                    if (n != 8)
                        return "invalid AudioUnit callback size";
                    mixCallback = word(data);
                    mixUser = word(data + 4);
                }
            } else {
                if (entry.empty() && prop == 8) {
                    double sampleRate = wire::Audio::rate;
                    uint32_t fields[] = {0x6c70636d, 9, 8, 1, 8, 2, 32, 0};
                    entry.resize(40);
                    std::memcpy(entry.data(), &sampleRate, 8);
                    std::memcpy(entry.data() + 8, fields, 32);
                }
                if (entry.empty() && prop == 14) {
                    uint32_t maxFrames = wire::Audio::frames;
                    entry.resize(4);
                    std::memcpy(entry.data(), &maxFrames, 4);
                }
                if (entry.empty())
                    return "unsupported audio property " + std::to_string(prop);
                const uint32_t written = static_cast<uint32_t>(entry.size());
                if (written > word(n))
                    return "short audio output";
                machine.write(data, entry.data(), written);
                machine.write(n, &written, 4);
            }
        } else
            return name;
        return completeCall(pc, sp, 0);
    }
    int unicode = 0;
    unsigned eventPumps = 0;
    std::unordered_map<uint32_t, uint32_t> attributes;
    std::string caption;
    std::chrono::steady_clock::time_point started;
    int showCursor = 1;
    uint32_t pads = 0;
    static constexpr uint32_t primaryDisplay = 1;
    DEVMODEW screen{};
    bool displayQueried = false;
    uint32_t currentMode = 0;
    std::unordered_map<uint32_t, uint32_t> numbers;
    struct Mode {
        uint32_t w, h, hz, bits;
    };
    std::vector<uint32_t> displayModes;
    std::unordered_map<uint32_t, Mode> modes;
    std::unordered_map<uint32_t, std::vector<uint32_t>> arrays;
    std::unordered_set<uint32_t> owned;
    uint32_t displayMode(Mode mode) {
        auto p = allocate(16);
        modes[p] = mode;
        return p;
    }
    std::unordered_map<uint32_t, uint32_t> joystickHandles;
    // Virtual workers use disjoint stacks and CPU registers, sharing guest memory.
    struct Thread {
        uint64_t wake = 0;
        bool timed = false;
        std::optional<Context> state;
        uint32_t pc = 0, sp = 0, wait = 0, lock = 0, gl = 0;
        std::unordered_map<uint32_t, uint32_t> tls;
    };
    std::array<Thread, 10> threads;
    Context initialState;
    struct JumpTarget {
        uint32_t tid, pc, sp, ebx, esi, edi, ebp;
    };
    std::unordered_map<uint32_t, JumpTarget> jumps;
    uint32_t tid = 1, threadCount = 1;
    std::unordered_map<uint32_t, uint32_t> owners;
    bool yieldNow = false;
    uint64_t guestMicros = 0;
    // The mixer executes on a virtual pthread with its own stack and TLS.
    // It may call libc and wait on the game's locks just like a resource worker.
    // Only the finished samples are sent to the desktop audio device.
    static constexpr uint32_t mixBase = 0x34000000, mixData = mixBase + 128;
    void scheduleMix() {
        if (pendingAudio) {
            if (AudioClock::now() < audioSubmitAfter)
                return;
            sendAudio();
        }
        if (!played || !audioRunning || tid == mixThread ||
            (mixThread && threads[mixThread].pc) || AudioClock::now() < nextMix)
            return;
        if (!mixThread) {
            if (threadCount + 1 >= threads.size())
                throw std::runtime_error("audio worker count limit");
            machine.map(mixBase, stackSize, readable | writable);
            mixThread = ++threadCount;
        }
        auto& t = threads[mixThread];
        t.state.reset();
        t.wake = 0;
        t.pc = mixCallback;
        t.sp = mixBase + stackSize - 36;
        // Darwin i386 AURenderCallback: refCon, flags, AudioTimeStamp,
        // output bus, frame count and a single interleaved AudioBufferList.
        machine.fill(mixBase, 0, 128 + sizeof(wire::Audio::pcm));
        const double time = static_cast<double>(mixedFrames);
        const uint32_t sampleTimeValid = 1;
        machine.write(mixBase + 8, &time, sizeof time);
        machine.write(mixBase + 8 + 56, &sampleTimeValid, 4);
        const uint32_t list[] = {1, wire::Audio::channels, sizeof(wire::Audio::pcm), mixData};
        machine.write(mixBase + 80, list, sizeof list);
        const uint32_t args[] = {returned,    mixUser, mixBase, mixBase + 8, 0, wire::Audio::frames,
                                 mixBase + 80};
        machine.write(t.sp, args, sizeof args);
    }
    void finishMix() {
        if (!audioRunning)
            return;
        auto& block = pendingAudio.emplace();
        if (!reg(Reg::eax) && !(word(mixBase) & 0x10))
            machine.read(mixData, block.pcm.data(), sizeof block.pcm);
        mixedFrames += wire::Audio::frames;
        if (std::any_of(block.pcm.begin(), block.pcm.end(), [](auto v) { return v != 0; })) {
            ++audibleBlocks;
            if (phase == wire::Phase::story)
                ++storyAudio;
        }
        // A synchronous audio request can otherwise consume the whole
        // simulation lead before the game samples its frame clock. Keep
        // just this completed block until the renderer can accept it.
        if (AudioClock::now() >= audioSubmitAfter)
            sendAudio();
    }
    void sendAudio() {
        const auto queued = playAudio(*pendingAudio);
        pendingAudio.reset();
        const auto now = AudioClock::now();
        constexpr auto period =
            std::chrono::nanoseconds(1000000000LL * wire::Audio::frames / wire::Audio::rate);
        // Prebuffer a few blocks, then follow device consumption. A slow
        // renderer must not force the mixer to replay a long backlog.
        if (queued && queued < 4)
            nextMix = now;
        else if (queued > 4)
            nextMix = now + 2 * period;
        else
            nextMix = std::max(nextMix + period, now);
    }
    void saveThread(uint32_t pc) {
        auto& t = threads.at(tid);
        if (!t.state)
            t.state.emplace();
        machine.save(*t.state);
        t.pc = pc;
        t.gl = current;
    }
    bool switchThread(uint32_t& pc) {
        scheduleMix();
        uint64_t soonest = UINT64_MAX;
        for (auto& t : threads)
            if (t.pc && (!t.wait || t.timed) && (!t.lock || !mutexDepth[t.lock]))
                soonest = std::min(soonest, t.wake);
        if (soonest == UINT64_MAX)
            return false;
        guestMicros = std::max(guestMicros, soonest);
        for (uint32_t step = 1; step <= threadCount; ++step) {
            auto id = 1 + (tid + step - 1) % threadCount;
            auto& t = threads.at(id);
            if (!t.pc || (t.wait && !t.timed) || (t.lock && mutexDepth[t.lock]) || t.wake > guestMicros)
                continue;
            if (id != tid) {
                saveThread(pc);
                if (t.state)
                    machine.restore(*t.state);
                else {
                    machine.restore(initialState);
                    machine.set(Reg::esp, t.sp);
                }
                threads.at(tid).tls.swap(tls);
                t.tls.swap(tls);
                pc = t.pc;
                tid = id;
                current = t.gl;
            }
            if (t.timed) {
                const uint32_t timedOut = 60; // Darwin ETIMEDOUT
                machine.set(Reg::eax, timedOut);
                t.timed = false;
                t.wait = 0;
            }
            if (t.lock) {
                owners[t.lock] = tid;
                mutexDepth[t.lock] = 1;
                t.lock = 0;
            }
            return true;
        }
        return false;
    }
    std::unordered_map<uint32_t, unsigned> mutexDepth;
    std::unordered_map<uint32_t, uint32_t> mutexAttributes;
    std::unordered_set<uint32_t> recursive;
    std::unordered_set<uint32_t> conditions;
    std::unordered_map<uint32_t, uint32_t> tls;
    uint32_t nextKey = 1;
    struct Sched {
        int policy = 1, priority = 31;
        uint32_t stackBytes = stackSize, detached = 0, inherit = 0;
    };
    Sched scheduler;
    std::unordered_map<uint32_t, Sched> threadAttrs;
    struct Method {
        uint32_t selector, implementation;
    };
    struct ClassInfo {
        uint32_t descriptor, size;
        std::unordered_map<std::string, Method> methods;
    };
    std::unordered_map<std::string, ClassInfo> classes;
    std::unordered_map<uint32_t, std::string> instances;
    bool appStarted = false;
    uint32_t application = 0, delegate = 0, bundle = 0;
    struct Rect {
        float x, y, w, h;
    };
    struct Window {
        Rect frame{};
        uint32_t style = 0, backing = 0, delegate = 0, view = 0, title = 0;
        bool deferred = false, visible = false, mouseMove = false, releaseOnClose = true, opaque = true,
             shadow = true;
        uint32_t background = 0, level = 0;
        bool liveResize = true, restorable = true, hideOnDeactivate = false;
    };
    uint32_t mainWindow = 0;
    std::unordered_map<uint32_t, Window> windows;
    std::unordered_map<uint32_t, Rect> views;
    Rect rectangle(uint32_t address) {
        Rect rect{};
        machine.read(address, &rect, sizeof rect);
        if (!std::isfinite(rect.x) || !std::isfinite(rect.y) || !std::isfinite(rect.w) ||
            !std::isfinite(rect.h) || rect.w < 0 || rect.h < 0 || rect.w > 32768 || rect.h > 32768)
            throw std::runtime_error("invalid window dimensions " + std::to_string(rect.w) + "x" +
                                     std::to_string(rect.h) + " origin=" + std::to_string(rect.x) + "," +
                                     std::to_string(rect.y));
        return rect;
    }
    std::unordered_map<uint32_t, std::string> strings;
    uint32_t defaults = 0;
    uint32_t infoDictionary = 0, fileManager = 0;
    std::unordered_set<std::string> dirs{"/User",
                                         "/User/Documents",
                                         "/User/Library",
                                         "/User/Library/Caches",
                                         "/User/Library/Application Support",
                                         "/User/tmp"};
    uint32_t errorSlot = 0;
    void errorCode(uint32_t value) {
        if (!errorSlot)
            errorSlot = allocate(4);
        machine.write(errorSlot, &value, 4);
    }
    bool userPath(const std::string& p) const {
        return p.starts_with("/User/") && p.find("..") == std::string::npos && p.size() < 1024;
    }
    uint32_t infoValue(uint32_t key) {
        auto k = stringValue(key);
        if (k == "CFBundleIdentifier")
            return newString("com.gameloft.gangstar2mac");
        if (k == "CFBundleVersion" || k == "CFBundleShortVersionString")
            return newString("1.0.0");
        if (k == "CFBundleExecutable" || k == "CFBundleName" || k == "CFBundleDisplayName")
            return newString("GangstarMV");
        throw std::runtime_error("unknown bundle property " + k);
    }
    bool configured = false;
    uint32_t number(uint32_t value) {
        const auto ptr = allocate(16);
        numbers[ptr] = value;
        instances.emplace(ptr, "NSNumber");
        return ptr;
    }
    std::unordered_map<std::string, uint32_t> prefs;
    std::unordered_map<std::string, uint32_t> synchronizedPrefs;
    // Handle a restricted set of NSString conversions one at a time. Guest
    // format strings never go to a host printf or a native va_list.
    std::string formatString(uint32_t format, uint32_t args) {
        const auto spec = stringValue(format);
        std::string output;
        for (size_t i = 0; i < spec.size(); ++i) {
            if (spec[i] != '%') {
                output += spec[i];
                continue;
            }
            if (++i >= spec.size())
                throw std::runtime_error("incomplete NSString format");
            if (spec[i] == '%') {
                output += '%';
                continue;
            }
            const auto value = word(args);
            args += 4;
            switch (spec[i]) {
            case '@':
                output += value ? stringValue(value) : "(null)";
                break;
            case 's':
                output += cString(value);
                break;
            case 'i':
            case 'd':
                output += std::to_string(static_cast<int32_t>(value));
                break;
            case 'u':
                output += std::to_string(value);
                break;
            default:
                throw std::runtime_error(std::string("unsupported NSString conversion %") + spec[i]);
            }
            if (output.size() > 65536)
                throw std::runtime_error("NSString length limit");
        }
        return output;
    }
    uint32_t newString(std::string value, uint32_t obj = 0) {
        if (!obj)
            obj = allocate(16);
        if (strings.contains(obj))
            throw std::runtime_error("NSString already initialized");
        auto text = allocate(value.size() + 1);
        machine.write(text, value.c_str(), value.size() + 1);
        machine.write(obj + 8, &text, 4);
        instances.emplace(obj, "NSString");
        strings.emplace(obj, std::move(value));
        return obj;
    }
    std::string stringValue(uint32_t receiver) {
        if (!receiver)
            return {};
        if (auto it = strings.find(receiver); it != strings.end())
            return it->second;
        auto text = stringAt(word(receiver + 8));
        return text.empty() ? stringAt(word(receiver + 4)) : text;
    }

    void readClasses(const mac::Image& image) {
        for (uint32_t i = 0; i < image.classCount; i++) {
            uint32_t descriptor = image.classes + i * 48;
            auto name = stringAt(word(descriptor + 8));
            auto& c = classes[name];
            c.descriptor = descriptor;
            c.size = word(descriptor + 20);
            const uint32_t list = word(descriptor + 28);
            if (!list)
                continue;
            const auto n = word(list + 4);
            if (n > 4096)
                throw std::runtime_error("invalid Objective-C method count");
            for (uint32_t k = 0; k < n; k++) {
                const auto pos = list + 8 + 12 * k;
                auto sel = word(pos);
                c.methods.emplace(stringAt(sel), Method{sel, word(pos + 8)});
            }
        }
    }
    uint32_t instance(const std::string& name) {
        auto& c = classes.at(name);
        if (c.size < 4 || c.size > 65536)
            throw std::runtime_error("invalid Objective-C instance size");
        auto ptr = allocate(c.size);
        machine.write(ptr, &c.descriptor, 4);
        instances.emplace(ptr, name);
        return ptr;
    }

    uint32_t reg(Reg which) const { return machine.reg(which); }
    uint32_t word(uint32_t p) const {
        uint32_t v = 0;
        machine.read(p, &v, sizeof v);
        return v;
    }
    std::string stringAt(uint32_t p) const {
        std::string s;
        for (unsigned i = 0; i < 100; i++) {
            char ch = 0;
            if (!machine.tryRead(p + i, &ch, 1) || ch < 32 || ch > 126)
                break;
            s += ch;
        }
        return s;
    }
    uint32_t allocate(uint64_t n) {
        const auto size = (std::max<uint64_t>(1, n) + 15) & ~uint64_t(15);
        if (n > heapSize)
            throw std::runtime_error("oversized allocation");
        if (played) {
            for (auto it = freeBlocks.begin(); it != freeBlocks.end(); ++it)
                if (it->second >= size) {
                    auto addr = it->first, remain = it->second - static_cast<uint32_t>(size);
                    freeBlocks.erase(it);
                    if (remain)
                        freeBlocks.emplace(addr + static_cast<uint32_t>(size), remain);
                    allocations.emplace(addr, static_cast<uint32_t>(size));
                    machine.fill(addr, 0, static_cast<uint32_t>(size));
                    return addr;
                }
        }
        if (size > heap + heapSize - nextHeap)
            throw std::runtime_error("guest heap limit requested=" + std::to_string(n) + " live=" +
                                     std::to_string(allocations.size()) + " DAT=" + std::to_string(lastId));
        const auto address = nextHeap;
        nextHeap += static_cast<uint32_t>(size);
        allocations.emplace(address, static_cast<uint32_t>(size));
        return address;
    }
    // The legacy i386 std::string points past three 32-bit metadata fields.
    // Each probe string owns an independent buffer. No host object crosses the ABI.
    std::string bytesAt(uint32_t p, uint32_t length) const {
        if (length > 65536)
            throw std::runtime_error("guest string length");
        std::string value(length, '\0');
        if (length)
            machine.read(p, value.data(), length);
        return value;
    }
    std::string cString(uint32_t p) const {
        std::string s;
        char part[64];
        while (s.size() < 65536) {
            const auto len = std::min<size_t>({sizeof part, 4096 - (p & 4095u), 65536 - s.size()});
            machine.read(p, part, len);
            const auto end = static_cast<const char*>(std::memchr(part, 0, len));
            if (end) {
                s.append(part, end - part);
                if (frameNo)
                    observeWidget(s);
                if (s.starts_with("widgetMainMenu.btnMain")) {
                    if (!menuHits++)
                        menuStart = swaps;
                }
                return s;
            }
            s.append(part, len);
            p += static_cast<uint32_t>(len);
        }
        throw std::runtime_error("unterminated guest string");
    }
    std::string cppString(uint32_t object) const {
        const auto p = word(object);
        return bytesAt(p, word(p - 12));
    }
    void storeString(uint32_t object, const std::string& s) {
        const auto n = static_cast<uint32_t>(s.size());
        auto rep = allocate(12ull + n + 1);
        const uint32_t fields[] = {n, n, 0};
        machine.write(rep, fields, sizeof fields);
        const auto ptr = rep + 12;
        machine.write(ptr, s.c_str(), n + 1);
        machine.write(object, &ptr, 4);
    }
    std::string cwd = "/Game/GangstarMV.app/Contents/Resources";
    std::string guestPath(std::string path) const {
        if (path.find(':') != std::string::npos || path.find('\\') != std::string::npos || path.size() > 1024)
            throw std::runtime_error("invalid virtual path");
        if (!path.starts_with('/'))
            path = cwd + "/" + path;
        while (path.starts_with("//"))
            path.erase(0, 1);
        path = std::filesystem::path(path).lexically_normal().generic_string();
        while (path.size() > 1 && path.back() == '/')
            path.pop_back();
        return path;
    }
    std::unordered_map<uint32_t, uint32_t> glStrings;
    std::array<uint32_t, 4> viewPort{0, 0, 1280, 720}, scissor{0, 0, 1280, 720};
    std::unordered_set<uint32_t> enabled;
    std::unordered_map<std::string, uint32_t> glFirst;
    std::array<float, 4> clearColor{};
    std::array<float, 4> backingColor{};
    bool uniformColor = false;
    double clearDepth = 1;
    wire::DepthRange depthRange{};
    bool reverseDepth = false;
    uint32_t clears = 0, swaps = 0;
    bool validTarget = false;
    unsigned repeats = 0, importTicks = 0, timerFrames = 0;
    uint32_t worldStart = 0, keyStep = 0, keyAt = 0;
    wire::Phase phase = wire::Phase::startup;
    bool projected = false, titleImage = false, menuSurface = false;

    uint32_t imageRevision = 0;
    using Kind = wire::InputKind;
    std::deque<wire::Input> inputs;
    input::KeyState keys;
    unsigned frameNo = 0, mouseEvents = 0, keyEvents = 0, navEvents = 0;
    unsigned menuFadeResets = 0, fadingWithButton = 0;
    unsigned lastPress = 0, lastRelease = 0, lastMove = 0;
    std::chrono::steady_clock::time_point pressedAt{}, movedAt{};
    mutable unsigned menuOpened = 0;
    input::Navigation nav;
    mutable input::Settings settings{sessionFiles.graphics};
    SettingsOverlay settingsOverlay{dat};
    wire::Graphics frameGraphics{};
    using Page = input::Page;
    mutable bool sawNewGameButton = false, skipLabel = false, dialog = false;
    bool loadingSave = false;
    mutable Page page = Page::main, pendingPage = Page::main;
    mutable unsigned menuReturns = 0, settingsVisits = 0, infoVisits = 0, confirmVisits = 0;
    mutable bool confirmYes = false;
    bool confirmedQuit() const { return phase >= wire::Phase::menu && confirmYes; }
    bool inSettings() const {
        return page == Page::settings &&
               (phase == wire::Phase::menu || (phase == wire::Phase::story && !cameraActive));
    }
    void observeWidget(std::string_view name) const {
        if (name == "widgetSkipScene.txtCutsceneSkipButton")
            skipLabel = true;
        if (name == "widgetSkipScene.whiteArrows")
            dialog = true;
        // The pause map uses the same confirmation dialog as the title
        // menu, but opening it does not change the story phase.
        if (name == "widgetConfirm" && page != Page::confirm) {
            page = Page::confirm;
            ++confirmVisits;
        } else if (page == Page::confirm &&
                   (name == "widgetConfirm.btnYes" || name == "widgetConfirm.btnNo")) {
            // The main menu is rebuilt before terminate: runs. Keep the
            // answer for this click even after the dialog has gone away.
            confirmYes = name == "widgetConfirm.btnYes";
            if (!confirmYes)
                page = Page::main;
        }
        // The pause map and OPTIONS both build widgetIGMenu. Only the
        // panel-specific widgets distinguish them, and the first panel
        // is built before the sidebar. Keep gameplay in the story phase.
        if (phase == wire::Phase::story) {
            if ((page == Page::main || page == Page::settings) && name.starts_with("widget")) {
                settings.observe(name);
                if (page == Page::main && settings.panel != input::Settings::Panel::none) {
                    page = Page::settings;
                    ++settingsVisits;
                    menuOpened = frameNo;
                } else if (page == Page::settings && settings.panel == input::Settings::Panel::none) {
                    page = Page::main;
                    ++menuReturns;
                }
            }
            return;
        }
        if (phase != wire::Phase::menu)
            return;
        if (page == Page::settings)
            settings.observe(name);
        if (name == "widgetMainMenu.btnMain%d") {
            if (page != Page::main)
                ++menuReturns;
            page = Page::main;
            pendingPage = Page::main;
            menuOpened = frameNo;
        } else if (name == "widgetIGMenu.groupBoutons.btnMenu%d" && page == Page::main) {
            page = pendingPage == Page::info ? Page::info : Page::settings;
            if (page == Page::info)
                ++infoVisits;
            else
                ++settingsVisits;
        } else if (page == Page::main && lastPress > menuOpened &&
                   (drag || (lastRelease >= lastPress && frameNo - lastRelease <= 3))) {
            if (name == "widgetMainMenu.btnMain1")
                sawNewGameButton = true;
            if (name == "widgetMainMenu.btnMain2")
                pendingPage = Page::settings;
            if (name == "widgetMainMenu.btnMain3")
                pendingPage = Page::info;
        }
    }
    uint32_t mouseObject = 0, inputView = 0;
    bool keyWindow = false, drag = false, rightDrag = false, rightEvent = false;
    bool cameraActive = false;
    SceneCameraCapture sceneCamera;
    SceneActors sceneActors;
    CitySun citySun;
    std::array<bool, 2> seaPass{};
    uint32_t seaDraws = 0;
    WorldSettings worldSettings{sceneActors.fades};
    wire::Look look{};
    unsigned cameraSamples = 0;
    // Front-end state at +0xc of the 1.0.0 singleton returned by 0x35d08.
    static constexpr uint32_t frontEndState = 0x94f30c;
    // The OS cursor stays hidden even in the menu. The verified 1.0.0
    // CursorGame draw routine tests two software cursor flags at +4 and +5.
    bool gameCursorHidden() const {
        uint32_t game = 0, cursor = 0;
        uint16_t flags = 0;
        return machine.tryRead(word(0x63e038), &game, sizeof game) && game &&
               machine.tryRead(uint64_t(game) + 0xd8, &cursor, sizeof cursor) && cursor &&
               machine.tryRead(uint64_t(cursor) + 4, &flags, sizeof flags) && !flags;
    }
    unsigned mx = 0, my = 0, nativeMouseY = 0;
    void enqueue(wire::Input next) {
        if (next.kind == Kind::none)
            return;
        if (next.kind == Kind::reset || inputs.size() >= 96) {
            inputs.clear();
            // Cancel a pending click away from the menu before releasing.
            if (drag) {
                inputs.push_back({Kind::motion, 640, 360});
                inputs.push_back({Kind::release, 640, 360});
            }
            if (rightDrag)
                inputs.push_back({Kind::rightRelease, 640, 360});
            for (unsigned i = 0; i < keys.held.size(); i++)
                if (keys.held[i])
                    inputs.push_back({Kind::keyUp, 0, 0, i});
            return;
        }
        if (next.kind == Kind::motion && !inputs.empty() && inputs.back().kind == Kind::motion)
            inputs.back() = next;
        else
            inputs.push_back(next);
    }
    // At SDL_PumpEvents the original Cocoa view receives its normal
    // notification on the game thread. Resolve by class and selector.
    std::string dispatchInput(uint32_t& pc, uint32_t sp, const char* selector, bool focus = false) {
        if (!mouseObject)
            mouseObject = newObject("NSEvent");
        if (!inputView || !views.contains(inputView))
            return "no EAGLView";
        const auto method = classes.at(focus ? "GameDelegate" : "EAGLView").methods.at(selector);
        // The i386 method takes self, _cmd and the event object. Its return
        // stub discards those three arguments and returns to the SDL caller.
        const uint32_t frame[] = {fpReturn + 16, focus ? delegate : inputView, method.selector,
                                  focus ? 0u : mouseObject};
        const uint32_t esp = sp - 16;
        machine.write(esp, frame, sizeof frame);
        machine.set(Reg::esp, esp);
        pc = method.implementation;

        return {};
    }

    using MenuSound = input::Settings::Sound;
    uint32_t menuSoundReturn = 0;
    static constexpr uint32_t menuSoundFrame = 32;
    std::string playMenuSound(uint32_t& pc, uint32_t sp, MenuSound sound) {
        // 1.0.0 OPTIONS tabs (0x16727e), VIDEO arrows (0x176e20) and the
        // keyboard pager (0x172ccf/0x172d86) all use the same sound manager.
        const auto slot = word(0x63e030);
        const auto manager = slot ? word(slot) : 0;
        if (!manager)
            return completeCall(pc, sp, 0);
        const uint32_t id = sound == MenuSound::tab ? 0x5a : 0x56;
        // Run the original non-positional sound call on the game thread.
        // Five cdecl arguments and two padding words keep the i386 alignment.
        const uint32_t frame[] = {menuSoundReturn, manager, id, 0, 0, 0, 0, 0};
        static_assert(sizeof frame == menuSoundFrame);
        machine.write(sp - menuSoundFrame, frame, sizeof frame);
        machine.set(Reg::esp, sp - menuSoundFrame);
        pc = 0x5fd5a;
        return {};
    }

    mutable uint32_t menuHits = 0, menuStart = 0;
    std::string swapDisplay(uint32_t& pc, uint32_t sp) {
        if (!validTarget) {
            if (swaps) {
                ++repeats;
                return completeCall(pc, sp, 0);
            }
            return "no open render pass";
        }
        ++swaps;
        if (titleImage && phase == wire::Phase::startup)
            phase = wire::Phase::loading;
        if (projected && phase == wire::Phase::loading) {
            worldStart = swaps;
            phase = wire::Phase::title;
        }
        if (phase == wire::Phase::title && menuHits && keyStep == 2 && menuSurface)
            phase = wire::Phase::menu;
        // A second press can arrive during the fade, and confirming New Game
        // rebuilds the menu. Neither the last button nor a pending drag tells
        // us whether the original game has already left the menu.
        else if (phase == wire::Phase::menu && !menuSurface && projected &&
                 (loadingSave || (page == Page::main && lastRelease && gameCursorHidden())))
            phase = wire::Phase::chapter;
        else if (phase == wire::Phase::chapter && projected && (loadingSave || (skipLabel && dialog)))
            phase = wire::Phase::story;
        titleImage = projected = menuSurface = false;
        // Waiting at the title is unbounded. Check progress only while
        // loading and after the player has asked to enter the menu.
        if ((phase < wire::Phase::title && swaps > 5000) ||
            (phase == wire::Phase::title && keyAt && swaps - keyAt > 300))
            return "original menu was not reached";
        if (phase >= wire::Phase::menu) {
            settingsOverlay.endFrame();
            ++frameNo;
        }

        cameraActive = phase == wire::Phase::story && gameCursorHidden();
        auto camera = sceneCamera.finish();
        if (camera.available()) {
            camera.timeMs = SceneActors::clockMs(machine);
            if (frameGraphics.enhancements.dayNightLighting)
                SceneActors::sky(machine, camera);
        }
        wire::Swap request{phase, 0, {}, cameraActive, camera};
        request.world = worldSettings.frame(machine, settings.options.enhancements, cameraActive);
        request.world.sea = seaDraws;
        // Even a very short frame must publish its PCM before the next swap.
        if (pendingAudio)
            sendAudio();
        const auto reply = submit(wire::Op::swap, {}, request);
        audioSubmitAfter = AudioClock::now() + std::chrono::microseconds(reply.inputLeadUs);
        settings.caps = reply.capabilities;
        settings.options.constrain(settings.caps);
        frameGraphics.constrain(settings.caps);
        // Commit only modes for which the host finished rendering a frame.
        if (phase >= wire::Phase::menu) {
            sessionFiles.rememberDisplay(surface);
            sessionFiles.rememberGraphics(frameGraphics);
        }
        mouseCamera.beginFrame(cameraActive && reply.input.kind != Kind::reset);
        // The first nonempty startup swap presents the content notice. The
        // desktop acknowledges the swap only after presenting the frame.
        if (phase == wire::Phase::startup && batches && !noticeStart)
            noticeStart = std::chrono::steady_clock::now();
        if (phase == wire::Phase::loading) {
            loadSteps = 0;
            loadDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(8);
        }
        if (!cameraActive || reply.input.kind == Kind::reset)
            look = {};
        else
            look.accumulate(reply.input.look.dx, reply.input.look.dy);
        auto sound = MenuSound::none;
        if (reply.input.kind == Kind::advanceTitle) {
            // Translate the one title action into an SDL Space down/up pair.
            // Never forward the initiating key to the menu's navigation.
            if (!keyAt)
                keyAt = swaps;
        } else {
            const bool dialogue = phase == wire::Phase::story && !cameraActive && word(frontEndState) == 2;
            const auto inputPage = phase == wire::Phase::menu || inSettings() ? page
                                   : dialogue                                 ? Page::dialogue
                                                                              : Page::other;
            auto action = nav.translate(reply.input, inputPage, sessionFiles.save.exists, settings);
            if (inputPage == Page::settings)
                sound = settings.handle(action);
            if (reply.input.kind == Kind::keyDown && action.kind != Kind::keyDown)
                ++navEvents;
            enqueue(action);
        }
        const bool done = reply.stop != 0;
        validTarget = false;
        if (done)
            return phase == wire::Phase::story  ? "original story presented"
                   : phase >= wire::Phase::menu ? "original menu presented"
                                                : "window closed";
        if (sound != MenuSound::none && audioRunning)
            return playMenuSound(pc, sp, sound);
        return completeCall(pc, sp, 0);
    }
    std::unordered_map<uint32_t, uint32_t> hints, pixelStore;
    std::array<uint32_t, 4> colorMask{1, 1, 1, 1};
    std::array<uint32_t, 2> blend{1, 0}, alphaFunc{0x207, 0};
    uint32_t matrixMode = 0x1700;
    using Mat = std::array<float, 16>;
    static constexpr Mat identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    std::unordered_map<uint32_t, std::vector<Mat>> matrices;
    std::unordered_map<std::string, std::vector<uint32_t>> gfxState;
    std::unordered_map<uint32_t, uint32_t> boundTextures;
    std::unordered_set<uint32_t> textureNames;
    struct Texture {
        uint32_t width = 0, height = 0, format = 0, type = 0;
        size_t stride = 0;
        std::vector<uint8_t> bytes;
        uint32_t revision = 0;
        bool dirty = true;
        uint32_t glyphPage = 0;
        TextScale density{};
    };
    std::unordered_map<uint32_t, Texture> images;
    std::unordered_set<uint32_t> texturedUnits;
    uint32_t currentColor = UINT32_MAX;
    uint32_t uploads = 0;
    uint32_t nextTex = 1;
    uint32_t nextBuffer = 1;
    struct Buffer {
        uint32_t ptr = 0, size = 0;
        bool mapped = false;
    };
    std::unordered_map<uint32_t, Buffer> buffers;
    std::unordered_map<uint32_t, uint32_t> bufferIds;
    struct Pointer {
        uint32_t count, type, stride, ptr, buffer;
    };
    std::unordered_map<uint32_t, Pointer> pointers;
    gl::VertexRemap vertexRemap;
    // Non-recursive draw assembly. Only the header needs resetting between
    // batches. Every live vertex, index and paint attribute is overwritten.
    wire::UiBatch drawScratch{};
    std::unordered_set<uint32_t> arraysEnabled;
    uint32_t glCalls = 0, activeTexture = 0x84c0, clientTexture = 0x84c0;
    uint32_t envMode = 0x2100, envRgb = 0x2100, envAlpha = 0x2100;
    uint64_t arrayAddress(uint32_t buf, uint64_t offset, size_t len) const {
        if (buf) {
            const auto& b = buffers.at(buf);
            if (b.mapped || offset + len > b.size)
                throw std::runtime_error("GPU buffer range");
            offset += b.ptr;
        }
        if (offset + len > UINT32_MAX)
            throw std::runtime_error("Array address overflow");
        return offset;
    }
    // Classify the full indexed draw so that small pieces produced by the
    // IPC vertex remap cannot leave holes in a large water surface.
    bool seaDraw(uint32_t addr, uint32_t count) {
        if (count < 3 || count > 20000 || !enabled.contains(0xbe2) || !enabled.contains(0xb71) ||
            blend[0] != 0x302 || blend[1] != 0x303 || !glFirst.contains("_glDepthMask") ||
            glFirst.at("_glDepthMask") || !arraysEnabled.contains(0x8074) || !pointers.contains(0x8074))
            return false;
        const auto& pos = pointers.at(0x8074);
        if (pos.count != 3 || pos.type != 0x1406)
            return false;
        const uint64_t stride = pos.stride ? pos.stride : 12;
        SeaBounds bounds;
        std::array<uint16_t, 256> indices;
        for (unsigned start = 0; start < count;) {
            const unsigned n = std::min(count - start, unsigned(indices.size()));
            machine.read(arrayAddress(bufferIds[0x8893], addr + start * 2, n * 2), indices.data(), n * 2);
            for (unsigned j = 0; j < n; ++j) {
                std::array<float, 3> point;
                machine.read(arrayAddress(pos.buffer, pos.ptr + indices[j] * stride, sizeof point),
                             point.data(), sizeof point);
                if (!bounds.include(point))
                    return false;
            }
            start += n;
        }
        return bounds.large();
    }
    std::string drawIndexed(uint32_t mode, uint32_t count, uint32_t type, uint32_t addr,
                            bool sequential = false) {
        if (!count)
            return {};
        if (sequential && uint64_t(addr) + count > 65536)
            return "vertex array range";
        if (count > 196608 || uint64_t(addr) + uint64_t(count) * 2 > UINT32_MAX || (mode == 1 && count % 2) ||
            (mode == 4 && count % 3))
            return "unsupported index count";
        const bool water =
            (frameGraphics.enhancements.reflections || frameGraphics.enhancements.extendedSea()) &&
            !sequential && type == 0x1403 && (mode == 4 || mode == 5) && seaDraw(addr, count);
        // Street geometry reuses many vertices. Fill both the 1536-index
        // and 512-unique-vertex budgets before starting another draw.
        for (;;) {
            gl::VertexRemap::Block block{};
            auto why = drawBlock(mode, std::min(count, 1536u), type, addr, sequential, water, block);
            if (!why.empty() || block.indices == count)
                return why;
            const auto step = block.advance(mode);
            addr += sequential ? step : step * 2;
            count -= step;
        }
    }
    std::string drawBlock(uint32_t mode, uint32_t count, uint32_t type, uint32_t addr, bool sequential,
                          bool water, gl::VertexRemap::Block& block) {
        const bool textured = texturedUnits.contains(0x84c0);
        const bool blended = enabled.contains(0xbe2);
        auto factors = [&](uint32_t a, uint32_t b) { return blend[0] == a && blend[1] == b; };
        const uint32_t blendMode = !blended || factors(1, 0)                ? 1
                                   : factors(0x302, 0x303)                  ? 0
                                   : factors(0x302, 1)                      ? 2
                                   : factors(1, 1)                          ? 3
                                   : factors(1, 0x303)                      ? 4
                                   : factors(0x306, 0) || factors(0, 0x300) ? 5
                                                                            : UINT32_MAX;
        const auto depthOp = glFirst.contains("_glDepthFunc") ? glFirst.at("_glDepthFunc") : 0x201u;
        const auto modulate = [&] {
            const auto& env = gfxState["_glTexEnvi33984/8960/8704"];
            return env.size() == 1 && env[0] == 0x2100;
        };
        if (!validTarget || !drawUi || !count || count > 1536 || type != 0x1403 ||
            (mode != 4 && mode != 5 && mode != 1 && mode != 3) ||
            viewPort != std::array<uint32_t, 4>{0, 0, surface.w, surface.h} || enabled.contains(0xb90) ||
            depthOp < 0x200 || depthOp > 0x207 ||
            (blended && (blendMode > 5 || glFirst["_glBlendEquation"] != 0x8006)) ||
            (textured && !modulate())) {
            std::ostringstream s;
            s << "viewport " << viewPort[0] << "," << viewPort[1] << " " << viewPort[2] << "x" << viewPort[3]
              << " backing=" << backWidth << "x" << backHeight << " ";
            s << "draw state " << mode << " n=" << count << " type=" << type << " buf=" << bufferIds[0x8893]
              << " blend=" << blend[0] << "/" << blend[1] << " valid=" << validTarget;
            for (auto k : enabled)
                s << " +" << k;
            if (!gfxState["_glTexEnvi33984/8960/8704"].empty())
                s << " env=" << gfxState["_glTexEnvi33984/8960/8704"][0];
            s << " active=" << activeTexture << " tex=" << boundTextures[0x84c0] << " mask=" << colorMask[0]
              << colorMask[1] << colorMask[2] << colorMask[3] << " cull=" << glFirst["_glCullFace"]
              << " front=" << glFirst["_glFrontFace"] << " depth=" << glFirst["_glDepthMask"] << "/"
              << glFirst["_glDepthFunc"];
            for (auto k : arraysEnabled) {
                auto a = pointers[k];
                s << " [" << k << ":" << a.type << "x" << a.count << " stride=" << a.stride
                  << " buf=" << a.buffer << "]";
            }
            if (!matrices[0x1701].empty()) {
                s << " proj=";
                for (auto v : matrices[0x1701].back())
                    s << v << ",";
            }
            for (auto& [k, v] : gfxState)
                if (k.starts_with("_glColor4")) {
                    s << " " << k;
                    for (auto c : v)
                        s << "." << c;
                }
            return s.str();
        }
        auto id = textured ? boundTextures[0x84c0] : UINT32_MAX;
        if (!textured && !images.contains(id))
            images[id] = {1, 1, 0x1906, 0x1401, 1, {255}, ++imageRevision, true};
        if (!images.contains(id))
            return "unbound indexed texture " + std::to_string(id);
        auto& im = images.at(id);
        using F = wire::ImageFormat;
        auto* batch = &drawScratch;
        wire::resetDraw(*batch);
        if (im.format == 0x1906 && im.type == 0x1401)
            batch->format = F::alpha;
        else if (im.format == 0x1908 && (im.type == 0x1401 || im.type == 0x8367 || im.type == 0x8035))
            batch->format = F::rgba;
        else if (im.format == 0x80e1 && (im.type == 0x1401 || im.type == 0x8367 || im.type == 0x8035))
            batch->format = F::bgra;
        else if (im.format == 0x83f3)
            batch->format = F::bc3;
        else if (im.format == 0x83f2)
            batch->format = F::bc2;
        else if (im.format == 0x83f1 || im.format == 0x83f0)
            batch->format = F::bc1;
        else
            return "indexed texture " + std::to_string(id) + " fmt=" + std::to_string(im.format) + "/" +
                   std::to_string(im.type) + " dims=" + std::to_string(im.width) + "x" +
                   std::to_string(im.height);
        batch->mode = mode;
        batch->depthRange = depthRange;
        batch->blend = blendMode;
        batch->x1 = surface.w;
        batch->y1 = surface.h;
        if (enabled.contains(0xbc0)) {
            if (alphaFunc[0] < 0x200 || alphaFunc[0] > 0x207)
                return "unknown alpha test";
            batch->alphaFunc = alphaFunc[0] - 0x1ff;
            std::memcpy(&batch->alphaRef, &alphaFunc[1], 4);
            batch->alphaRef = std::clamp(batch->alphaRef, 0.f, 1.f);
        }
        if (enabled.contains(0xc11)) {
            const int64_t x = static_cast<int32_t>(scissor[0]), y = static_cast<int32_t>(scissor[1]);
            auto clip = [](int64_t v, int64_t high) {
                return static_cast<uint32_t>(std::clamp<int64_t>(v, 0, high));
            };
            batch->x0 = clip(x, surface.w);
            batch->y0 = clip(surface.h - y - scissor[3], surface.h);
            batch->x1 = clip(x + scissor[2], surface.w);
            batch->y1 = clip(surface.h - y, surface.h);
        }
        if (enabled.contains(0xb71)) {
            batch->depthFunc = depthOp - 0x1ff;
            batch->depthWrite = !glFirst.contains("_glDepthMask") || glFirst.at("_glDepthMask");
        }
        if (enabled.contains(0xb44)) {
            const bool front = glFirst["_glCullFace"] == 0x404;
            batch->cull = front != (glFirst["_glFrontFace"] == 0x900) ? 2 : 1;
        }
        batch->w = im.width;
        batch->h = im.height;
        batch->texture = id;
        if (textured) {
            batch->repeat = (!wrapS.contains(id) || wrapS.at(id) == 0x2901 ? 1u : 0u) |
                            (!wrapT.contains(id) || wrapT.at(id) == 0x2901 ? 2u : 0u);
        }
        batch->linear = magFilters.contains(id) ? magFilters.at(id) == 0x2601 : 1;
        for (unsigned k = 0; k < 4; ++k)
            if (colorMask[k])
                batch->writeMask |= 1u << k;
        std::span<const uint8_t> payload;
        if (im.glyphPage) {
            const auto density = glyphs.owns(im.glyphPage, im.width, im.height)
                                     ? TextScale::forDisplay(surface)
                                     : TextScale{};
            if (density != im.density) {
                im.density = density;
                if (!im.dirty)
                    im.revision = ++imageRevision;
                im.dirty = true;
            }
            batch->w = density.extent(im.width);
            batch->h = density.extent(im.height);
            if (im.dirty && density != TextScale{}) {
                payload = glyphs.pixels(density);
                batch->dataBytes = static_cast<uint32_t>(payload.size());
            }
        }
        batch->revision = im.revision;
        std::vector<uint8_t> packed;
        if (im.dirty && payload.empty()) {
            const auto rows = batch->rows(), pitch = batch->pitch();
            if (pitch > im.stride || im.bytes.size() != rows * im.stride)
                return "missing UI texture data";
            batch->dataBytes = pitch * rows;
            if (pitch == im.stride && im.type != 0x8035)
                payload = im.bytes;
            else {
                packed.resize(batch->dataBytes);
                for (unsigned y = 0; y < rows; y++)
                    std::memcpy(packed.data() + y * pitch, im.bytes.data() + y * im.stride, pitch);
                // GL_UNSIGNED_INT_8_8_8_8 packs the first component in the high byte.
                if (im.type == 0x8035)
                    for (size_t k = 0; k < packed.size(); k += 4) {
                        std::swap(packed[k], packed[k + 3]);
                        std::swap(packed[k + 1], packed[k + 2]);
                    }
                payload = packed;
            }
        }
        // Gather referenced vertices only. The first index may be nonzero and
        // gaps in a client array do not contain consumable attributes.
        std::array<uint16_t, 512> source;
        const auto indices = std::span(batch->indices).first(count);
        if (sequential) {
            for (unsigned i = 0; i < count; ++i)
                indices[i] = static_cast<uint16_t>(addr + i);
            block = vertexRemap.compact(indices, source, mode);
        } else {
            const auto base = arrayAddress(bufferIds[0x8893], addr, indices.size_bytes());
            machine.read(base, indices.data(), indices.size_bytes());
            block = vertexRemap.indexed(uint32_t(base), indices, source, mode);
        }
        batch->indexCount = block.indices;
        batch->vertexCount = block.vertices;
        if (!batch->vertexCount)
            return "vertex limit " + std::to_string(count);

        // Resolve the GL layout and matrix stacks once per draw. Keep range
        // checks per referenced vertex, including non-contiguous client data.
        auto layout = [&](uint32_t key, uint32_t elements, uint32_t kind) {
            auto a = pointers.at(key);
            const bool shortVector = kind == 0x1406 && a.type == 0x1402;
            const bool floatColor = kind == 0x1401 && a.type == 0x1406;
            if (!arraysEnabled.contains(key) || a.count != elements ||
                (a.type != kind && !shortVector && !floatColor))
                throw std::runtime_error("Unexpected vertex layout key=" + std::to_string(key) +
                                         " type=" + std::to_string(a.type) + " x" + std::to_string(a.count));
            return a;
        };
        const auto dims = pointers.at(0x8074).count;
        if (dims < 2 || dims > 4)
            return "unsupported position size";
        const auto positions = layout(0x8074, dims, 0x1406);
        const auto coords =
            textured && arraysEnabled.contains(0x84c0) ? layout(0x84c0, 2, 0x1406) : Pointer{};
        const auto colors = arraysEnabled.contains(0x8076) ? layout(0x8076, 4, 0x1401) : Pointer{};
        // Validate the client array or VBO once for its referenced span.
        // Sparse arrays crossing mappings retain the per-element fallback.
        struct Stream {
            Pointer a;
            unsigned size, stride;
            const uint8_t* data;
        };
        auto stream = [&](Pointer a) -> Stream {
            const auto size = a.count * (a.type == 0x1402 ? 2u : a.type == 0x1406 ? 4u : 1u);
            const auto stride = a.stride ? a.stride : size;
            const uint8_t* data = nullptr;
            if (size) {
                const uint64_t length = uint64_t(block.lastIndex) * stride + size;
                const auto base = arrayAddress(a.buffer, a.ptr, length);
                data = machine.readPointer(base, length);
            }
            return {a, size, stride, data};
        };
        const auto position = stream(positions), coord = stream(coords), color = stream(colors);
        auto attr = [&](const Stream& s, uint32_t i, uint32_t kind, void* out) {
            const auto& a = s.a;
            const uint64_t offset = uint64_t(source[i]) * s.stride;
            auto read = [&](void* dst) {
                if (!s.data) {
                    machine.read(arrayAddress(a.buffer, offset + a.ptr, s.size), dst, s.size);
                    return;
                }
                // Constant widths let the compiler inline the common packed
                // color, UV and position loads, including unaligned streams.
                const auto* src = s.data + offset;
                switch (s.size) {
                case 3:
                    std::memcpy(dst, src, 3);
                    break;
                case 4: std::memcpy(dst, src, 4); break;
                case 6: std::memcpy(dst, src, 6); break;
                case 8: std::memcpy(dst, src, 8); break;
                case 12: std::memcpy(dst, src, 12); break;
                case 16: std::memcpy(dst, src, 16); break;
                default: throw std::runtime_error("Invalid vertex attribute width");
                }
            };
            if (a.type == kind)
                read(out);
            else if (a.type == 0x1402) {
                int16_t values[4]{};
                read(values);
                for (unsigned j = 0; j < a.count; ++j)
                    static_cast<float*>(out)[j] = values[j];
            } else {
                float values[4]{};
                read(values);
                for (unsigned j = 0; j < 4; ++j) {
                    if (!std::isfinite(values[j]))
                        throw std::runtime_error("Invalid vertex color");
                    static_cast<uint8_t*>(out)[j] =
                        static_cast<uint8_t>(std::clamp(values[j], 0.f, 1.f) * 255 + 0.5f);
                }
            }
        };
        auto matrix = [&](uint32_t key) -> const Mat* {
            auto it = matrices.find(key);
            return it == matrices.end() || it->second.empty() ? nullptr : &it->second.back();
        };
        const auto model = matrix(0x1700), projection = matrix(0x1701), texture = matrix(0x84c0);
        // The original switches to an orthographic transform for the entire HUD.
        // Use the homogeneous row, including perspective draws with depth disabled
        // and primitives whose first vertex happens to land at w = 1.
        auto perspective = [](const Mat* m) { return m && ((*m)[3] != 0 || (*m)[7] != 0 || (*m)[11] != 0); };
        batch->layer =
            perspective(projection) || perspective(model) ? wire::Layer::scene : wire::Layer::overlay;
        if ((frameGraphics.enhancements.dynamicShadows || frameGraphics.enhancements.npcFade()) &&
            mode >= 4 && perspective(projection) &&
            sceneActors.classify(machine, *batch,
                                 !sequential && arraysEnabled.contains(0x8075) && pointers.contains(0x8075),
                                 frameGraphics.enhancements.dynamicShadows != 0))
            return {};
        // At the original scene draw call EBX identifies the instance. Mesh
        // pointers alone alias e.g. the four wheels of one vehicle. Keep the
        // split index offset so large animated meshes match chunk by chunk.
        if (batch->layer == wire::Layer::scene && batch->depthWrite && batch->depthFunc) {
            batch->instance = machine.reg(Reg::ebx);
            batch->vertexStream = positions.ptr;
            batch->indexStream = addr;
            batch->firstVertex = source[0];
        }
        auto transform = [](const Mat* m, std::array<float, 4> v) {
            if (!m)
                return v;
            std::array<float, 4> r{};
            // One SIMD lane per row. Preserve the original column order and
            // the intermediate model-space rounding before projection.
            __m128 result = _mm_setzero_ps();
            for (unsigned col = 0; col < 4; ++col)
                result = _mm_add_ps(result, _mm_mul_ps(_mm_loadu_ps(m->data() + col * 4), _mm_set1_ps(v[col])));
            _mm_storeu_ps(r.data(), result);
            return r;
        };
        // Unit 1 on the original vehicle paint uses COMBINE/ADD for RGB
        // and MODULATE for alpha. Only those meshes carry the paint mask.
        auto paint = [&]() -> Texture* {
            if (sequential || mode < 4 || blended || !batch->depthWrite || !coords.count || !model ||
                !texturedUnits.contains(0x84c1) || !boundTextures.contains(0x84c1) || envMode != 0x8570 ||
                envRgb != 0x104 || envAlpha != 0x2100 || !arraysEnabled.contains(0x8075) ||
                !arraysEnabled.contains(0x84c1) || !pointers.contains(0x8075) || !pointers.contains(0x84c1))
                return nullptr;
            const auto second = boundTextures.at(0x84c1);
            const auto found = images.find(second);
            const auto& normal = pointers.at(0x8075);
            const auto& uv = pointers.at(0x84c1);
            if (found == images.end() || second == id || found->second.format != 0x83f3 ||
                normal.type != 0x1406 || normal.count != 3 || uv.type != 0x1406 || uv.count < 2 ||
                uv.count > 4)
                return nullptr;
            auto& map = found->second;
            const wire::Environment info{second, map.revision, map.width, map.height,
                                         map.dirty ? uint32_t(map.bytes.size()) : 0};
            if (!info.valid() || map.bytes.empty() || batch->dataBytes + info.dataBytes > wire::imageCapacity)
                return nullptr;
            const NormalTransform toEye(*model);
            const auto normals = stream(normal), uvStream = stream(uv);
            const auto* texMatrix = matrix(0x84c1);
            for (unsigned i = 0; i < batch->vertexCount; ++i) {
                std::array<float, 4> n{0, 0, 0, 1}, st{0, 0, 0, 1};
                attr(normals, i, 0x1406, n.data());
                attr(uvStream, i, 0x1406, st.data());
                if (!toEye.encode(n, transform(texMatrix, st), batch->gloss[i]))
                    return nullptr;
            }
            batch->reflector = wire::Reflector::vehicle;
            batch->environment = info;
            if (info.dataBytes) {
                if (payload.empty())
                    payload = map.bytes;
                else {
                    if (packed.empty())
                        packed.assign(payload.begin(), payload.end());
                    packed.insert(packed.end(), map.bytes.begin(), map.bytes.end());
                    payload = packed;
                }
                batch->dataBytes += info.dataBytes;
            }
            return &map;
        };
        Texture* environment = nullptr;
        if (frameGraphics.enhancements.reflections && perspective(projection) && (batch->writeMask & 7)) {
            if (water)
                batch->reflector = wire::Reflector::sea;
            else
                environment = paint();
        }
        const bool transformUV = texture && *texture != identity;
        auto& stretched = seaPass[batch->depthRange.minZ >= .25f];
        const bool extend = water && frameGraphics.enhancements.extendedSea() && !stretched &&
                            perspective(projection) && model && positions.stride == 24 &&
                            coords.stride == 24 && colors.stride == 24 && coords.type == 0x1406 &&
                            colors.type == 0x1401;
        std::vector<SeaExtension::Point> ocean;
        if (extend)
            ocean.reserve(batch->vertexCount);
        uint32_t first = 0;
        // Hoist the common layout and affine UV checks out of the vertex loop.
        // Sparse mappings, other layouts and ocean expansion use the generic path.
        if (!extend && position.data && coord.data && color.data && position.stride == coord.stride &&
            position.stride == color.stride && positions.type == 0x1406 && dims == 3 &&
            colors.type == 0x1401 && model && projection && wire::SceneCamera::perspective(*projection) &&
            texture && (*texture)[3] == 0 && (*texture)[7] == 0 && (*texture)[15] == 1 &&
            std::isfinite((*texture)[8]) && std::isfinite((*texture)[9]) && std::isfinite((*texture)[11])) {
            auto convert = [&](auto fn) {
                first = batch->vertexCount;
                fn(std::span(batch->vertices).first(first), source.data(), position.data,
                   coord.data, color.data, *model, *projection, *texture, reverseDepth);
            };
            if (position.stride == 24 && coords.type == 0x1402)
                convert(gl::cityVertices<24, int16_t>);
            else if (position.stride == 36 && coords.type == 0x1406)
                convert(gl::cityVertices<36, float>);
            else if (position.stride == 24 && coords.type == 0x1406)
                convert(gl::cityVertices<24, float>);
        }
        for (uint32_t i = first; i < batch->vertexCount; ++i) {
            auto& v = batch->vertices[i];
            std::array<float, 4> pos{0, 0, 0, 1}, uv{0, 0, 0, 1};
            attr(position, i, 0x1406, pos.data());
            if (coords.count)
                attr(coord, i, 0x1406, uv.data());
            if (colors.count)
                attr(color, i, 0x1401, &v.color);
            else
                v.color = currentColor;
            if (extend)
                ocean.push_back(pos);
            pos = transform(projection, transform(model, pos));
            if (transformUV)
                uv = transform(texture, uv);
            if (uv[3] != 1)
                return "perspective UI transform";
            v.x = pos[0];
            v.y = pos[1];
            v.w = pos[3];
            // Keep the entire clip volume until rasterization. Only reverse
            // clip Z for a descending GL range. The viewport applies the range.
            v.z = (reverseDepth ? pos[3] - pos[2] : pos[3] + pos[2]) * 0.5f;
            v.u = uv[0];
            v.v = uv[1];
        }
        const float night = frameGraphics.enhancements.dayNightLighting && perspective(projection)
                                ? sceneActors.nightWeight(machine)
                                : 0.f;
        if (night && mode == 4) {
            const bool light0 = enabled.contains(0xb50) && enabled.contains(0x4000) && citySun.valid();
            const bool material = light0 && enabled.contains(0xb57) && colors.type == 0x1401;
            const auto normal = arraysEnabled.contains(0x8075) && pointers.contains(0x8075)
                                    ? pointers.at(0x8075)
                                    : Pointer{};
            const bool sector = material && positions.stride == 24 && coords.type == 0x1402 &&
                                (normal.type == 0x1400 || (!normal.count && batch->coverageCandidate()));
            // Distant world meshes have no active sector node. Require the
            // unmodified view matrix and the far pass's float vertex layout.
            const bool distant = material && positions.stride == 36 && coords.type == 0x1406 &&
                                 normal.type == 0x1406 && batch->depthRange.minZ >= .25f &&
                                 batch->depthFunc == 2 && batch->coverageCandidate() &&
                                 sceneCamera.worldSpace(model);
            auto vertices = std::span(batch->vertices).first(batch->vertexCount);
            if (light0 && !colors.count && normal.count && !enabled.contains(0xb57) &&
                CitySun::shoreFoam(*batch)) {
                const auto tint = citySun.shadeFoam(currentColor, night);
                for (auto& v : vertices)
                    v.color = tint;
            } else if (distant || sceneActors.city(machine, *batch, sector)) {
                const auto light = batch->depthFunc == 2 ? citySun.cutoutLight() : citySun;
                const auto normals = stream(normal);
                for (unsigned i = 0; i < vertices.size(); ++i) {
                    auto& tint = vertices[i].color;
                    if (distant) {
                        std::array<float, 3> n{};
                        attr(normals, i, 0x1406, n.data());
                        tint = light.shadeFloat(tint, n, night);
                    } else {
                        // A missing normal on a lit cutout leaves ambient only.
                        std::array<int8_t, 3> n{};
                        if (normal.count)
                            attr(normals, i, 0x1400, n.data());
                        tint = light.shade(tint, n, night);
                    }
                }
            }
        }
        // The host's DrawUi callback checks every batch before writing IPC.
        // Keep extended diagnostics on the general path, without scanning
        // the whole converted city twice before the same submission.
        if (!first && !batch->valid(1, surface)) {
            std::ostringstream info;
            info << "invalid draw " << batch->texture << " " << batch->w << "x" << batch->h
                 << " rev=" << batch->revision << " mask=" << batch->writeMask << " n=" << batch->vertexCount
                 << " " << batch->indexCount << " depth=" << batch->depthFunc << "/" << batch->depthWrite
                 << " cull=" << batch->cull;
            for (unsigned i = 0; i < batch->vertexCount; ++i) {
                auto& v = batch->vertices[i];
                for (float f : {v.x, v.y, v.z, v.w, v.u, v.v})
                    if (!std::isfinite(f) || std::abs(f) > 16777216.f) {
                        info << " vertex=" << source[i] << ":" << v.x << " " << v.y << " " << v.z << " "
                             << v.w << " " << v.u << " " << v.v;
                        return info.str();
                    }
            }
            return info.str();
        }
        if (batch->format == F::bc3 && im.width >= 1024 && im.height >= 512)
            titleImage = true;
        if (batch->layer == wire::Layer::scene) {
            sceneCamera.draw(model, projection, batch->depthRange.minZ);
            projected = true;
        }
        if (batch->menuLayer())
            menuSurface = true;
        if (phase >= wire::Phase::menu && batch->layer == wire::Layer::overlay)
            settingsOverlay.alignSlider(*batch);
        if (batch->layer == wire::Layer::overlay &&
            ((inSettings() && settings.visible()) ||
             (phase == wire::Phase::menu && page == Page::main && settingsOverlay.slidingOut())))
            settingsOverlay.draw(*batch, payload, settings, float(my) - nativeMouseY, surface, drawUi);
        else
            drawUi(*batch, payload);
        if (extend && SeaExtension::build(*batch, ocean, *model, *projection, reverseDepth, transform) &&
            batch->valid(1, surface)) {
            drawUi(*batch, {});
            sceneCamera.draw(model, projection, batch->depthRange.minZ);
            ++batches;
            ++seaDraws;
            stretched = true;
        }
        im.dirty = false;
        if (environment)
            environment->dirty = false;
        ++batches;
        uniformColor = false;
        return {};
    }
    std::string gfx(const std::string& name, uint32_t& pc, uint32_t sp) {
        if (!current)
            return "no current context for " + name;
        ++glCalls;
        auto arg = [&](uint32_t i) { return word(sp + 4 + i * 4); };
        const auto p = arg(0);
        uint32_t result = 0;
        if (name == "_glGetString") {
            if (!glStrings.contains(p)) {
                const char* value =
                    p == 0x1f00   ? "GMV"
                    : p == 0x1f01 ? "GMV D3D12 startup adapter"
                    : p == 0x1f02 ? "1.3 GMV (partial)"
                    : p == 0x1f03
                        ? "GL_ARB_multitexture GL_ARB_texture_compression "
                          "GL_ARB_texture_non_power_of_two GL_EXT_texture_compression_s3tc "
                          "GL_EXT_texture_compression_dxt1"
                        : nullptr;
                if (!value)
                    return "glGetString " + std::to_string(p);
                glStrings[p] = word(newString(value) + 8);
            }
            result = glStrings[p];
        } else if (name == "_glGetIntegerv" || name == "_glGetFloatv") {
            std::array<uint32_t, 4> data{};
            uint32_t n = 1;
            switch (p) {
            case 0x0ba2:
                data = viewPort;
                n = 4;
                break;
            case 0x0c10:
                data = scissor;
                n = 4;
                break;
            case 0xd33:
                data[0] = 4096;
                break;
            case 0x0d3a:
                data = {4096, 4096};
                n = 2;
                break;
            case 0xd31:
                data[0] = 8;
                break;
            case 0xd32:
                data[0] = 6;
                break;
            case 0xd52:
            case 0xd53:
            case 0xd54:
            case 0xd55:
                data[0] = 8;
                break;
            case 0xd56:
                data[0] = 24;
                break;
            case 0xd57:
                data[0] = 0;
                break;
            case 0x80a8: // GL_SAMPLE_BUFFERS
                data[0] = settings.options.samples() > 1;
                break;
            case 0x80a9: // GL_SAMPLES
                data[0] = settings.options.samples() > 1 ? settings.options.samples() : 0;
                break;
            case 0x84e2:
            case 0x8872:
                data[0] = 4;
                break;
            case 0x84e0:
                data[0] = activeTexture;
                break;
            case 0x84e1:
                data[0] = clientTexture;
                break;
            case 0x84ff:
                data[0] = settings.options.anisotropy;
                break;
            case 0xb12:
            case 0xb22:
            case 0x846d:
            case 0x846e:
                data = {1, 1};
                n = 2;
                break;
            case 0x86a2:
                data[0] = 1;
                break;
            case 0x86a3:
                data[0] = 0x83f3;
                break;
            default:
                return name + " parameter=" + std::to_string(p);
            }
            if (name == "_glGetFloatv") {
                for (unsigned i = 0; i < n; ++i) {
                    float value = static_cast<float>(data[i]);
                    std::memcpy(&data[i], &value, 4);
                }
            }
            machine.write(arg(1), data.data(), n * 4);
        } else if (name == "_glClear") {
            surface = {backWidth, backHeight, mainWindow && windows.at(mainWindow).style == 0};
            if ((phase < wire::Phase::title && clears >= 16384u) || !p || (p & ~0x4500u) ||
                (enabled.contains(0xc11) && scissor != std::array<uint32_t, 4>{0, 0, surface.w, surface.h}))
                return "unsupported clear mask " + std::to_string(p) + " scissor " +
                       std::to_string(scissor[2]) + "x" + std::to_string(scissor[3]);
            if (!played || !context)
                return "inactive context";
            frameGraphics = settings.options;
            wire::Clear cmd{p,
                            glFirst["_glClearStencil"],
                            static_cast<float>(clearDepth),
                            clearColor,
                            surface,
                            frameGraphics};
            if (p & 0x4000) {
                sceneCamera.clear();
                sceneActors.clear();
                seaPass = {};
                for (unsigned i = 0; i < 4; ++i)
                    if (!colorMask[i]) {
                        if (!uniformColor)
                            return "masked clear of a nonuniform target " + std::to_string(i);
                        cmd.color[i] = backingColor[i];
                    }
                backingColor = cmd.color;
                uniformColor = true;
            }
            if (glFirst.contains("_glDepthMask") && !glFirst.at("_glDepthMask"))
                cmd.mask &= ~0x100u;
            if (!cmd.mask)
                return completeCall(pc, sp, 0);
            if (!cmd.valid())
                return "unsupported clear values";
            submit(wire::Op::clear, cmd, {});
            ++clears;
            validTarget = true;
        } else if (name == "_glClearColor") {
            machine.read(sp + 4, clearColor.data(), 16);
        } else if (name == "_glClearDepth") {
            machine.read(sp + 4, &clearDepth, 8);
        } else if (name == "_glColorMask") {
            for (unsigned i = 0; i < 4; i++)
                colorMask[i] = arg(i) & 255;
        } else if (name == "_glHint") {
            hints[p] = arg(1);
        } else if (name == "_glPixelStorei") {
            pixelStore[p] = arg(1);
        } else if (name == "_glBlendFunc") {
            blend = {p, arg(1)};
        } else if (name == "_glAlphaFunc") {
            alphaFunc = {p, arg(1)};
        } else if (name == "_glMatrixMode") {
            matrixMode = p;
        } else if (name == "_glLoadIdentity" || name == "_glLoadMatrixf" || name == "_glMultMatrixf" ||
                   name == "_glPushMatrix" || name == "_glPopMatrix" || name == "_glOrtho") {
            auto& stackM = matrices[matrixMode == 0x1702 ? activeTexture : matrixMode];
            if (stackM.empty())
                stackM.push_back(identity);
            if (name == "_glPushMatrix") {
                if (stackM.size() >= 32)
                    return "matrix stack overflow";
                stackM.push_back(stackM.back());
            } else if (name == "_glPopMatrix") {
                if (stackM.size() == 1)
                    return "matrix stack underflow";
                stackM.pop_back();
            } else if (name == "_glLoadIdentity")
                stackM.back() = identity;
            else {
                Mat right = identity;
                if (name == "_glOrtho") {
                    double d[6];
                    machine.read(sp + 4, d, sizeof d);
                    for (unsigned i = 0; i < 3; ++i) {
                        const double lo = d[i * 2], hi = d[i * 2 + 1];
                        if (hi == lo)
                            return "invalid projection";
                        right[5 * i] = static_cast<float>((i == 2 ? -2. : 2.) / (hi - lo));
                        right[12 + i] = static_cast<float>(-(hi + lo) / (hi - lo));
                    }
                } else
                    machine.read(p, right.data(), sizeof right);
                if (name == "_glLoadMatrixf") {
                    stackM.back() = right;
                    if (matrixMode == 0x1700)
                        sceneCamera.loadModelView(word(sp), right);
                } else {
                    Mat out{};
                    for (unsigned i = 0; i < 4; ++i)
                        for (unsigned j = 0; j < 4; ++j)
                            for (unsigned k = 0; k < 4; ++k)
                                out[4 * i + j] += stackM.back()[4 * k + j] * right[4 * i + k];
                    stackM.back() = out;
                }
            }
        } else if (name == "_glBindBuffer" && (p == 0x8892 || p == 0x8893 || p == 0x88eb || p == 0x88ec)) {
            bufferIds[p] = arg(1);
            if (arg(1))
                buffers.try_emplace(arg(1));
        } else if (name == "_glBindFramebufferEXT" || name == "_glBindRenderbufferEXT") {
            if (arg(1))
                return "nondefault frame target";
            bufferIds[p] = 0;
        } else if (name == "_glGenBuffers" || name == "_glDeleteBuffers") {
            if (p > 4096)
                return "buffer count limit";
            for (unsigned i = 0; i < p; i++) {
                auto addr = arg(1) + 4 * i;
                if (name == "_glGenBuffers") {
                    while (buffers.contains(nextBuffer))
                        ++nextBuffer;
                    buffers[nextBuffer] = {};
                    machine.write(addr, &nextBuffer, 4);
                    ++nextBuffer;
                } else {
                    auto id = word(addr);
                    if (auto it = buffers.find(id); it != buffers.end() && it->second.ptr)
                        releaseBlock(it->second.ptr);
                    buffers.erase(id);
                    for (auto& pair : bufferIds)
                        if (pair.second == id)
                            pair.second = 0;
                }
            }
        } else if (name == "_glBufferData" || name == "_glBufferSubData" || name == "_glMapBuffer" ||
                   name == "_glUnmapBuffer") {
            if (!bufferIds[p])
                return "no bound buffer";
            auto& b = buffers.at(bufferIds[p]);
            if (name == "_glMapBuffer") {
                b.mapped = true;
                result = b.ptr;
            } else if (name == "_glUnmapBuffer") {
                result = b.mapped;
                b.mapped = false;
            } else {
                bool replace = name == "_glBufferData";
                auto offset = replace ? 0 : arg(1), size = replace ? arg(1) : arg(2),
                     src = replace ? arg(2) : arg(3);
                if (replace) {
                    if (b.ptr)
                        releaseBlock(b.ptr);
                    b = {allocate(size), size, false};
                }
                if (offset > b.size || size > b.size - offset)
                    return "buffer range";
                if (size && src)
                    machine.move(b.ptr + offset, src, size);
            }
        } else if (name == "_glVertexPointer" || name == "_glTexCoordPointer" || name == "_glColorPointer") {
            pointers[name == "_glVertexPointer"  ? 0x8074
                     : name == "_glColorPointer" ? 0x8076
                                                 : clientTexture] = {p, arg(1), arg(2), arg(3),
                                                                     bufferIds[0x8892]};
        } else if (name == "_glNormalPointer") {
            pointers[0x8075] = {3, p, arg(1), arg(2), bufferIds[0x8892]};
        } else if (name == "_glTexImage2D" || name == "_glCompressedTexImage2D") {
            const bool bc = name == "_glCompressedTexImage2D";
            const auto id = boundTextures[activeTexture], level = arg(1), w = arg(3), h = arg(4);
            const auto format = arg(bc ? 2 : 6), type = bc ? 0 : arg(7), src = arg(bc ? 7 : 8);
            std::ostringstream desc;
            desc << name << " tex=" << id << " level=" << level << " " << w << "x" << h << " fmt=0x"
                 << std::hex << format << "/" << type << " data=0x" << src;
            if (!id || p != 0xde1 || level > 12 || !w || !h || w > 4096 || h > 4096 || arg(5) ||
                bufferIds[0x88ec] || pixelStore[0xcf2] || pixelStore[0xcf3] || pixelStore[0xcf4])
                return desc.str();
            uint32_t stride = 0, rows = h;
            if (bc) {
                if (format != 0x83f3 && format != 0x83f2 && format != 0x83f1 && format != 0x83f0)
                    return desc.str();
                stride = ((w + 3) / 4) * (format >= 0x83f2 ? 16 : 8);
                rows = (h + 3) / 4;
                if (arg(6) != rows * stride)
                    return desc.str();
            } else {
                unsigned channels = (format == 0x1908 || format == 0x80e1)   ? 4
                                    : (format == 0x1907 || format == 0x80e0) ? 3
                                    : format == 0x190a                       ? 2
                                    : (format == 0x1906 || format == 0x1909) ? 1
                                                                             : 0;
                unsigned bytes =
                    type == 0x1401 ? channels
                    : (type == 0x8033 || type == 0x8034 || type == 0x8363 || type == 0x8365 || type == 0x8366)
                        ? 2
                    : (type == 0x8367 || type == 0x8035) ? 4
                                                         : 0;
                const auto alignment = pixelStore.contains(0xcf5) ? pixelStore.at(0xcf5) : 4u;
                if (!bytes || !channels || !alignment || alignment > 8 || (alignment & (alignment - 1)))
                    return desc.str();
                stride = (w * bytes + alignment - 1) & ~(alignment - 1);
            }
            if (level == 0) {
                ++uploads;
                const auto byteCount = size_t(rows) * stride;
                if ((!images.contains(id) && images.size() >= 1024) ||
                    byteCount > (format == 0x80e1 ? wire::imageCapacity : wire::textureCapacity))
                    return "startup texture limit";
                auto& im = images[id];
                im = {w, h, format, type, stride, {}, ++imageRevision, true};
                if (src) {
                    im.bytes.resize(byteCount);
                    machine.read(src, im.bytes.data(), im.bytes.size());
                }
            }
        } else if (name == "_glTexSubImage2D") {
            const auto id = boundTextures[activeTexture], x = arg(2), y = arg(3), w = arg(4), h = arg(5);
            if (p != 0xde1 || arg(1) || !images.contains(id))
                return "unavailable subimage";
            auto& im = images.at(id);
            const auto n = im.format == 0x1906 ? 1u : (im.format == 0x1908 || im.format == 0x80e1) ? 4u : 0u;
            if (!n || im.format != arg(6) || im.type != arg(7) ||
                (im.type != 0x1401 && !(n == 4 && (im.type == 0x8035 || im.type == 0x8367))) ||
                x > im.width || w > im.width - x || y > im.height || h > im.height - y)
                return "unsupported subimage " + std::to_string(im.format) + "/" + std::to_string(arg(6)) +
                       " type=" + std::to_string(arg(7));
            auto align = pixelStore.contains(0xcf5) ? pixelStore.at(0xcf5) : 4u;
            if (!align || align > 8 || (align & (align - 1)))
                return "invalid subimage alignment";
            const auto pixelWidth = pixelStore[0xcf2] ? pixelStore.at(0xcf2) : w;
            if (pixelWidth > 4096 || pixelStore[0xcf3] > 4096 || pixelStore[0xcf4] > 4096)
                return "subimage packing";
            const auto stride = (pixelWidth * n + align - 1) & ~(align - 1);
            auto ptr = arg(8);
            if (bufferIds[0x88ec]) {
                auto& b = buffers.at(bufferIds.at(0x88ec));
                if (b.mapped ||
                    uint64_t(ptr) + uint64_t(stride) * (pixelStore.at(0xcf3) + h) + pixelStore.at(0xcf4) * n >
                        b.size)
                    return "subimage PBO range";
                ptr += b.ptr;
            }
            ptr += stride * pixelStore[0xcf3] + pixelStore[0xcf4] * n;
            // Only the exact cache surface observed during glyph allocation.
            // Other GL_ALPHA textures, including solid UI geometry, stay native.
            const bool fullAlpha = n == 1 && im.width == w && im.height == h && stride == w;
            im.glyphPage = fullAlpha && glyphs.owns(ptr, w, h) ? ptr : 0;
            if (!im.glyphPage)
                im.density = {};
            im.dirty = true;
            im.revision = ++imageRevision;
            if (im.bytes.empty())
                im.bytes.resize(im.height * im.stride);
            for (uint32_t row = 0; row < h; ++row)
                machine.read(ptr + row * stride, im.bytes.data() + (y + row) * im.stride + x * n, w * n);
        } else if (name == "_glDrawElements" || name == "_glDrawArrays") {
            // A one-point warm-up has source ZERO, destination ONE, no
            // depth or stencil writes. It cannot change the framebuffer.
            if (name == "_glDrawArrays" && p == 0 && arg(2) == 1 && enabled.contains(0xbe2) && !blend[0] &&
                blend[1] == 1 && glFirst["_glBlendEquation"] == 0x8006 && !enabled.contains(0xb71) &&
                !enabled.contains(0xb90)) {
                ++warmups;
            } else {
                const bool array = name == "_glDrawArrays";
                auto why = array ? drawIndexed(p, arg(2), 0x1403, arg(1), true)
                                 : drawIndexed(p, arg(1), arg(2), arg(3));
                if (!why.empty())
                    return why;
            }
        } else if (name == "_glGenTextures" || name == "_glDeleteTextures") {
            if (p > 4096)
                return "texture count limit";
            for (unsigned i = 0; i < p; i++) {
                auto addr = arg(1) + 4 * i;
                if (name == "_glGenTextures") {
                    textureNames.insert(nextTex);
                    machine.write(addr, &nextTex, 4);
                    ++nextTex;
                } else {
                    const auto id = word(addr);
                    textureNames.erase(id);
                    images.erase(id);
                    for (auto& pair : boundTextures)
                        if (pair.second == id)
                            pair.second = 0;
                }
            }
        } else if (name == "_glBindTexture" && p == 0xde1) {
            boundTextures[activeTexture] = arg(1);
        } else if (name == "_glEnableClientState" || name == "_glDisableClientState") {
            auto key = p == 0x8078 ? clientTexture : p;
            if (name == "_glEnableClientState")
                arraysEnabled.insert(key);
            else
                arraysEnabled.erase(key);
        } else if (name == "_glClipPlane") {
            auto& values = gfxState[name + std::to_string(p)];
            values.resize(8);
            machine.read(arg(1), values.data(), 32);
        } else if (name == "_glStencilFunc" || name == "_glStencilOp" || name == "_glNormal3f") {
            gfxState[name] = {p, arg(1), arg(2)};
        } else if (name == "_glMultiTexCoord4f") {
            gfxState[name + std::to_string(p)] = {arg(1), arg(2), arg(3), arg(4)};
        } else if (name == "_glStencilMask") {
            glFirst[name] = p;
        } else if (name == "_glSampleCoverage") {
            gfxState[name] = {p, arg(1) & 255u};
        } else if (name == "_glColorMaterial" || name == "_glPolygonMode" || name == "_glPolygonOffset") {
            gfxState[name] = {p, arg(1)};
        } else if (name == "_glMaterialfv" || name == "_glLightfv" || name == "_glTexEnvfv") {
            auto& data = gfxState[name + std::to_string(p) + "/" + std::to_string(arg(1))];
            data.resize(arg(1) == 0x1204 ? 3 : 4);
            machine.read(arg(2), data.data(), 4 * data.size());
            if (name == "_glLightfv" && p == 0x4000) {
                const auto property = arg(1);
                auto* target = property == 0x1200   ? &citySun.ambient
                               : property == 0x1201 ? &citySun.diffuse
                               : property == 0x1203 ? &citySun.direction
                                                    : nullptr;
                if (target)
                    std::memcpy(target->data(), data.data(), sizeof *target);
            }
        } else if (name == "_glDepthRange") {
            double z[2];
            machine.read(sp + 4, z, sizeof z);
            if (!std::isfinite(z[0]) || !std::isfinite(z[1]))
                return "invalid GL depth range";
            for (double& value : z)
                value = std::clamp(value, 0., 1.);
            reverseDepth = z[0] > z[1];
            depthRange = {float(std::min(z[0], z[1])), float(std::max(z[0], z[1]))};
        } else if (name == "_glLightModeli" || name == "_glLightModelf" || name == "_glFogf" ||
                   name == "_glFogfv" || name == "_glLightModelfv" || name == "_glPointParameterf" ||
                   name == "_glPointParameterfv") {
            auto& d = gfxState[name + std::to_string(p)];
            if (name.ends_with('v')) {
                d.resize(p == 0x8129 ? 3 : (p == 0xb66 || p == 0xb53) ? 4 : 1);
                machine.read(arg(1), d.data(), 4 * d.size());
            } else
                d = {arg(1)};
        } else if (name == "_glTexEnvf" || name == "_glTexEnvi" || name == "_glTexParameteri" ||
                   name == "_glTexParameterf" || name == "_glMaterialf" || name == "_glLightf") {
            if (activeTexture == 0x84c1 && p == 0x2300 && (name == "_glTexEnvf" || name == "_glTexEnvi")) {
                auto value = arg(2);
                if (name == "_glTexEnvf") {
                    float f;
                    std::memcpy(&f, &value, sizeof f);
                    value = (f >= 0 && f <= 65535) ? uint32_t(f) : 0;
                }
                if (arg(1) == 0x2200)
                    envMode = value;
                if (arg(1) == 0x8571)
                    envRgb = value;
                if (arg(1) == 0x8572)
                    envAlpha = value;
            }
            if (name == "_glTexParameteri" && (arg(1) == 0x2802 || arg(1) == 0x2803))
                (arg(1) == 0x2802 ? wrapS : wrapT)[boundTextures[activeTexture]] = arg(2);
            if (name == "_glTexParameteri" && arg(1) == 0x2800)
                magFilters[boundTextures[activeTexture]] = arg(2);
            gfxState[name + std::to_string(activeTexture) + "/" + std::to_string(p) + "/" +
                     std::to_string(arg(1))] = {arg(2)};
        } else if (name == "_glColor4f" || name == "_glColor4ub" || name == "_glBlendColor") {
            gfxState[name] = {p, arg(1), arg(2), arg(3)};
            if (name != "_glBlendColor") {
                currentColor = 0;
                for (uint32_t i = 0; i < 4; ++i) {
                    uint32_t channel = arg(i);
                    if (name == "_glColor4f") {
                        float value;
                        std::memcpy(&value, &channel, 4);
                        if (!std::isfinite(value))
                            return "nonfinite color";
                        channel = static_cast<uint32_t>(std::clamp(value, 0.f, 1.f) * 255 + 0.5f);
                    }
                    currentColor |= (channel & 255) << (8 * i);
                }
            }
        } else if (name == "_glViewport" || name == "_glScissor") {
            auto& dst = name == "_glViewport" ? viewPort : scissor;
            dst = {p, arg(1), arg(2), arg(3)};
        } else if (name == "_glEnable" || name == "_glDisable") {
            if (p == 0xde1) {
                if (name == "_glEnable")
                    texturedUnits.insert(activeTexture);
                else
                    texturedUnits.erase(activeTexture);
            }
            if (name == "_glEnable")
                enabled.insert(p);
            else
                enabled.erase(p);
        } else if (name == "_glActiveTextureARB")
            activeTexture = p;
        else if (name == "_glClientActiveTextureARB")
            clientTexture = p;
        else if (name == "_glCullFace" || name == "_glFrontFace" || name == "_glShadeModel" ||
                 name == "_glBlendEquation" || name == "_glDepthFunc" || name == "_glDepthMask" ||
                 name == "_glClearStencil" || name == "_glPointSize" || name == "_glLineWidth")
            glFirst[name] = p;
        else if (name != "_glGetError" && name != "_glFlush")
            return name + " parameter=" + std::to_string(p) + " b=" + std::to_string(arg(1));
        return completeCall(pc, sp, result);
    }
    std::string printfText(uint32_t pattern, uint32_t args) {
        auto fmt = cString(pattern);
        std::string out;
        for (size_t i = 0; i < fmt.size(); ++i) {
            if (fmt[i] != '%') {
                out += fmt[i];
                continue;
            }
            if (fmt.at(++i) == '%') {
                out += '%';
                continue;
            }
            std::ostringstream s;
            if (fmt.at(i) == '-') {
                s << std::left;
                ++i;
            }
            if (fmt.at(i) == '0') {
                s << std::setfill('0') << std::internal;
                ++i;
            }
            auto number = [&]() {
                int n = 0;
                while (fmt.at(i) >= '0' && fmt.at(i) <= '9') {
                    n = 10 * n + fmt[i++] - '0';
                    if (n > 1024)
                        throw std::runtime_error("format width limit");
                }
                return n;
            };
            s << std::setw(number());
            int precision = -1;
            if (fmt.at(i) == '.') {
                ++i;
                precision = number();
                s << std::setprecision(precision);
            }
            if (fmt.at(i) == 'l' || fmt.at(i) == 'z')
                ++i;
            const auto value = word(args);
            switch (fmt.at(i)) {
            case 's': {
                auto str = cString(value);
                if (precision >= 0)
                    str = str.substr(0, precision);
                s << str;
                break;
            }
            case 'd':
            case 'i':
                s << static_cast<int32_t>(value);
                break;
            case 'c':
                s << static_cast<char>(value);
                break;
            case 'u':
                s << value;
                break;
            case 'X':
                s << std::uppercase;
                [[fallthrough]];
            case 'x':
                s << std::hex << value;
                break;
            case 'f':
            case 'g': {
                double v;
                machine.read(args, &v, 8);
                args += 4;
                if (fmt.at(i) == 'f')
                    s << std::fixed;
                s << v;
                break;
            }
            default:
                throw std::runtime_error("unsupported conversion in " + fmt.substr(0, 80));
            }
            args += 4;
            out += s.str();
            if (out.size() > 65536)
                throw std::runtime_error("format output limit");
        }
        return out;
    }
    bool mathCall(const std::string& name, uint32_t sp, uint32_t& pc) {
        struct Entry {
            const char* key;
            double (*fn)(double);
        };
        static const Entry unary[] = {{"_ceil", std::ceil}, {"_floor", std::floor}, {"_cos", std::cos},
                                      {"_sin", std::sin},   {"_sqrt", std::sqrt},   {"_tan", std::tan},
                                      {"_asin", std::asin}, {"_acos", std::acos},   {"_atan", std::atan},
                                      {"_log", std::log},   {"_log10", std::log10}, {"_log2", std::log2},
                                      {"_exp", std::exp},   {"_sinh", std::sinh},   {"_cosh", std::cosh},
                                      {"_tanh", std::tanh}, {"_fabs", std::fabs},   {"_round", std::round}};
        const bool single = name.ends_with('f');
        auto key = std::string_view(name);
        if (single)
            key.remove_suffix(1);
        auto argument = [&](unsigned i) {
            if (single) {
                float n;
                machine.read(sp + 4 + 4 * i, &n, 4);
                return static_cast<double>(n);
            }
            double d;
            machine.read(sp + 4 + 8 * i, &d, 8);
            return d;
        };
        double value = 0;
        if (key == "_lrint" || key == "_lround") {
            const auto v = argument(0);
            const auto n = key == "_lrint" ? std::nearbyint(v) : std::round(v);
            const int32_t r = n >= INT32_MIN && n <= INT32_MAX ? static_cast<int32_t>(n) : INT32_MIN;
            completeCall(pc, sp, static_cast<uint32_t>(r));
            return true;
        }
        if (key == "_atan2")
            value = std::atan2(argument(0), argument(1));
        else if (key == "_ldexp")
            value = std::ldexp(argument(0), static_cast<int>(word(sp + (single ? 8 : 12))));
        else if (key == "_fmin")
            value = std::fmin(argument(0), argument(1));
        else if (key == "_fmax")
            value = std::fmax(argument(0), argument(1));
        else if (key == "_pow")
            value = std::pow(argument(0), argument(1));
        else if (key == "_fmod")
            value = std::fmod(argument(0), argument(1));
        else {
            auto itr = std::find_if(std::begin(unary), std::end(unary), [&](auto e) { return key == e.key; });
            if (itr == std::end(unary))
                return false;
            value = itr->fn(argument(0));
        }
        if (single)
            value = static_cast<float>(value);
        machine.write(sp - 8, &value, 8);
        pc = fpReturn;
        return true;
    }
    // Startup issues hundreds of thousands of scalar reads. Dispatch them
    // directly, using the same stream cursor as seek, getc and guest ftell.
    std::string readStream(uint32_t& pc, uint32_t sp) {
        const auto key = word(sp + 16);
        auto it = files.find(key);
        if (it == files.end())
            return "_fread unknown guest stream";
        auto& stream = it->second;
        const auto size = word(sp + 8), count = word(sp + 12), offset = stream.pos;
        const auto len = stream.take(uint64_t(size) * count);
        recentStream = key;
        if (len) {
            emptyReads = 0;
            machine.write(word(sp + 4), stream.bytes.data() + offset, len);
            bytesRead += len;
        } else if (++emptyReads >= 2048)
            return "repeated EOF size=" + std::to_string(size) + " count=" + std::to_string(count) +
                   " pos=" + std::to_string(offset) + "/" + std::to_string(stream.bytes.size());
        machine.write(key + 4, &stream.pos, 4);
        return completeCall(pc, sp, len ? len / size : 0);
    }
    std::string platformCall(const std::string& name, uint32_t& pc) {
        const auto sp = reg(Reg::esp);
        if (name == "GMV_noticeElapsed") {
            const auto now = std::chrono::steady_clock::now();
            const auto elapsed =
                std::chrono::duration_cast<std::chrono::milliseconds>(now - noticeStart.value_or(now));
            machine.set(Reg::ebx, static_cast<uint32_t>(elapsed.count()));
            pc = 0x1b81f2;
            return {};
        }
        if (name == "GMV_loadNext") {
            // Step 3 walks the startup resource list twice, normally waiting
            // for a present between entries. Repeat the original call setup
            // while there is frame time left. All other stages yield as usual.
            const bool more = phase == wire::Phase::loading && reg(Reg::eax) == 3 && ++loadSteps < 8 &&
                              std::chrono::steady_clock::now() < loadDeadline;
            pc = more ? 0x1b5928 : 0x1b5956;
            return {};
        }
        if (name == "GMV_world") {
            pc = worldSettings.dispatch(machine, settings.options.enhancements);
            return {};
        }
        if (name == "GMV_glyph") {
            pc = glyphs.dispatch(machine, tid == 1);
            return {};
        }
        if (name == "GMV_camera") {
            pc = mouseCamera.dispatch(machine, cameraActive);
            return {};
        }
        // The guest RET already popped the sound callback's return address.
        if (name == "GMV_menuSoundReturn")
            return completeCall(pc, sp + menuSoundFrame - 4, 0);
        if (name == "GMV_inputReset") {
            // 1.0.0 CineFadeIn/Out call the input lock every tick, even
            // when only the street behind the menu is changing. Keep the
            // original lock and skip clearing the sampled button levels
            // only for those four callers with an idle front end.
            const auto caller = word(reg(Reg::ebp) + 4);
            if (phase == wire::Phase::menu && word(frontEndState) == 0 &&
                (caller == 0xcd90d || caller == 0xcd981 || caller == 0xcdae6 || caller == 0xcdb84)) {
                ++menuFadeResets;
                if (drag)
                    ++fadingWithButton;
                return completeCall(pc, sp, 0);
            }
            pc = 0x19d72; // Original reset, with the original cdecl stack.
            return {};
        }
        if (name.starts_with("_fread"))
            return readStream(pc, sp);
        if (name == "_exit" && confirmedQuit() && !word(sp + 4))
            return "menu quit";
        if (name == "___assert_rtn") {
            auto file = cString(word(sp + 8));
            return "guest assertion " + file.substr(file.find_last_of("/") + 1) + ":" +
                   std::to_string(word(sp + 12)) + " " + cString(word(sp + 16)).substr(0, 128);
        }
        if (name.starts_with("_gl"))
            return gfx(name, pc, sp);
        // Traffic and scene traversal take thousands of short locks per frame.
        // Dispatch them before the math and C++ library name searches.
        if (name == "_pthread_mutex_lock" || name == "_pthread_mutex_trylock") {
            const auto m = word(sp + 4);
            auto& depth = mutexDepth[m];
            if (depth && (!recursive.contains(m) || owners[m] != tid)) {
                if (name == "_pthread_mutex_trylock")
                    return completeCall(pc, sp, 16);
                if (owners[m] == tid)
                    return "self deadlock";
                threads.at(tid).lock = m;
                yieldNow = true;
            } else {
                owners[m] = tid;
                ++depth;
            }
            return completeCall(pc, sp, 0);
        }
        if (name == "_pthread_mutex_unlock") {
            const auto m = word(sp + 4);
            auto& depth = mutexDepth.at(m);
            if (!depth || owners[m] != tid)
                return "unbalanced unlock";
            --depth;
            return completeCall(pc, sp, 0);
        }
        // Roadside objects generate hundreds of these lookups per frame.
        // Keep widget observation in cString, including the terminating NUL.
        if (name == "_strchr") {
            const auto address = word(sp + 4);
            const auto key = static_cast<char>(word(sp + 8));
            const auto text = cString(address);
            const auto pos = key ? text.find(key) : text.size();
            return completeCall(pc, sp, pos == std::string::npos ? 0 : address + static_cast<uint32_t>(pos));
        }
        if (name == "_memcmp") {
            const auto a = word(sp + 4), b = word(sp + 8), n = word(sp + 12);
            if (n > 65536)
                return "guest comparison too long";
            if (!n)
                return completeCall(pc, sp, 0);
            const auto left = machine.readPointer(a, n), right = machine.readPointer(b, n);
            if (!left || !right)
                return "guest comparison outside mapped memory";
            const int cmp = std::memcmp(left, right, n);
            return completeCall(pc, sp, cmp < 0 ? UINT32_MAX : cmp > 0 ? 1 : 0);
        }
        // A restored fullscreen mode computes its virtual desktop bounds
        // before the logo movie asks for the first frame.
        if (mathCall(name, sp, pc))
            return {};
        uint32_t result = 0;
        // Object lifetimes and the small output-stream subset used by startup.
        if (name == "__ZNSaIcEC1Ev" || name == "__ZNSaIcEC1ERKS_" || name == "__ZNSaIcEC2ERKS_" ||
            name == "__ZNSaIcED1Ev" || name == "__ZNSaIcED2Ev") {
            // Standard allocator is stateless. Verify its guest storage exists.
            (void)word(word(sp + 4));
        } else if (name == "__ZNSsC1Ev" || name == "__ZNSs5clearEv") {
            storeString(word(sp + 4), {});
        } else if (name == "__ZNSsC1EPKcRKSaIcE" || name == "__ZNSsaSEPKc") {
            result = word(sp + 4);
            storeString(result, cString(word(sp + 8)));
        } else if (name == "__ZNSsC1ERKSs" || name == "__ZNSsaSERKSs" || name == "__ZNSs6assignERKSs") {
            result = word(sp + 4);
            storeString(result, cppString(word(sp + 8)));
        } else if (name == "__ZNSs6assignEPKcm") {
            result = word(sp + 4);
            storeString(result, bytesAt(word(sp + 8), word(sp + 12)));
        } else if (name == "__ZNSs6appendEPKc" || name == "__ZNSspLEPKc" || name == "__ZNSs6appendERKSs") {
            result = word(sp + 4);
            const auto value = name == "__ZNSs6appendERKSs" ? cppString(word(sp + 8)) : cString(word(sp + 8));
            storeString(result, cppString(result) + value);
        } else if (name == "__ZNSsD1Ev" || name == "__ZNSs4_Rep10_M_destroyERKSaIcE") {
            const auto rep = name == "__ZNSsD1Ev" ? word(word(sp + 4)) - 12 : word(sp + 4);
            if (rep != emptyStringRep)
                releaseBlock(rep);
        } else if (name == "__ZNKSs7compareEPKc" || name == "__ZNKSs7compareERKSs" ||
                   name == "__ZNKSs7compareEmmRKSsmm") {
            const auto a = cppString(word(sp + 4));
            const auto cmp =
                name.ends_with("RKSsmm")
                    ? a.compare(word(sp + 8), word(sp + 12), cppString(word(sp + 16)), word(sp + 20),
                                word(sp + 24))
                    : a.compare(name.ends_with("PKc") ? cString(word(sp + 8)) : cppString(word(sp + 8)));
            result = cmp < 0 ? UINT32_MAX : cmp > 0 ? 1 : 0;
        } else if (name == "__ZNSs4_Rep9_S_createEmmRKSaIcE") {
            const auto n = word(sp + 4);
            result = allocate(13ull + n);
            const uint32_t fields[] = {0, n, 0};
            machine.write(result, fields, sizeof fields);
        } else if (name == "__ZNKSs4dataEv" || name == "__ZNKSs5c_strEv") {
            result = word(word(sp + 4));
        } else if (name == "_wcslen" || name == "_wcscmp" || name == "_wcscpy") {
            // Darwin wchar_t occupies four bytes even on i386.
            auto source = word(sp + (name == "_wcscpy" ? 8 : 4));
            for (uint32_t i = 0;; ++i) {
                if (i >= 65536)
                    return "unterminated guest wide string";
                auto v = word(source + 4 * i);
                if (name == "_wcscpy") {
                    result = word(sp + 4);
                    machine.write(result + 4 * i, &v, 4);
                } else if (name == "_wcscmp") {
                    auto other = word(word(sp + 8) + 4 * i);
                    if (v != other) {
                        result = v < other ? UINT32_MAX : 1;
                        break;
                    }
                } else
                    result = i;
                if (!v)
                    break;
            }
        } else if (name == "_strlen") {
            result = static_cast<uint32_t>(cString(word(sp + 4)).size());
        } else if (name == "_chdir") {
            const auto path = guestPath(cString(word(sp + 4)));
            if (path != "/" && path != "/Game/GangstarMV.app" &&
                path != "/Game/GangstarMV.app/Contents/Resources" &&
                path != "/Game/GangstarMV.app/Contents/Resources/_packMac" && !dirs.contains(path))
                return "unregistered working directory " + path;
            cwd = path;
        } else if (name == "_sysctl") {
            const auto mib = word(sp + 4), count = word(sp + 8);
            if (word(sp + 20) || word(sp + 24))
                return "sysctl writes unavailable";
            if (count == 2 && word(mib) == 6 && word(mib + 4) == 2) {
                // CTL_HW / HW_MODEL identifies the virtual PC only.
                constexpr char model[] = "GMV-PC-i386";
                const auto out = word(sp + 12), len = word(sp + 16);
                constexpr uint32_t bytes = sizeof model;
                if (!len || (out && word(len) < bytes))
                    return "sysctl model buffer too short";
                if (out)
                    machine.write(out, model, bytes);
                machine.write(len, &bytes, 4);
                pc = word(sp);
                const auto next = sp + 4;
                machine.set(Reg::esp, next);
                machine.set(Reg::eax, result);
                return {};
            }
            std::string description = "sysctl";
            for (uint32_t i = 0; i < std::min(count, 4u); i++)
                description += " " + std::to_string(word(mib + 4 * i));
            return description;
        } else if (name == "_CGMainDisplayID") {
            screen.dmSize = sizeof screen;
            if (!displayQueried && !EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &screen))
                return "primary mode unavailable";
            displayQueried = true;
            result = primaryDisplay;
        } else if (name == "_CGGetOnlineDisplayList" || name == "_CGGetActiveDisplayList") {
            // This test configuration exports exactly one virtual display.
            const auto capacity = word(sp + 4), ids = word(sp + 8), count = word(sp + 12);
            if (!count)
                return "display count output required";
            const uint32_t n = ids && capacity == 0 ? 0 : 1;
            if (ids && n)
                machine.write(ids, &primaryDisplay, 4);
            machine.write(count, &n, 4);
        } else if (name == "_CGDisplayCurrentMode" && displayQueried && word(sp + 4) == primaryDisplay) {
            if (!currentMode)
                currentMode = allocate(16);
            result = currentMode;
        } else if (name == "_CFDictionaryGetValue" && currentMode && word(sp + 4) == currentMode) {
            const auto key = stringValue(word(sp + 8));
            uint32_t value = 0;
            if (key == "Width")
                value = screen.dmPelsWidth;
            else if (key == "Height")
                value = screen.dmPelsHeight;
            else if (key == "BitsPerPixel")
                value = screen.dmBitsPerPel;
            else if (key == "RefreshRate")
                value = screen.dmDisplayFrequency;
            else
                return "unimplemented display dictionary key " + key;
            result = allocate(16);
            numbers[result] = value;
        } else if (name == "_CFNumberGetValue" && numbers.contains(word(sp + 4))) {
            const auto type = word(sp + 8), out = word(sp + 12), n = numbers.at(word(sp + 4));
            if (type == 3 || type == 9 || type == 10 || type == 14 || type == 15) {
                machine.write(out, &n, 4);
            } else if (type == 5 || type == 12 || type == 16) {
                float f = static_cast<float>(n);
                machine.write(out, &f, 4);
            } else if (type == 6 || type == 13) {
                double d = static_cast<double>(n);
                machine.write(out, &d, 8);
            } else
                return "unimplemented display number type " + std::to_string(type);
            result = 1;
        } else if (name == "_CGDisplayCopyDisplayMode" && displayQueried && word(sp + 4) == primaryDisplay) {
            result = displayMode(
                {screen.dmPelsWidth, screen.dmPelsHeight, screen.dmDisplayFrequency, screen.dmBitsPerPel});
            owned.insert(result);
        } else if (name == "_CGDisplayCopyAllDisplayModes" && displayQueried &&
                   word(sp + 4) == primaryDisplay) {
            if (word(sp + 8))
                return "unsupported display mode filter";
            result = allocate(16);
            owned.insert(result);
            // The game retains a selection after releasing the temporary
            // CFArray. Give each enumerated mode a stable display-owned ID.
            if (displayModes.empty()) {
                DEVMODEW mode{};
                mode.dmSize = sizeof mode;
                for (DWORD idx = 0; idx < 4096 && EnumDisplaySettingsW(nullptr, idx, &mode); ++idx) {
                    if ((mode.dmBitsPerPel == 16 || mode.dmBitsPerPel == 32) &&
                        wire::Display{mode.dmPelsWidth, mode.dmPelsHeight}.valid())
                        displayModes.push_back(displayMode({mode.dmPelsWidth, mode.dmPelsHeight,
                                                            mode.dmDisplayFrequency, mode.dmBitsPerPel}));
                }
            }
            if (displayModes.empty())
                return "no display modes";
            arrays[result] = displayModes;
        } else if (name == "_CGDisplayModeGetWidth" && modes.contains(word(sp + 4))) {
            result = modes.at(word(sp + 4)).w;
        } else if (name == "_CGDisplayModeGetHeight" && modes.contains(word(sp + 4))) {
            result = modes.at(word(sp + 4)).h;
        } else if (name == "_CGDisplayModeCopyPixelEncoding" && modes.contains(word(sp + 4))) {
            const auto bits = modes.at(word(sp + 4)).bits;
            if (bits != 32 && bits != 16)
                return "unsupported display mode bit depth";
            result = newString(bits == 32 ? "--------RRRRRRRRGGGGGGGGBBBBBBBB" : "-RRRRRGGGGGBBBBB");
            owned.insert(result);
        } else if (name == "_CFBundleGetMainBundle") {
            if (!bundle)
                bundle = newObject("NSBundle");
            result = bundle;
        } else if (name == "_CFBundleGetValueForInfoDictionaryKey" && word(sp + 4) == bundle && bundle) {
            result = infoValue(word(sp + 8));
        } else if (name == "_CFBooleanGetValue" && numbers.contains(word(sp + 4))) {
            result = numbers.at(word(sp + 4)) != 0;
        } else if (name == "_TISCopyCurrentKeyboardLayoutInputSource") {
            result = newObject("TISInputSource");
            owned.insert(result);
        } else if (name == "_TISGetInputSourceProperty" && owned.contains(word(sp + 4)) &&
                   instances.at(word(sp + 4)) == "TISInputSource" &&
                   stringValue(word(sp + 8)) == "kTISPropertyInputSourceID") {
            // The startup probe exposes a virtual US-layout keyboard, never
            // reading the pressed keys or changing the Windows layout.
            result = newString("com.apple.keylayout.US");
        } else if (name == "_CFStringCompare") {
            auto a = stringValue(word(sp + 4)), b = stringValue(word(sp + 8));
            const auto flags = word(sp + 12);
            if (flags > 1)
                return "CFStringCompare options";
            if (flags)
                for (auto v : {&a, &b})
                    for (auto& c : *v)
                        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            result = a == b ? 0 : a < b ? UINT32_MAX : 1;
        } else if (name == "_CFRelease" && owned.contains(word(sp + 4))) {
            const auto obj = word(sp + 4);
            owned.erase(obj);
            modes.erase(obj);
            arrays.erase(obj);
            strings.erase(obj);
        } else if (name == "_CFArrayGetCount" && arrays.contains(word(sp + 4))) {
            result = static_cast<uint32_t>(arrays.at(word(sp + 4)).size());
        } else if (name == "_CFArrayGetValueAtIndex" && arrays.contains(word(sp + 4))) {
            result = arrays.at(word(sp + 4)).at(word(sp + 8));
        } else if (name == "_CGRectGetWidth" || name == "_CGRectGetHeight" ||
                   (name == "_CGDisplayModeGetRefreshRate" && modes.contains(word(sp + 4)))) {
            double value = 0;
            if (name == "_CGDisplayModeGetRefreshRate")
                value = modes.at(word(sp + 4)).hz;
            else {
                float dimension = 0;
                machine.read(sp + (name == "_CGRectGetWidth" ? 12 : 16), &dimension, 4);
                value = dimension;
                if (!std::isfinite(dimension) || dimension < 0 || dimension > 65536)
                    return "invalid display bounds";
            }
            if (sp < stack + 8 || sp >= stack + stackSize)
                return "invalid x87 return stack";
            machine.write(sp - 8, &value, sizeof value);
            pc = fpReturn;
            return {};
        } else if (name == "_CGDisplayBounds" && displayQueried && word(sp + 8) == primaryDisplay) {
            // CGRect on Darwin i386 is four floats. The callee pops the hidden result pointer.
            result = word(sp + 4);
            const float rect[4] = {0, 0, static_cast<float>(screen.dmPelsWidth),
                                   static_cast<float>(screen.dmPelsHeight)};
            machine.write(result, rect, sizeof rect);
            pc = word(sp);
            const auto next = sp + 8;
            machine.set(Reg::esp, next);
            machine.set(Reg::eax, result);
            return {};
        } else if (name == "__ZNSt8ios_base4InitC1Ev") {
            ++streams;
        } else if (name == "___cxa_atexit" || name == "_atexit") {
            if (handlers.size() >= 4096)
                return "exit record limit";
            const bool cxa = name == "___cxa_atexit";
            handlers.push_back({word(sp + 4), cxa ? word(sp + 8) : 0, cxa ? word(sp + 12) : 0});
        } else if (name == "_srand") {
            randomState = word(sp + 4);
        } else if (name == "_rand") {
            if (!randomState)
                randomState = 123459876;
            randomState = static_cast<uint32_t>((uint64_t(randomState) * 16807) % 2147483647u);
            result = randomState;
        } else if (name == "_gettimeofday" || name == "_time") {
            const auto micros = std::chrono::duration_cast<std::chrono::microseconds>(
                                    std::chrono::system_clock::now().time_since_epoch())
                                    .count();
            if (micros < 0 || micros / 1000000 > INT32_MAX)
                return "i386 time_t overflow";
            const int32_t tv[] = {static_cast<int32_t>(micros / 1000000),
                                  static_cast<int32_t>(micros % 1000000)};
            const auto out = word(sp + 4);
            if (name == "_time") {
                result = static_cast<uint32_t>(tv[0]);
                if (out)
                    machine.write(out, tv, 4);
            } else {
                if (const auto zone = word(sp + 8)) {
                    TIME_ZONE_INFORMATION info{};
                    const auto id = GetTimeZoneInformation(&info);
                    if (id == TIME_ZONE_ID_INVALID)
                        return "timezone unavailable";
                    const LONG values[] = {info.Bias, id == TIME_ZONE_ID_DAYLIGHT ? 1L : 0L};
                    machine.write(zone, values, sizeof values);
                }
                machine.write(out, tv, sizeof tv);
            }
        } else if (name == "_usleep$UNIX2003" || name == "_usleep" || name == "_sched_yield") {
            auto wait = name == "_sched_yield" ? 0 : word(sp + 4);
            threads.at(tid).wake = guestMicros + wait;
            yieldNow = true;
        } else if (name == "_pthread_create") {
            if (threadCount + 1 >= threads.size())
                return "worker count limit";
            const auto attr = word(sp + 8);
            const auto size = attr ? threadAttrs.at(attr).stackBytes : stackSize;
            if (!size || size > 4 * stackSize)
                return "worker stack limit";
            const auto id = ++threadCount;
            auto& t = threads.at(id);
            t.pc = word(sp + 12);
            const uint32_t base = stack + id * 0x500000;
            auto bytes = (size + 4095u) & ~4095u;
            machine.map(base, bytes, readable | writable);
            t.sp = base + bytes - 20;
            const uint32_t args[] = {returned, word(sp + 16)};
            machine.write(t.sp, args, sizeof args);
            machine.write(word(sp + 4), &id, 4);
            for (auto& entry : tls)
                t.tls[entry.first] = 0;
            yieldNow = true;
        } else if (name == "_pthread_equal") {
            result = word(sp + 4) == word(sp + 8);
        } else if (name.starts_with("_pthread_cond_wait") || name.starts_with("_pthread_cond_timedwait")) {
            const auto cond = word(sp + 4), m = word(sp + 8);
            if (!conditions.contains(cond) || owners[m] != tid || mutexDepth[m] != 1)
                return "invalid condition wait";
            mutexDepth[m] = 0;
            auto& waiting = threads.at(tid);
            waiting.wait = cond;
            if (name.starts_with("_pthread_cond_timedwait")) {
                auto ptr = word(sp + 12);
                const auto nanos = word(ptr + 4);
                if (nanos >= 1000000000)
                    return "invalid condition time";
                const auto absolute = int64_t(static_cast<int32_t>(word(ptr))) * 1000000 + nanos / 1000;
                const auto wall = std::chrono::duration_cast<std::chrono::microseconds>(
                                      std::chrono::system_clock::now().time_since_epoch())
                                      .count();
                waiting.timed = true;
                waiting.wake = guestMicros + std::max<int64_t>(0, absolute - wall);
            }
            threads.at(tid).lock = m;
            yieldNow = true;
        } else if (name == "_pthread_cond_init$UNIX2003" || name == "_pthread_cond_init") {
            if (word(sp + 8))
                return "non-default condition attributes";
            if (!conditions.insert(word(sp + 4)).second)
                return "duplicate condition";
        } else if (name == "_pthread_cond_destroy") {
            if (!conditions.erase(word(sp + 4)))
                return "unknown condition";
        } else if (name == "_pthread_cond_signal" || name == "_pthread_cond_broadcast") {
            if (!conditions.contains(word(sp + 4)))
                return "unknown condition";
            for (auto& t : threads)
                if (t.wait == word(sp + 4)) {
                    t.wait = 0;
                    t.timed = false;
                    t.wake = 0;
                    if (name == "_pthread_cond_signal")
                        break;
                }
        } else if (name == "_pthread_getschedparam" && word(sp + 4) == tid) {
            machine.write(word(sp + 8), &scheduler.policy, 4);
            machine.write(word(sp + 12), &scheduler.priority, 4);
        } else if (name == "_pthread_setschedparam" && word(sp + 4) == tid) {
            scheduler.policy = static_cast<int>(word(sp + 8));
            scheduler.priority = static_cast<int>(word(word(sp + 12)));
        } else if (name == "_sched_get_priority_min" || name == "_sched_get_priority_max") {
            result = name.ends_with("_min") ? 15 : 47;
        } else if (name == "_pthread_attr_init") {
            threadAttrs[word(sp + 4)] = scheduler;
        } else if (name == "_pthread_attr_destroy") {
            threadAttrs.erase(word(sp + 4));
        } else if (name == "_pthread_attr_setstacksize") {
            threadAttrs.at(word(sp + 4)).stackBytes = word(sp + 8);
        } else if (name == "_pthread_attr_setschedpolicy") {
            threadAttrs.at(word(sp + 4)).policy = static_cast<int>(word(sp + 8));
        } else if (name == "_pthread_attr_getschedparam") {
            machine.write(word(sp + 8), &threadAttrs.at(word(sp + 4)).priority, 4);
        } else if (name == "_pthread_attr_setschedparam") {
            threadAttrs.at(word(sp + 4)).priority = static_cast<int>(word(word(sp + 8)));
        } else if (name == "_pthread_attr_setdetachstate") {
            threadAttrs.at(word(sp + 4)).detached = word(sp + 8);
        } else if (name == "_pthread_attr_setinheritsched") {
            threadAttrs.at(word(sp + 4)).inherit = word(sp + 8);
        } else if (name == "_pthread_self") {
            result = tid;
        } else if (name == "_pthread_key_create") {
            if (word(sp + 8))
                return "thread destructor requested";
            machine.write(word(sp + 4), &nextKey, 4);
            for (auto& t : threads)
                t.tls[nextKey] = 0;
            tls[nextKey++] = 0;
        } else if (name == "_pthread_key_delete") {
            for (auto& t : threads)
                t.tls.erase(word(sp + 4));
            tls.erase(word(sp + 4));
        } else if (name == "_pthread_getspecific") {
            result = tls.at(word(sp + 4));
        } else if (name == "_pthread_setspecific") {
            tls.at(word(sp + 4)) = word(sp + 8);
        } else if (name == "_pthread_mutexattr_init") {
            mutexAttributes[word(sp + 4)] = 0;
        } else if (name == "_pthread_mutexattr_settype") {
            mutexAttributes.at(word(sp + 4)) = word(sp + 8);
        } else if (name == "_pthread_mutexattr_destroy") {
            mutexAttributes.erase(word(sp + 4));
        } else if (name == "_pthread_mutex_init") {
            auto m = word(sp + 4), attr = word(sp + 8);
            mutexDepth[m] = 0;
            if (attr && mutexAttributes.at(attr) == 2)
                recursive.insert(m);
            else
                recursive.erase(m);
        } else if (name == "_pthread_mutex_destroy") {
            auto m = word(sp + 4);
            if (mutexDepth[m])
                return "destroying held mutex";
            recursive.erase(m);
            mutexDepth.erase(m);
        } else
            return runtimeCall(name, pc, sp);
        return completeCall(pc, sp, result);
    }
    // The startup path formats strings through the old i386 iostream ABI.
    // Keep formatting buffers in guest storage. Never import host vtables.
    struct FormatBuffer {
        uint32_t storage = 0, end = 0;
    };
    std::unordered_map<uint32_t, FormatBuffer> outputBuffers;
    std::unordered_map<uint32_t, uint32_t> ioBases;
    uint32_t newStreamBase = 0;
    uint32_t streamTables[2]{};
    std::string streamCall(const std::string& name, uint32_t& pc, uint32_t sp) {
        const uint32_t self = word(sp + 4), arg = word(sp + 8);
        auto store = [&](uint32_t addr, uint32_t val) { machine.write(addr, &val, 4); };
        uint32_t result = self;
        if (name.find("basic_stringstream") != std::string::npos ||
            name.find("basic_ostringstream") != std::string::npos) {
            const bool duplex = name.find("basic_stringstream") != std::string::npos;
            const bool get = name.ends_with("3strEv");
            const auto object = get ? arg : self;
            const auto buf = object + (duplex ? 12u : 4u), base = buf + 40;
            if (get) {
                if (!outputBuffers.contains(buf))
                    return "unknown stringstream output";
                auto& b = outputBuffers.at(buf);
                storeString(self, b.end ? bytesAt(b.storage, b.end) : std::string{});
                return completeCall(pc, sp, self, 4);
            }
            if (name.ends_with("D1Ev")) {
                if (auto it = outputBuffers.find(buf); it != outputBuffers.end()) {
                    if (it->second.storage)
                        releaseBlock(it->second.storage);
                    outputBuffers.erase(it);
                }
                ioBases.erase(base);
            } else if (name.ends_with("C1ESt13_Ios_Openmode")) {
                if (!streamTables[duplex]) {
                    auto table = streamTables[duplex] = allocate(64);
                    store(table, base - object);
                    store(table + 32, base - object - 8);
                }
                store(object, streamTables[duplex] + 12);
                if (duplex)
                    store(object + 8, streamTables[duplex] + 44);
                for (auto i = 0u; i < 40; i += 4)
                    store(buf + i, 0);
                store(buf + 32, arg);
                store(buf + 36, emptyStringRep + 12);
                store(base + 4, 6);
                store(base + 8, 0);
                store(base + 12, 0x1002);
                store(base + 16, 0);
                ioBases[base] = buf;
                outputBuffers[buf] = {};
            } else
                return name;
        } else if (name == "__ZNSt8ios_baseC2Ev" || name == "__ZNSt9basic_iosIcSt11char_traitsIcEEC2Ev") {
            newStreamBase = self;
            store(self + 4, 6);
            store(self + 8, 0);
            store(self + 12, 0x1002);
            store(self + 16, 0);
        } else if (name == "__ZNSt8ios_baseD2Ev" || name == "__ZNSt9basic_iosIcSt11char_traitsIcEED2Ev") {
            ioBases.erase(self);
        } else if (name == "__ZNSt6localeC1Ev") {
            store(self, 0);
        } else if (name == "__ZNSt6localeD1Ev" || name == "__ZNSdD2Ev") {
            result = 0;
        } else if (name == "__ZNSdC2Ev") {
            if (!newStreamBase || newStreamBase <= self || newStreamBase - self > 512)
                return "unrecognized stringstream layout";
            auto table = allocate(64);
            store(table, newStreamBase - self);
            store(self, table + 12);
            store(table + 32, newStreamBase - self - 8);
            store(self + 8, table + 44);
        } else if (name == "__ZNSt15basic_streambufIcSt11char_traitsIcEEC2Ev") {
            outputBuffers[self] = {};
            for (auto i = 4u; i <= 24; i += 4)
                store(self + i, 0);
        } else if (name == "__ZNSt15basic_streambufIcSt11char_traitsIcEED2Ev") {
            if (auto it = outputBuffers.find(self); it != outputBuffers.end()) {
                if (it->second.storage)
                    releaseBlock(it->second.storage);
                outputBuffers.erase(it);
            }
        } else if (name == "__ZNSt9basic_iosIcSt11char_traitsIcEE4initEPSt15basic_streambufIcS1_E") {
            ioBases[self] = arg;
            if (arg)
                outputBuffers.try_emplace(arg);
            store(self + 16, arg ? 0 : 1);
        } else if (name.starts_with("__ZNKSt15basic_streambufIcSt11char_traitsIcEE") &&
                   outputBuffers.contains(self)) {
            const auto b = outputBuffers.at(self);
            if (name.ends_with("pptrEv") || name.ends_with("egptrEv"))
                result = b.storage + b.end;
            else if (name.ends_with("epptrEv"))
                result = b.storage ? b.storage + 4096 : 0;
            else
                result = b.storage;
        } else if (name.starts_with("__ZStls") || name.starts_with("__ZSt16__ostream_insert") ||
                   name.starts_with("__ZNSo9_M_insert") || name == "__ZNSolsEf" || name == "__ZNSolsEi") {
            auto it = outputBuffers.find(self + 4);
            if (it == outputBuffers.end())
                it = outputBuffers.find(self + 12);
            if (it == outputBuffers.end() && word(self)) {
                auto base = self + word(word(self) - 12);
                if (ioBases.contains(base))
                    it = outputBuffers.find(ioBases.at(base));
            }
            if (it == outputBuffers.end()) {
                std::ostringstream w;
                w << "unknown stream " << std::hex << self << " base=" << newStreamBase
                  << " v=" << word(self);
                for (auto& [a, b] : ioBases)
                    w << " " << a << "->" << b;
                return w.str().substr(0, 300);
            }
            std::ostringstream s;
            if (name.starts_with("__ZSt16__ostream_insert"))
                s << bytesAt(arg, word(sp + 12));
            else if (name.ends_with("_PKc"))
                s << cString(arg);
            else if (name.ends_with("_c"))
                s << static_cast<char>(arg);
            else if (name.starts_with("__ZStls"))
                s << cppString(arg);
            else if (name == "__ZNSolsEi")
                s << static_cast<int32_t>(arg);
            else if (name == "__ZNSolsEf") {
                float v;
                std::memcpy(&v, &arg, 4);
                s << v;
            } else if (name.find("IdE") != std::string::npos) {
                double v;
                machine.read(sp + 8, &v, 8);
                s << v;
            } else
                s << arg;
            auto& b = it->second;
            if (!b.storage)
                b.storage = allocate(4097);
            auto str = s.str();
            if (b.end + str.size() > 4096)
                return "guest output string limit";
            machine.write(b.storage + b.end, str.c_str(), str.size() + 1);
            b.end += static_cast<uint32_t>(str.size());
            store(it->first + 16, b.storage);
            store(it->first + 20, b.storage + b.end);
            store(it->first + 24, b.storage + 4096);
        } else
            return name;
        return completeCall(pc, sp, result);
    }
    std::string sortGuest(uint32_t& pc, uint32_t sp) {
        const auto base = word(sp + 4), n = word(sp + 8), width = word(sp + 12), compare = word(sp + 16);
        if (n < 2)
            return completeCall(pc, sp, 0);
        if (!width || n > 8192 || uint64_t(n) * width > 1024 * 1024 || !compare)
            return "sort size limit";
        const auto size = n * width;
        if (base > UINT32_MAX - size)
            return "sort range";
        std::vector<uint8_t> data(size), copy(size);
        machine.read(base, data.data(), size);
        std::vector<uint32_t> order(n), scratch(n);
        for (uint32_t i = 0; i < n; ++i)
            order[i] = i;
        Context saved;
        machine.save(saved);
        // Only invoke the original comparator in the guest. Merge by index,
        // bounding comparisons even for a non-transitive guest comparator.
        unsigned remaining = 100000;
        auto less = [&](uint32_t a, uint32_t b) {
            if (!remaining--)
                throw std::runtime_error("sort comparison limit");
            const uint32_t args[] = {returned, base + a * width, base + b * width};
            const auto frame = ((sp - 32u) & ~15u) - 4;
            machine.write(frame, args, sizeof args);
            machine.set(Reg::esp, frame);
            uint32_t fn = compare;
            for (unsigned step = 0; step < 16; ++step) {
                auto exit = machine.run(fn, 2000);
                if (exit.why == Stop::returnedToHost)
                    return static_cast<int32_t>(reg(Reg::eax)) < 0;
                if (exit.why != Stop::import)
                    throw std::runtime_error("guest comparator stopped");
                const auto& symbol = names.at((exit.pc - external) / gap);
                if (symbol != "_strcmp" && symbol != "_memcmp" && symbol != "_strncmp" &&
                    symbol != "_strcasecmp")
                    throw std::runtime_error("unsupported sort import " + symbol);
                auto why = platformCall(symbol, fn);
                if (!why.empty())
                    throw std::runtime_error(why);
                if (fn == returned)
                    return static_cast<int32_t>(reg(Reg::eax)) < 0;
            }
            throw std::runtime_error("sort callback limit");
        };
        for (unsigned step = 1; step < n; step *= 2) {
            for (unsigned i = 0; i < n; i += 2 * step) {
                const auto mid = std::min(n, i + step), end = std::min(n, i + 2 * step);
                auto l = i, r = mid;
                for (auto j = i; j < end; ++j)
                    scratch[j] = r < end && (l == mid || less(order[r], order[l])) ? order[r++] : order[l++];
            }
            order.swap(scratch);
        }
        machine.restore(saved);
        for (uint32_t i = 0; i < n; ++i)
            std::memcpy(copy.data() + i * width, data.data() + order[i] * width, width);
        machine.write(base, copy.data(), size);
        return completeCall(pc, sp, 0);
    }
    std::string runtimeCall(const std::string& name, uint32_t& pc, uint32_t sp) {
        uint32_t result = 0;
        if (name == "_qsort")
            return sortGuest(pc, sp);
        if (name.starts_with("__ZNSt18basic_stringstream") ||
            name.starts_with("__ZNSt19basic_ostringstream") ||
            name.starts_with("__ZNKSt18basic_stringstream") ||
            name.starts_with("__ZNKSt19basic_ostringstream") || name.starts_with("__ZNSt8ios_base") ||
            name.starts_with("__ZNSt9basic_ios") || name.starts_with("__ZNSt15basic_streambuf") ||
            name.starts_with("__ZNKSt15basic_streambuf") || name.starts_with("__ZNSt6locale") ||
            name.starts_with("__ZNSd") || name.starts_with("__ZNSo") || name.starts_with("__ZStls") ||
            name.starts_with("__ZSt16__ostream_insert"))
            return streamCall(name, pc, sp);
        if (name == "_setjmp" || name == "__setjmp") {
            const auto key = word(sp + 4);
            if (!key || jumps.size() >= 512)
                return "guest jump table limit";
            jumps[key] = {tid, word(sp), sp + 4, reg(Reg::ebx), reg(Reg::esi), reg(Reg::edi), reg(Reg::ebp)};
        } else if (name == "_longjmp" || name == "__longjmp") {
            const auto key = word(sp + 4);
            if (!jumps.contains(key) || jumps.at(key).tid != tid)
                return "unknown guest jump target";
            auto& j = jumps.at(key);
            auto rv = std::max(1u, word(sp + 8));
            machine.set(Reg::esp, j.sp);
            machine.set(Reg::ebx, j.ebx);
            machine.set(Reg::esi, j.esi);
            machine.set(Reg::edi, j.edi);
            machine.set(Reg::ebp, j.ebp);
            machine.set(Reg::eax, rv);
            pc = j.pc;
            return {};
        } else if (name == "___cxa_guard_acquire") {
            uint32_t guard = word(sp + 4);
            if (!(word(guard) & 0xff)) {
                if (!held.insert(guard).second)
                    return "recursive guest initialization";
                result = 1;
            }
        } else if (name == "___cxa_guard_release" || name == "___cxa_guard_abort") {
            const auto guard = word(sp + 4);
            if (!held.erase(guard))
                return "invalid guard release";
            const uint8_t done = (name == "___cxa_guard_release") ? 1 : 0;
            machine.write(guard, &done, 1);
        } else if (name == "_malloc" || name == "__Znwm" || name == "__Znwj" || name == "__Znaj" ||
                   name == "__Znam" || name == "__ZnamRKSt9nothrow_t" || name == "_calloc") {
            uint64_t count = word(sp + 4);
            if (name == "_calloc")
                count *= word(sp + 8);
            if (name == "__ZnamRKSt9nothrow_t") {
                try {
                    result = allocate(count);
                } catch (const std::bad_alloc&) {
                    result = 0;
                }
            } else
                result = allocate(count);
        } else if (name == "_malloc_size") {
            const auto ptr = word(sp + 4);
            result = allocations.contains(ptr) ? allocations.at(ptr) : 0;
        } else if (name == "_realloc") {
            const auto ptr = word(sp + 4), size = word(sp + 8);
            result = allocate(size);
            if (ptr) {
                const auto count = std::min(allocations.at(ptr), size);
                machine.move(result, ptr, count);
                releaseBlock(ptr);
            }
        } else if (name == "_free" || name == "__ZdlPv" || name == "__ZdaPv") {
            const auto ptr = word(sp + 4);
            if (ptr && !releaseBlock(ptr))
                return "invalid guest free";
        } else if (name == "_strcmp" || name == "_strncmp") {
            const auto a = word(sp + 4), b = word(sp + 8);
            auto limit = name == "_strcmp" ? 65536u : word(sp + 12);
            if (limit > heapSize)
                return "guest comparison too long";
            auto left = cString(a).substr(0, limit);
            auto right = cString(b).substr(0, limit);
            result = left < right ? UINT32_MAX : left > right ? 1 : 0;
        } else if (name == "_strncpy" || name == "___strncpy_chk") {
            result = word(sp + 4);
            auto n = word(sp + 12);
            if (n > 65536 || (name == "___strncpy_chk" && n > word(sp + 16)))
                return "strncpy bounds";
            const auto src = word(sp + 8);
            std::vector<char> data(n, 0);
            for (unsigned i = 0; i < n; ++i) {
                machine.read(src + i, &data[i], 1);
                if (!data[i])
                    break;
            }
            if (n)
                machine.write(result, data.data(), n);
        } else if (name == "_strdup") {
            const auto s = cString(word(sp + 4));
            result = allocate(s.size() + 1);
            machine.write(result, s.data(), s.size() + 1);
        } else if (name == "_fprintf" || name == "_vfprintf" || name == "_printf" || name == "_vprintf" ||
                   name == "_puts" || name == "_fputs") {
            const bool file = name.find('f', 1) < name.find('p', 1);
            const bool simple = name.ends_with("puts");
            const auto base = sp + 4 + (file && !simple ? 4 : 0);
            if (file && !stdStreams.contains(word(sp + (simple ? 8 : 4))))
                return "unsupported output file";
            lastMessage = simple ? cString(word(base))
                                 : printfText(word(base), name.starts_with("_v") ? word(base + 4) : base + 4);
            result = static_cast<uint32_t>(lastMessage.size());
            lastMessage.resize(std::min<size_t>(90, lastMessage.size()));
            ++logs;
        } else if (name == "_fflush" &&
                   (!word(sp + 4) || stdStreams.contains(word(sp + 4)) || sessionFiles.find(word(sp + 4)))) {
            result = 0;
        } else if (name == "_putchar" || (name == "_fputc" && stdStreams.contains(word(sp + 8)))) {
            result = word(sp + 4) & 255;
        } else if (name == "_sprintf" || name == "_snprintf" || name == "_vsprintf" || name == "_vsnprintf" ||
                   name == "___sprintf_chk" || name == "___snprintf_chk") {
            const bool bounded = name.find("snprintf") != std::string::npos, chk = name.ends_with("_chk");
            auto address = sp + 8 + (bounded ? 4 : 0) + (chk ? 8 : 0);
            auto str = printfText(word(address), name.starts_with("_v") ? word(address + 4) : address + 4);
            result = static_cast<uint32_t>(str.size());
            const auto cap = bounded ? word(sp + 8) : result + 1;
            if (chk && cap > word(address - 4))
                return "output beyond checked capacity";
            if (cap) {
                if (str.size() >= cap)
                    str.resize(cap - 1);
                machine.write(word(sp + 4), str.c_str(), str.size() + 1);
            }
        } else if (name == "_sscanf") {
            auto text = cString(word(sp + 4)), spec = cString(word(sp + 8));
            auto p = text.c_str();

            for (size_t i = 0; i < spec.size(); i++) {
                if (std::isspace(static_cast<unsigned char>(spec[i]))) {
                    while (std::isspace(static_cast<unsigned char>(*p)))
                        ++p;
                    continue;
                }
                if (spec[i] != '%') {
                    if (*p != spec[i])
                        break;
                    ++p;
                    continue;
                }
                if (++i >= spec.size() || result > 12)
                    return "invalid numeric scan";
                char* end = nullptr;
                uint32_t value = 0;
                if (spec[i] == 's') {
                    while (std::isspace(static_cast<unsigned char>(*p)))
                        ++p;
                    auto first = p;
                    while (*p && !std::isspace(static_cast<unsigned char>(*p)))
                        ++p;
                    if (p == first)
                        break;
                    if (p - first > 255)
                        return "guest token too long";
                    const std::string token(first, p);
                    machine.write(word(sp + 12 + 4 * result), token.c_str(), token.size() + 1);
                    ++result;
                    continue;
                }
                if (spec[i] == 'f') {
                    float v = std::strtof(p, &end);
                    std::memcpy(&value, &v, 4);
                } else if (spec[i] == 'd' || spec[i] == 'u' || spec[i] == 'i' || spec[i] == 'x') {
                    value = static_cast<uint32_t>(std::strtoul(p, &end,
                                                               spec[i] == 'x'   ? 16
                                                               : spec[i] == 'i' ? 0
                                                                                : 10));
                } else
                    return "sscanf format " + spec;
                if (p == end)
                    break;
                p = end;
                machine.write(word(sp + 12 + 4 * result), &value, 4);
                ++result;
            }
        } else if (name == "___tolower" || name == "___toupper") {
            result = word(sp + 4);
            if (result < 128)
                result = name == "___tolower" ? std::tolower(result) : std::toupper(result);
        } else if (name == "___divdi3" || name == "___moddi3" || name == "___udivdi3" ||
                   name == "___umoddi3") {
            uint64_t a, b;
            machine.read(sp + 4, &a, 8);
            machine.read(sp + 12, &b, 8);
            if (!b)
                return "integer division by zero";
            const bool mod = name.find("mod") != std::string::npos;
            uint64_t v = 0;
            if (name.starts_with("___u"))
                v = mod ? a % b : a / b;
            else {
                int64_t l = static_cast<int64_t>(a), r = static_cast<int64_t>(b);
                if (l == INT64_MIN && r == -1)
                    return "guest integer overflow";
                v = mod ? l % r : l / r;
            }
            auto hi = static_cast<uint32_t>(v >> 32);
            result = static_cast<uint32_t>(v);
            machine.set(Reg::edx, hi);
        } else if (name == "_strcspn" || name == "_strspn") {
            auto a = cString(word(sp + 4)), b = cString(word(sp + 8));
            result = static_cast<uint32_t>(name == "_strcspn" ? std::strcspn(a.c_str(), b.c_str())
                                                              : std::strspn(a.c_str(), b.c_str()));
        } else if (name == "_strcasecmp" || name == "_strncasecmp") {
            const auto n = name == "_strcasecmp" ? 65536 : word(sp + 12);
            if (n > 65536)
                return "case comparison limit";
            const auto left = word(sp + 4), right = word(sp + 8);
            for (uint32_t i = 0; i < n; ++i) {
                uint8_t a, b;
                machine.read(left + i, &a, 1);
                machine.read(right + i, &b, 1);
                result = std::tolower(a) - std::tolower(b);
                if (!a || result)
                    break;
            }
        } else if (name == "_memchr" || name == "_wmemchr") {
            const auto step = name == "_wmemchr" ? 4u : 1u, n = word(sp + 12),
                       key = word(sp + 8) & (step == 1 ? 255u : UINT32_MAX);
            if (n > heapSize / step)
                return "memory scan limit";
            for (uint32_t i = 0; i < n; ++i) {
                uint32_t val = 0, addr = word(sp + 4) + i * step;
                machine.read(addr, &val, step);
                if (val == key) {
                    result = addr;
                    break;
                }
            }
        } else if (name == "_atof" || name == "_strtod" || name == "_strtod$UNIX2003") {
            const auto s = cString(word(sp + 4));
            char* end = nullptr;
            double d = std::strtod(s.c_str(), &end);
            if (name != "_atof" && word(sp + 8)) {
                auto addr = word(sp + 4) + static_cast<uint32_t>(end - s.c_str());
                machine.write(word(sp + 8), &addr, 4);
            }
            machine.write(sp - 8, &d, 8);
            pc = fpReturn;
            return {};
        } else if (name == "_strtol" || name == "_strtoul") {
            auto base = word(sp + 12);
            if (base == 1 || base > 36)
                return "invalid strtol radix";
            const auto s = cString(word(sp + 4));
            char* end = nullptr;
            result = name == "_strtol" ? static_cast<uint32_t>(std::strtol(s.c_str(), &end, base))
                                       : std::strtoul(s.c_str(), &end, base);
            if (word(sp + 8)) {
                auto addr = word(sp + 4) + static_cast<uint32_t>(end - s.c_str());
                machine.write(word(sp + 8), &addr, 4);
            }
        } else if (name == "_atoi" || name == "_atol") {
            const auto s = cString(word(sp + 4));
            result = static_cast<uint32_t>(std::strtol(s.c_str(), nullptr, 10));
        } else if (name == "_strcpy" || name == "_strcat" || name == "___strcpy_chk" ||
                   name == "___strcat_chk") {
            result = word(sp + 4);
            auto value = cString(word(sp + 8));
            if (name.find("cat") != std::string::npos)
                value = cString(result) + value;
            if (name.ends_with("_chk") && value.size() >= word(sp + 12))
                return "short string destination";
            machine.write(result, value.c_str(), value.size() + 1);
        } else if (name == "_strrchr" || name == "_strstr") {
            auto v = cString(word(sp + 4));
            const auto key = word(sp + 8);
            if (name != "_strstr")
                v.push_back(0);
            auto pos = name == "_strstr" ? v.find(cString(key)) : v.rfind(static_cast<char>(key));
            if (pos != std::string::npos)
                result = word(sp + 4) + static_cast<uint32_t>(pos);
        } else if (name == "_getcwd") {
            result = word(sp + 4);
            if (word(sp + 8) <= cwd.size())
                return "short cwd buffer";
            if (!result)
                result = allocate(cwd.size() + 1);
            machine.write(result, cwd.c_str(), cwd.size() + 1);
        } else if (name == "___error") {
            if (!errorSlot)
                errorCode(0);
            result = errorSlot;
        } else if (name == "_mkdir" || name == "_mkdir$UNIX2003") {
            auto path = guestPath(cString(word(sp + 4)));
            if (dirs.contains(path)) {
                errorCode(17);
                result = UINT32_MAX;
            } else if (!userPath(path))
                return "mkdir " + path;
            else if (!dirs.contains(path.substr(0, path.rfind('/')))) {
                errorCode(2);
                result = UINT32_MAX;
            } else
                dirs.insert(path);
        } else if (name.starts_with("_fopen")) {
            const auto path = guestPath(cString(word(sp + 4))), mode = cString(word(sp + 8));
            if (auto* file = sessionFiles.find(path)) {
                if (auto error = file->open(mode)) {
                    errorCode(error);
                    return completeCall(pc, sp, 0);
                }
                // Continue reopens the save for reading while leaving the menu.
                // The initial save check happens at startup, before this phase.
                if (phase == wire::Phase::menu && file == &sessionFiles.save && !file->writable)
                    loadingSave = true;
                file->token = allocate(128);
                files[file->token].bytes = file->bytes;
                machine.write(file->token, &fileCookie, 4);
                return completeCall(pc, sp, file->token);
            }
            if (mode != "rb" && mode != "r")
                return "unsupported file mode " + mode + " " + path;
            auto id = mac::resourceId(path);
            // The supplied pack contains only numeric .dat files. Optional
            // loose-name probes (for example localization) receive ENOENT.
            if (!id && !userPath(path) && !path.starts_with("/Game/GangstarMV.app/Contents/Resources/"))
                return "unsupported input " + path;
            // Budget live streams only. openCount is lifetime telemetry.
            constexpr uint64_t maxLiveBytes = 384ull * 1024 * 1024;
            if (files.size() >= 512)
                return "DAT stream limit live=" + std::to_string(files.size()) +
                       " bytes=" + std::to_string(fileBytes);
            std::optional<mac::DatBytes> data;
            if (id)
                data = phase == wire::Phase::story ? streetPacks.read(dat, *id) : dat.read(*id);
            if (!data) {
                errorCode(2);
                result = 0;
            } else {
                if (data->bytes.size() > maxLiveBytes - fileBytes)
                    return "DAT stream limit live=" + std::to_string(files.size()) +
                           " bytes=" + std::to_string(fileBytes);
                result = allocate(128);
                fileBytes += data->bytes.size();
                lastId = *id;
                if (!openCount++)
                    firstId = *id;
                files.emplace(result, mac::DatStream{std::move(*data)});
                machine.write(result, &fileCookie, 4);
            }
        } else if (name == "_fwrite$UNIX2003" || name == "_fwrite") {
            const auto size = word(sp + 8), count = word(sp + 12), token = word(sp + 16);
            auto* file = sessionFiles.find(token);
            if (!file || !file->writable)
                return "invalid session file write";
            auto& stream = files.at(token);
            const uint64_t bytes = uint64_t(size) * count;
            if (bytes) {
                auto dest = file->reserveWrite(stream, bytes);
                if (dest.empty()) {
                    errorCode(28);
                    return completeCall(pc, sp, 0);
                }
                machine.read(word(sp + 4), dest.data(), dest.size());
                machine.write(token + 4, &stream.pos, 4);
                result = count;
            }
        } else if (name == "_remove") {
            auto* file = sessionFiles.find(guestPath(cString(word(sp + 4))));
            if (!file || !file->exists || file->token) {
                errorCode(file && file->token ? 16 : 2);
                result = UINT32_MAX;
            } else
                sessionFiles.remove(*file);
        } else if (name == "_fileno") {
            const auto key = word(sp + 4);
            // Virtual stream tokens double as virtual fds. Never pass a guest number to Win32.
            if (!files.contains(key))
                return "unknown virtual file descriptor";
            result = key;
        } else if (name == "_pread$UNIX2003") {
            const auto key = word(sp + 4), dest = word(sp + 8), size = word(sp + 12);
            if (!files.contains(key))
                return "unknown DAT pread";
            int64_t offset = 0;
            machine.read(sp + 16, &offset, 8);
            if (offset < 0) {
                errorCode(22);
                result = UINT32_MAX;
            } else {
                const auto bytes = files.at(key).readAt(static_cast<uint64_t>(offset), size);
                result = static_cast<uint32_t>(bytes.size());
                if (result)
                    machine.write(dest, bytes.data(), result);
                bytesRead += result;
            }
        } else if (name == "_ftell" || name == "_fseek" || name == "_feof" || name == "_ferror" ||
                   name == "_rewind" || name == "_fclose" || name == "_fgetc" || name == "_getc") {
            const uint32_t key = word(sp + 4);
            if (!files.contains(key))
                return name + " unknown guest stream";
            auto& stream = files.at(key);
            if (name == "_ftell")
                result = stream.pos;
            else if (name == "_fseek") {
                if (!stream.seek(static_cast<int32_t>(word(sp + 8)), word(sp + 12))) {
                    errorCode(22);
                    result = UINT32_MAX;
                }
            } else if (name == "_rewind")
                stream.seek(0, 0);
            else if (name == "_feof")
                result = stream.eof;
            else if (name == "_fclose") {
                if (auto* file = sessionFiles.find(key))
                    sessionFiles.close(*file);
                else
                    fileBytes -= stream.bytes.size();
                const uint32_t zero = 0;
                machine.write(key, &zero, 4);
                files.erase(key);
                releaseBlock(key);
            } else if (name == "_getc" || name == "_fgetc") {
                if (stream.take(1)) {
                    result = stream.bytes[stream.pos - 1];
                    ++bytesRead;
                } else
                    result = UINT32_MAX;
            }
            if (name != "_fclose")
                machine.write(key + 4, &stream.pos, 4);
        } else if (name.starts_with("_open") || name.starts_with("_stat") || name == "_access") {
            const auto path = guestPath(cString(word(sp + 4)));
            if (name.starts_with("_open") ||
                (!userPath(path) && !path.starts_with("/Game/GangstarMV.app/Contents/Resources/")))
                return name + " " + path;
            const auto id = mac::resourceId(path);
            if (id && dat.read(*id))
                return name + " mapped " + path;
            errorCode(2);
            result = UINT32_MAX;
        } else if (name == "_wmemcpy" || name == "_wmemmove" || name == "_wmemset" || name == "_wmemcmp") {
            const auto dest = word(sp + 4), source = word(sp + 8), n = word(sp + 12);
            if (n > heapSize / 4)
                return "wide copy limit";
            result = dest;
            if (name == "_wmemcmp") {
                result = 0;
                for (uint32_t i = 0; i < n; ++i) {
                    auto a = word(dest + 4 * i), b = word(source + 4 * i);
                    if (a != b) {
                        result = a < b ? UINT32_MAX : 1;
                        break;
                    }
                }
            } else if (n && name == "_wmemset") {
                std::vector<uint32_t> tmp(n, source);
                machine.write(dest, tmp.data(), 4 * n);
            } else
                machine.move(dest, source, 4 * n);
        } else if (name == "_memcpy" || name == "_memmove" || name == "_memset" || name == "_bzero" ||
                   name == "___bzero" || name == "___memcpy_chk" || name == "___memmove_chk" ||
                   name == "___memset_chk") {
            const auto dest = word(sp + 4), source = word(sp + 8),
                       len = name.ends_with("bzero") ? source : word(sp + 12);
            if (name.ends_with("_chk") && len > word(sp + 16))
                return "short memory destination";
            if (len > heapSize)
                return "guest copy limit";
            if (name.ends_with("bzero") || name.find("memset") != std::string::npos)
                machine.fill(dest, name.ends_with("bzero") ? 0 : uint8_t(source), len);
            else
                machine.move(dest, source, len);
            result = dest;
        } else if (name == "__ZNSt15_List_node_base8transferEPS_S0_" ||
                   name == "__ZNSt15_List_node_base4swapERS_S0_") {
            const auto dest = word(sp + 4), first = word(sp + 8);
            auto link = [&](uint32_t a, uint32_t b) {
                machine.write(a, &b, 4);
                machine.write(b + 4, &a, 4);
            };
            if (name.ends_with("8transferEPS_S0_")) {
                const auto last = word(sp + 12);
                if (dest != last && first != last && dest != first) {
                    const auto prior = word(first + 4), end = word(last + 4), prev = word(dest + 4);
                    if (word(prior) != first || word(end) != last || word(prev) != dest)
                        return "invalid list splice";
                    link(prior, last);
                    link(prev, first);
                    link(end, dest);
                }
            } else if (dest != first) {
                const auto a = word(dest), b = word(dest + 4), c = word(first), d = word(first + 4);
                if (a == dest)
                    link(first, first);
                else {
                    link(first, a);
                    link(b, first);
                }
                if (c == first)
                    link(dest, dest);
                else {
                    link(dest, c);
                    link(d, dest);
                }
            }
        } else if (name == "__ZNSt15_List_node_base4hookEPS_" || name == "__ZNSt15_List_node_base6unhookEv") {
            const auto node = word(sp + 4);
            auto store = [&](uint32_t a, uint32_t v) { machine.write(a, &v, 4); };
            if (name.ends_with("4hookEPS_")) {
                const auto pos = word(sp + 8), prev = word(pos + 4);
                if (word(prev) != pos)
                    return "invalid list insertion";
                store(node, pos);
                store(node + 4, prev);
                store(prev, node);
                store(pos + 4, node);
            } else {
                const auto next = word(node), prev = word(node + 4);
                if (word(next + 4) != node || word(prev) != node)
                    return "invalid list removal";
                store(prev, next);
                store(next + 4, prev);
            }
        } else if (name == "__ZSt29_Rb_tree_insert_and_rebalancebPSt18_Rb_tree_node_baseS0_RS_" ||
                   name == "__ZSt28_Rb_tree_rebalance_for_erasePSt18_Rb_tree_node_baseRS_") {
            auto read = [&](uint32_t addr) {
                mac::TreeNode item{};
                machine.read(addr, &item, sizeof item);
                return item;
            };
            auto write = [&](uint32_t addr, const mac::TreeNode& item) {
                machine.write(addr, &item, sizeof item);
            };
            if (name.starts_with("__ZSt28")) {
                result = word(sp + 4);
                mac::eraseTree(result, word(sp + 8), read, write);
            } else
                mac::insertTree((word(sp + 4) & 0xff) != 0, word(sp + 8), word(sp + 12), word(sp + 16), read,
                                write);
        } else if (name == "__ZSt18_Rb_tree_incrementPKSt18_Rb_tree_node_base" ||
                   name == "__ZSt18_Rb_tree_decrementPKSt18_Rb_tree_node_base" ||
                   name == "__ZSt18_Rb_tree_decrementPSt18_Rb_tree_node_base" ||
                   name == "__ZSt18_Rb_tree_incrementPSt18_Rb_tree_node_base") {
            auto read = [&](uint32_t addr) {
                mac::TreeNode item{};
                machine.read(addr, &item, sizeof item);
                return item;
            };
            result = mac::adjacent(word(sp + 4), name.find("increment") != std::string::npos, read);
        } else if (name == "_CGGetLastMouseDelta") {
            // CoreGraphics deltas have the same signs as Win32 raw motion.
            // Several polls can occur in one frame. Consume each delta once.
            if (auto x = word(sp + 4))
                machine.write(x, &look.dx, sizeof look.dx);
            if (auto y = word(sp + 8))
                machine.write(y, &look.dy, sizeof look.dy);
            if (!look.empty())
                ++cameraSamples;
            look = {};
        } else if (name == "_CGBeginDisplayConfiguration") {
            if (pendingDisplay)
                return "nested display configuration";
            pendingDisplay = allocate(16);
            requestedMode = 0;
            machine.write(word(sp + 4), &pendingDisplay, 4);
        } else if (name == "_CGConfigureDisplayFadeEffect" && pendingDisplay &&
                   word(sp + 4) == pendingDisplay) {
            machine.read(sp + 8, fade, sizeof fade);
        } else if (name == "_CGConfigureDisplayWithDisplayMode" && pendingDisplay &&
                   word(sp + 4) == pendingDisplay) {
            if (word(sp + 8) != primaryDisplay || !modes.contains(word(sp + 12)) || word(sp + 16))
                return "unsupported display mode configuration id=" + std::to_string(word(sp + 8)) +
                       " mode=" + std::to_string(word(sp + 12)) + " options=" + std::to_string(word(sp + 16));
            requestedMode = word(sp + 12);
        } else if (name == "_CGCompleteDisplayConfiguration" && pendingDisplay &&
                   word(sp + 4) == pendingDisplay) {
            // All changes are confined to this launch's virtual desktop.
            if (requestedMode) {
                const auto& mode = modes.at(requestedMode);
                screen.dmPelsWidth = mode.w;
                screen.dmPelsHeight = mode.h;
                screen.dmDisplayFrequency = mode.hz;
                screen.dmBitsPerPel = mode.bits;
            }
            pendingDisplay = 0;
            requestedMode = 0;
        } else if (name == "_CGWindowLevelForKey") {
            // These levels are local to the virtual desktop. They cannot
            // affect other windows on the user's actual desktop.
            constexpr int32_t levels[] = {INT32_MIN,
                                          INT32_MIN + 1,
                                          INT32_MIN + 25,
                                          -1,
                                          0,
                                          3,
                                          8,
                                          3,
                                          10,
                                          20,
                                          24,
                                          25,
                                          101,
                                          102,
                                          200,
                                          500,
                                          1000,
                                          INT32_MAX - 16,
                                          INT32_MAX - 1,
                                          INT32_MIN + 45,
                                          19};
            auto key = word(sp + 4);
            if (key >= std::size(levels))
                return "unknown window level";
            result = static_cast<uint32_t>(levels[key]);
        } else if (name == "_CGCursorIsVisible") {
            result = !cursorHidden;
        } else if (name == "_CGDisplayHideCursor" && word(sp + 4) == primaryDisplay) {
            ++cursorHidden;
        } else if (name == "_CGDisplayShowCursor" && word(sp + 4) == primaryDisplay) {
            if (cursorHidden)
                --cursorHidden;
        } else if (name == "_CGWarpMouseCursorPosition") {
            machine.read(sp + 4, cursorPos, sizeof cursorPos);
        } else if (name == "_CGLSetParameter" && context && word(sp + 4) == context) {
            const auto key = word(sp + 8), value = word(word(sp + 12));
            if (key == 222)
                interval = static_cast<int32_t>(value);
            else if (key == 236)
                opacity = value;
            else if (key == 304) {
                auto h = word(word(sp + 12) + 4);
                if (value > 8192 || h > 8192)
                    return "invalid backing size";
                backWidth = value;
                backHeight = h;
            } else
                return "CGLSetParameter " + std::to_string(key);
        } else if (name == "_CGLEnable" && context && word(sp + 4) == context) {
            const auto opt = word(sp + 8);
            if (opt == 305)
                fixedSize = true;
            else if (opt == 313)
                multithreaded = true;
            else
                return "CGLEnable " + std::to_string(opt);
        } else if (name == "_CGLGetCurrentContext") {
            result = current;
        } else if (name == "_CGLGetPixelFormat" && context && word(sp + 4) == context) {
            result = pixelFormat;
        } else if (name == "_CGLLockContext" && context && word(sp + 4) == context) {
            ++glLocks;
        } else if (name == "_CGLUnlockContext" && context && word(sp + 4) == context && glLocks) {
            --glLocks;
        } else if (name == "_CVDisplayLinkCreateWithActiveCGDisplays") {
            const auto ptr = allocate(16);
            links[ptr] = {};
            machine.write(word(sp + 4), &ptr, 4);
        } else if (name == "_CVDisplayLinkSetOutputCallback" && links.contains(word(sp + 4))) {
            auto& link = links.at(word(sp + 4));
            link.callback = word(sp + 8);
            link.user = word(sp + 12);
        } else if (name == "_CVDisplayLinkSetCurrentCGDisplayFromOpenGLContext" &&
                   links.contains(word(sp + 4))) {
            if (!context || word(sp + 8) != context || word(sp + 12) != pixelFormat)
                return "invalid display link binding";
        } else if (name.starts_with("_Audio")) {
            return audioCall(name, pc, sp);
        } else if (name == "_mach_timebase_info") {
            const uint32_t data[] = {1, 1};
            machine.write(word(sp + 4), data, sizeof data);
        } else if (name == "_mach_absolute_time") {
            auto t = std::chrono::duration_cast<std::chrono::nanoseconds>(
                         std::chrono::steady_clock::now().time_since_epoch())
                         .count();
            const auto hi = static_cast<uint32_t>(t >> 32);
            machine.set(Reg::edx, hi);
            result = static_cast<uint32_t>(t);
        } else if (name == "_NSSearchPathForDirectoriesInDomains") {
            const auto dir = word(sp + 4), dom = word(sp + 8);
            if (dom != 1)
                return "unsupported directory domain " + std::to_string(dom);
            const char* folder = dir == 14   ? "/User/Library/Application Support"
                                 : dir == 9  ? "/User/Documents"
                                 : dir == 13 ? "/User/Library/Caches"
                                 : dir == 5  ? "/User/Library"
                                             : nullptr;
            if (!folder)
                return "unsupported user directory " + std::to_string(dir);
            result = newObject("NSArray");
            arrays[result] = {newString(folder)};
        } else if (name == "_NSHomeDirectory" || name == "_NSTemporaryDirectory") {
            result = newString(name == "_NSHomeDirectory" ? "/User" : "/User/tmp/");
        } else if (name == "_NSLog") {
            // Retain counts only. Do not export guest text, addresses or formatting arguments.
            ++logs;
        } else if (name == "_NSApplicationMain") {
            if (appStarted)
                return "recursive NSApplicationMain";
            appStarted = true;
            // The verified MainMenu.nib connects NSApplication.delegate to
            // GameDelegate. Resolve the selector from this image, not an RVA.
            delegate = instance("GameDelegate");
            const auto launch = classes.at("GameDelegate").methods.at("applicationDidFinishLaunching:");
            const auto notice = allocate(16);
            instances.emplace(notice, "NSNotification");
            const auto callbackSp = ((sp - 64u) & ~15u) - 4u;
            const uint32_t args[] = {returned, delegate, launch.selector, notice};
            machine.write(callbackSp, args, sizeof args);
            machine.set(Reg::esp, callbackSp);
            pc = launch.implementation;
            return {};
        } else
            return cocoaCall(name, pc, sp);
        return completeCall(pc, sp, result);
    }
    std::string cocoaCall(const std::string& name, uint32_t& pc, uint32_t sp) {
        uint32_t result = 0;
        if (name == "_objc_msgSend_stret") {
            const auto receiver = word(sp + 8);
            const auto selector = stringAt(word(sp + 12));
            Rect rect{};
            if (mainScreen && receiver == mainScreen && (selector == "frame" || selector == "visibleFrame"))
                rect = {0, 0, static_cast<float>(screen.dmPelsWidth),
                        static_cast<float>(screen.dmPelsHeight)};
            else if (selector == "frameRectForContentRect:" || selector == "contentRectForFrameRect:")
                rect = rectangle(sp + 16);
            else if (selector == "frame" && windows.contains(receiver))
                rect = windows.at(receiver).frame;
            else if ((selector == "frame" || selector == "bounds") && views.contains(receiver)) {
                rect = views.at(receiver);
                if (selector == "bounds")
                    rect.x = rect.y = 0;
            } else
                return name + " " + selector;
            result = word(sp + 4);
            machine.write(result, &rect, sizeof rect);
            pc = word(sp);
            const auto next = sp + 8;
            machine.set(Reg::esp, next);
            machine.set(Reg::eax, result);
            return {};
        } else if (name == "_objc_msgSendSuper") {
            const auto super = word(sp + 4);
            const auto receiver = word(super);
            const auto selector = stringAt(word(sp + 8));
            if (instances.contains(receiver) &&
                (instances.at(receiver) == "EAGLView" || instances.at(receiver) == "MovieView") &&
                selector == "initWithFrame:") {
                views[receiver] = rectangle(sp + 12);
                if (instances.at(receiver) == "MovieView")
                    movieView = receiver;
                else
                    inputView = receiver;
                result = receiver;
            } else if (receiver == movieView && movieView && selector == "dealloc") {
                views.erase(receiver);
                instances.erase(receiver);
                parents.erase(receiver);
                movieView = 0;
            } else if (receiver == movieView && movieView && selector == "setMovie:" &&
                       word(sp + 12) == movie) {
                movieBound = true;
            } else if (receiver == movieView && movieView && selector == "play:" && movieBound) {
                return "QTMovieView play:";
            } else
                return name + " " + selector;
        } else if (name == "_objc_msgSend") {
            const auto receiver = word(sp + 4);
            auto selector = stringAt(word(sp + 8));
            auto target = stringAt(receiver);
            if (instances.contains(receiver))
                target = instances.at(receiver);
            if (!receiver) {
                result = 0;
            } else if ((target == "NSOpenGLPixelFormat" || target == "NSOpenGLContext") &&
                       selector == "alloc") {
                result = allocate(16);
                instances.emplace(result, target);
            } else if (target == "NSOpenGLPixelFormat" && selector == "initWithAttributes:") {
                if (pixelFormat)
                    return "second pixel format query outside probe";
                const auto base = word(sp + 12);
                auto fmt = gl::parseFormat([&](uint32_t i) { return word(base + 4 * i); });
                if (mainWindow) {
                    auto frame = windows.at(mainWindow).frame;
                    fmt.w = static_cast<uint32_t>(frame.w);
                    fmt.h = static_cast<uint32_t>(frame.h);
                }
                if (!fmt.valid() || !query(fmt))
                    return "D3D12 format unavailable";
                result = pixelFormat = receiver;
            } else if (target == "NSOpenGLContext" && selector == "initWithFormat:shareContext:") {
                if (!pixelFormat || word(sp + 12) != pixelFormat)
                    return "unrecognized pixel format object";
                if (word(sp + 16) || context)
                    return "NSOpenGLContext initWithFormat:shareContext: (shared=" +
                           std::to_string(word(sp + 16) != 0) + ")";
                context = result = receiver;
            } else if ((target == "NSScreen" && selector == "mainScreen") ||
                       (windows.contains(receiver) && selector == "screen")) {
                if (!mainScreen)
                    mainScreen = newObject("NSScreen");
                result = mainScreen;
            } else if (windows.contains(receiver) && selector == "setFrameOrigin:") {
                machine.read(sp + 12, &windows.at(receiver).frame, 8);
            } else if (windows.contains(receiver) && selector == "setContentSize:") {
                machine.read(sp + 12, &windows.at(receiver).frame.w, 8);
            } else if (instances.contains(receiver) && selector == "performSelector:withObject:afterDelay:") {
                double delay;
                machine.read(sp + 20, &delay, 8);
                if (!std::isfinite(delay) || delay < 0 || pending.size() >= 32)
                    return "invalid deferred selector";
                pending.push_back({virtualTime + delay, receiver, word(sp + 12), word(sp + 16)});
            } else if (target == "NSTimer" &&
                       selector == "scheduledTimerWithTimeInterval:target:selector:userInfo:repeats:") {
                double delay;
                machine.read(sp + 12, &delay, 8);
                if (!std::isfinite(delay) || delay < 0)
                    return "invalid timer delay";
                result = newObject("NSTimer");
                timers[result] = {delay, word(sp + 20), word(sp + 24), word(sp + 28),
                                  bool(word(sp + 32) & 255)};
            } else if (timers.contains(receiver) && selector == "invalidate") {
                timers.erase(receiver);
            } else if (timers.contains(receiver) && selector == "userInfo") {
                result = timers.at(receiver).info;
            } else
                return viewMessage(pc, sp, receiver, target, selector);
        } else
            return controllerCall(name, pc, sp);
        return completeCall(pc, sp, result);
    }
    std::string viewMessage(uint32_t& pc, uint32_t sp, uint32_t receiver, const std::string& target,
                            const std::string& selector) {
        uint32_t result = 0;
        if (windows.contains(receiver) && selector == "convertBaseToScreen:") {
            // NSPoint is a pair of floats returned in EAX:EDX on i386.
            // Use only the guest's bottom-left-origin window coordinates.
            const auto& frame = windows.at(receiver).frame;
            float p[2];
            machine.read(sp + 12, p, sizeof p);
            p[0] += frame.x;
            p[1] += frame.y;
            uint32_t point[2];
            std::memcpy(point, p, sizeof p);
            machine.set(Reg::edx, point[1]);
            return completeCall(pc, sp, point[0]);
        } else if (mouseObject &&
                   ((receiver == mouseObject && selector == "locationInWindow") ||
                    (receiver == inputView && selector == "convertPoint:fromView:") ||
                    (receiver == mainWindow && selector == "mouseLocationOutsideOfEventStream"))) {
            uint32_t point[2];
            if (receiver == inputView)
                machine.read(sp + 12, point, 8);
            else {
                // Wire and keyboard navigation use a common logical canvas.
                // Cocoa wants points in the resized view, with Y increasing up.
                float xy[] = {surface.mouseX(mx), surface.mouseY(nativeMouseY)};
                std::memcpy(point, xy, 8);
            }
            machine.set(Reg::edx, point[1]);
            return completeCall(pc, sp, point[0]);
        } else if (mouseObject && receiver == mouseObject &&
                   (selector == "modifierFlags" || selector == "buttonNumber")) {
            result = selector == "buttonNumber" ? uint32_t(rightEvent)
                                                : ((keys.held[225] || keys.held[229]) ? 1u << 17 : 0u) |
                                                      ((keys.held[224] || keys.held[228]) ? 1u << 18 : 0u);
        } else if (mouseObject && receiver == mouseObject && selector == "window") {
            result = mainWindow;
        } else if (mouseObject && receiver == mouseObject && selector == "clickCount") {
            result = 1;
        } else if (target == "QTMovie" && selector == "alloc") {
            result = newObject("QTMovie");
        } else if (target == "QTMovie" && selector == "initWithFile:error:") {
            if (!introPath || word(sp + 12) != introPath)
                return "unknown QTMovie file";
            if (auto error = word(sp + 16)) {
                const uint32_t none = 0;
                machine.write(error, &none, sizeof none);
            }
            movie = result = receiver;
        } else if (receiver == movieView && selector == "setMovie:" && word(sp + 12) == movie && movie) {
            movieBound = true;
        } else if (receiver == movieView && selector == "movie") {
            result = movieBound ? movie : 0;
        } else if (receiver == movieView && selector == "release") {
            const auto method = classes.at("MovieView").methods.at("dealloc");
            machine.write(sp + 8, &method.selector, 4);
            pc = method.implementation;
            return {};
        } else if (receiver == movie && selector == "release" && played) {
            instances.erase(movie);
            movie = 0;
        } else if (receiver == movieView && selector == "setDelegate:") {
            movieDelegate = word(sp + 12);
        } else if (receiver == movieView && selector == "delegate") {
            result = movieDelegate;
        } else if (receiver == movieView && selector == "setAcceptsTouchEvents:") {
            acceptsTouch = (word(sp + 12) & 255) != 0;
        } else if (receiver == movieView && selector == "setPreservesAspectRatio:") {
            aspect = (word(sp + 12) & 255) != 0;
        } else if (receiver == movieView && selector == "setBackgroundColor:") {
            backgroundColor = word(sp + 12);
        } else if (receiver == movieView && selector == "setControllerVisible:") {
            controls = (word(sp + 12) & 255) != 0;
        } else if (receiver == movie && selector == "setMuted:") {
            muted = (word(sp + 12) & 255) != 0;
        } else if (receiver == movie && selector == "play") {
            if (!movieBound || !movieView || !introPath || !context || context != current ||
                !wire::Display{backWidth, backHeight}.valid() || called.empty() ||
                called.back() != "startLogoVideo")
                return "unverified movie request";
            // The intro has fixed dimensions regardless of the restored
            // game resolution. The first engine clear selects the game target.
            if (played || !play(wire::Display::logicalWidth, wire::Display::logicalHeight, muted))
                return "movie playback failed";
            played = true;
            endNotice = newObject("NSNotification");
            for (const auto& sub : observers) {
                if (sub.center == notifications && (!sub.source || sub.source == movie) &&
                    (!sub.notification || stringValue(sub.notification) == "QTMovieDidEndNotification"))
                    pending.push_back({virtualTime + 220.0 / 30, sub.object, sub.selector, endNotice});
            }
        } else if (receiver == movie && selector == "stop" && played) {
            // The last frame of this synchronous movie has already drained.
            movieBound = false;
        } else if (receiver == movieView && selector == "setMovie:" && !word(sp + 12)) {
            movieBound = false;
        } else if (receiver == movieView && selector == "play:") {
            return "QTMovieView play:";
        } else if (target == "NSCursor" && selector == "hide") {
            ++cursorHidden;
        } else if (target == "NSCursor" && selector == "unhide") {
            if (cursorHidden)
                --cursorHidden;
        } else if (instances.contains(receiver) && selector == "retain") {
            ++extraRefs[receiver];
            result = receiver;
        } else if (instances.contains(receiver) && selector == "autorelease") {
            deferredReleases.push_back(receiver);
            result = receiver;
        } else if (instances.contains(receiver) && selector == "release" && extraRefs[receiver] > 0) {
            --extraRefs[receiver];
        } else if (views.contains(receiver) && selector == "setNeedsDisplay:") {
            if (word(sp + 12) & 255)
                dirty.insert(receiver);
            else
                dirty.erase(receiver);
        } else if (views.contains(receiver) && selector == "setHidden:") {
            if (word(sp + 12) & 255)
                hidden.insert(receiver);
            else
                hidden.erase(receiver);
        } else if (views.contains(receiver) && selector == "isHidden") {
            result = hidden.contains(receiver);
        } else if (views.contains(receiver) && selector == "setFrame:") {
            views[receiver] = rectangle(sp + 12);
        } else if (windows.contains(receiver) && selector == "makeFirstResponder:") {
            const auto v = word(sp + 12);
            if (!v || views.contains(v)) {
                firstResponder[receiver] = v;
                result = 1;
            }
        } else if (windows.contains(receiver) && selector == "firstResponder") {
            result = firstResponder[receiver];
        } else if (windows.contains(receiver) && selector == "isVisible") {
            result = windows.at(receiver).visible;
        } else if (windows.contains(receiver) && selector == "level") {
            result = windows.at(receiver).level;
        } else if (receiver == application && selector == "setPresentationOptions:") {
            presentation = word(sp + 12);
        } else if (receiver == application &&
                   (selector == "presentationOptions" || selector == "currentSystemPresentationOptions")) {
            result = presentation;
        } else if (receiver == application && selector == "mainMenu") {
            result = menu;
        } else if (receiver == application && selector == "setMainMenu:") {
            menu = word(sp + 12);
        } else if (windows.contains(receiver) && selector == "setStyleMask:") {
            windows.at(receiver).style = word(sp + 12);
        } else if (windows.contains(receiver) && selector == "styleMask") {
            result = windows.at(receiver).style;
        } else if (windows.contains(receiver) && selector == "setCollectionBehavior:") {
            collections[receiver] = word(sp + 12);
        } else if (windows.contains(receiver) && selector == "setMovableByWindowBackground:") {
            canMove[receiver] = (word(sp + 12) & 255) != 0;
        } else if (windows.contains(receiver) && selector == "setIgnoresMouseEvents:") {
            mouseIgnored[receiver] = (word(sp + 12) & 255) != 0;
        } else if (windows.contains(receiver) && selector == "orderFront:") {
            windows.at(receiver).visible = true;
        } else if (windows.contains(receiver) && selector == "makeKeyWindow") {
            mainWindow = receiver;
        } else if (receiver == application && selector == "activateIgnoringOtherApps:") {
            appActive = true;
        } else if (receiver == application && selector == "terminate:" && confirmedQuit()) {
            return "menu quit";
        } else if (receiver == application && selector == "isActive") {
            result = appActive;
        } else if (receiver == application && selector == "setActivationPolicy:") {
            appPolicy = word(sp + 12);
            result = 1;
        } else if (target == "NSNotificationCenter" && selector == "defaultCenter") {
            if (!notifications)
                notifications = newObject("NSNotificationCenter");
            result = notifications;
        } else if (target == "NSWorkspace" && selector == "sharedWorkspace") {
            if (!workspace)
                workspace = newObject("NSWorkspace");
            result = workspace;
        } else if (receiver == workspace && selector == "notificationCenter") {
            if (!wsNotifications)
                wsNotifications = newObject("NSNotificationCenter");
            result = wsNotifications;
        } else if (target == "NSNotificationCenter" && selector == "addObserver:selector:name:object:") {
            observers.push_back({receiver, word(sp + 12), word(sp + 16), word(sp + 20), word(sp + 24)});
        } else if (target == "NSNotificationCenter" && selector == "removeObserver:name:object:") {
            std::erase_if(observers, [&](const auto& s) {
                return s.center == receiver && s.object == word(sp + 12) &&
                       (!word(sp + 16) || word(sp + 16) == s.notification) &&
                       (!word(sp + 20) || word(sp + 20) == s.source);
            });
        } else if (target == "NSNotificationCenter" && selector == "removeObserver:") {
            std::erase_if(observers, [&](const auto& item) {
                return item.center == receiver && item.object == word(sp + 12);
            });
        } else if (views.contains(receiver) && selector == "addTrackingRect:owner:userData:assumeInside:") {
            (void)rectangle(sp + 12);
            result = ++trackingId;
            tracking.insert(result);
        } else if (views.contains(receiver) && selector == "removeTrackingRect:") {
            tracking.erase(word(sp + 12));
        } else if (views.contains(receiver) && selector == "setAutoresizingMask:") {
            autoSizing[receiver] = word(sp + 12);
        } else if (views.contains(receiver) && selector == "removeFromSuperview") {
            parents.erase(receiver);
            for (auto& [key, win] : windows)
                if (win.view == receiver)
                    win.view = 0;
        } else if (views.contains(receiver) && selector == "addSubview:") {
            parents[word(sp + 12)] = receiver;
        } else if (views.contains(receiver) && selector == "superview") {
            result = parents[receiver];
        } else if (views.contains(receiver) && selector == "window") {
            auto v = receiver;
            for (unsigned i = 0; v && i < 64; ++i) {
                if (mainWindow && windows.at(mainWindow).view == v) {
                    result = mainWindow;
                    break;
                }
                v = parents[v];
            }
        } else if (receiver == context && selector == "flushBuffer") {
            return swapDisplay(pc, sp);
        } else if (receiver == context && selector == "makeCurrentContext") {
            current = context;
        } else if (target == "NSOpenGLContext" && selector == "currentContext") {
            result = current;
        } else if (target == "NSOpenGLContext" && selector == "clearCurrentContext") {
            current = 0;
        } else if (receiver == context && selector == "CGLContextObj") {
            result = context;
        } else if (receiver == pixelFormat && selector == "CGLPixelFormatObj") {
            result = pixelFormat;
        } else if (receiver == context && selector == "setView:") {
            drawable = word(sp + 12);
            if (drawable && !views.contains(drawable))
                return "unknown drawable";
        } else if (receiver == context && selector == "update") {
            ++updateSerial;
        } else if (receiver == context && selector == "view") {
            result = drawable;
        } else if (receiver == context && selector == "setValues:forParameter:" && word(sp + 16) == 222) {
            interval = static_cast<int32_t>(word(word(sp + 12)));
        } else if (receiver == context && selector == "getValues:forParameter:" && word(sp + 16) == 222) {
            machine.write(word(sp + 12), &interval, 4);
        } else if (target == "GameWindow" && instances.contains(receiver) &&
                   selector == "initWithContentRect:styleMask:backing:defer:") {
            auto& win = windows[receiver];
            win.frame = rectangle(sp + 12);
            win.style = word(sp + 28);
            win.backing = word(sp + 32);
            win.deferred = (word(sp + 36) & 255) != 0;
            win.view = allocate(16);
            instances.emplace(win.view, "NSView");
            views[win.view] = {0, 0, win.frame.w, win.frame.h};
            mainWindow = receiver;
            result = receiver;
        } else if (windows.contains(receiver) && selector == "setPreservesContentDuringLiveResize:") {
            windows.at(receiver).liveResize = (word(sp + 12) & 255) != 0;
        } else if (windows.contains(receiver) && selector == "setRestorable:") {
            windows.at(receiver).restorable = (word(sp + 12) & 255) != 0;
        } else if (windows.contains(receiver) && selector == "setHidesOnDeactivate:") {
            windows.at(receiver).hideOnDeactivate = (word(sp + 12) & 255) != 0;
        } else if (windows.contains(receiver) && selector == "setOpaque:") {
            windows.at(receiver).opaque = (word(sp + 12) & 255) != 0;
        } else if (windows.contains(receiver) && selector == "setHasShadow:") {
            windows.at(receiver).shadow = (word(sp + 12) & 255) != 0;
        } else if (windows.contains(receiver) && selector == "setLevel:") {
            windows.at(receiver).level = word(sp + 12);
        } else if (windows.contains(receiver) && selector == "setBackgroundColor:") {
            windows.at(receiver).background = word(sp + 12);
        } else if (windows.contains(receiver) &&
                   (selector == "setFrame:display:" || selector == "setFrame:display:animate:")) {
            windows.at(receiver).frame = rectangle(sp + 12);
        } else if (target == "NSColor" && (selector == "blackColor" || selector == "clearColor")) {
            result = allocate(16);
            instances.emplace(result, "NSColor");
            const float rgba[4] = {0, 0, 0, selector == "blackColor" ? 1.f : 0.f};
            machine.write(result, rgba, sizeof rgba);
        } else if (windows.contains(receiver) && selector == "setDelegate:") {
            windows.at(receiver).delegate = word(sp + 12);
        } else if (windows.contains(receiver) && selector == "setTitle:") {
            windows.at(receiver).title = word(sp + 12);
        } else if (windows.contains(receiver) && selector == "setContentView:") {
            windows.at(receiver).view = word(sp + 12);
        } else if (windows.contains(receiver) && selector == "contentView") {
            result = windows.at(receiver).view;
        } else if (windows.contains(receiver) && selector == "setReleasedWhenClosed:") {
            windows.at(receiver).releaseOnClose = (word(sp + 12) & 255) != 0;
        } else if (windows.contains(receiver) && selector == "setAcceptsMouseMovedEvents:") {
            windows.at(receiver).mouseMove = (word(sp + 12) & 255) != 0;
        } else if (windows.contains(receiver) && selector == "center" && displayQueried) {
            auto& rect = windows.at(receiver).frame;
            rect.x = (screen.dmPelsWidth - rect.w) / 2;
            rect.y = (screen.dmPelsHeight - rect.h) / 2;
        } else if (windows.contains(receiver) && selector == "makeKeyAndOrderFront:") {
            windows.at(receiver).visible = true;
            mainWindow = receiver;
        } else if (receiver == application && selector == "mainWindow") {
            result = mainWindow;
        } else
            return foundationMessage(pc, sp, receiver, target, selector);
        return completeCall(pc, sp, result);
    }
    std::string foundationMessage(uint32_t& pc, uint32_t sp, uint32_t receiver, const std::string& target,
                                  const std::string& selector) {
        uint32_t result = 0;
        if (target == "NSString" && selector == "alloc") {
            result = allocate(16);
            instances.emplace(result, "NSString");
        } else if (target == "NSString" && instances.contains(receiver) && selector == "initWithString:") {
            result = newString(stringValue(word(sp + 12)), receiver);
        } else if (target == "NSString" && instances.contains(receiver) &&
                   selector == "initWithUTF8String:") {
            result = newString(cString(word(sp + 12)), receiver);
        } else if (target == "NSString" && instances.contains(receiver) && selector == "initWithFormat:") {
            result = newString(formatString(word(sp + 12), sp + 16), receiver);
        } else if (target == "NSString" && instances.contains(receiver) &&
                   selector == "initWithCString:encoding:") {
            auto enc = word(sp + 16);
            if (enc != 4 && enc != 1)
                return "unsupported NSString encoding";
            result = newString(cString(word(sp + 12)), receiver);
        } else if (target == "NSString" && selector == "stringWithFormat:") {
            result = newString(formatString(word(sp + 12), sp + 16));
        } else if (target == "NSString" && selector == "stringWithUTF8String:") {
            result = newString(cString(word(sp + 12)));
        } else if (target == "NSUserDefaults" && selector == "standardUserDefaults") {
            if (!defaults) {
                defaults = allocate(16);
                instances.emplace(defaults, "NSUserDefaults");
                configured = true;
                prefs["ScreenWidth"] = number(sessionFiles.display.w);
                prefs["ScreenHeight"] = number(sessionFiles.display.h);
                prefs["FullScreen"] = number(sessionFiles.display.fullscreen);
            }
            result = defaults;
        } else if (numbers.contains(receiver) &&
                   (selector == "integerValue" || selector == "intValue" || selector == "boolValue")) {
            result = numbers.at(receiver);
            if (selector == "boolValue")
                result = result != 0;
        } else if (receiver == defaults && selector == "synchronize") {
            // Keep the guest objects alive. Persist display values only after
            // the selected mode has successfully reached the renderer.
            synchronizedPrefs = prefs;
            result = 1;
        } else if (receiver == defaults && (selector == "objectForKey:" || selector == "stringForKey:" ||
                                            selector == "integerForKey:" || selector == "boolForKey:")) {
            const auto key = stringValue(word(sp + 12));
            if (key.empty())
                return "unreadable NSUserDefaults key";
            result = prefs.contains(key) ? prefs.at(key) : 0;
            if (selector == "integerForKey:" || selector == "boolForKey:") {
                if (result)
                    result = numbers.at(result);
                if (selector == "boolForKey:")
                    result = result != 0;
            }
        } else if (receiver == defaults &&
                   (selector == "setObject:forKey:" || selector == "setInteger:forKey:" ||
                    selector == "setBool:forKey:")) {
            const auto key = stringValue(word(sp + 16));
            if (key.empty())
                return "unreadable NSUserDefaults key";
            const auto value = word(sp + 12);
            prefs[key] = selector == "setObject:forKey:"
                             ? value
                             : number(selector == "setBool:forKey:" ? value & 255 : value);
        } else if (target == "NSBundle" && selector == "mainBundle") {
            if (!bundle) {
                bundle = allocate(16);
                instances.emplace(bundle, "NSBundle");
            }
            result = bundle;
        } else if (receiver == bundle && selector == "infoDictionary") {
            if (!infoDictionary)
                infoDictionary = newObject("NSDictionary");
            result = infoDictionary;
        } else if ((receiver == infoDictionary && selector == "objectForKey:") ||
                   (receiver == bundle && selector == "objectForInfoDictionaryKey:")) {
            result = infoValue(word(sp + 12));
        } else if (receiver == bundle && selector == "bundleIdentifier") {
            result = newString("com.gameloft.gangstar2mac");
        } else if (target == "NSFileManager" && selector == "defaultManager") {
            if (!fileManager)
                fileManager = newObject("NSFileManager");
            result = fileManager;
        } else if (receiver == fileManager &&
                   (selector == "fileExistsAtPath:" || selector == "fileExistsAtPath:isDirectory:")) {
            auto path = stringValue(word(sp + 12));
            if (!userPath(path))
                return "fileExists " + path;
            result = dirs.contains(path);
            if (selector == "fileExistsAtPath:isDirectory:" && word(sp + 16))
                machine.write(word(sp + 16), &result, 1);
            if (const auto* file = sessionFiles.find(path))
                result = file->exists;
        } else if (receiver == fileManager &&
                   (selector == "createDirectoryAtPath:withIntermediateDirectories:attributes:error:" ||
                    selector == "createDirectoryAtPath:attributes:")) {
            auto path = stringValue(word(sp + 12));
            if (!userPath(path))
                return "unavailable virtual directory";
            if (selector == "createDirectoryAtPath:withIntermediateDirectories:attributes:error:" &&
                (word(sp + 16) & 255)) {
                for (auto pos = path.find('/', 1); pos != std::string::npos; pos = path.find('/', pos + 1))
                    dirs.insert(path.substr(0, pos));
            }
            if (dirs.contains(path.substr(0, path.rfind('/')))) {
                dirs.insert(path);
                result = 1;
            }
        } else if (target == "sendInfo" && selector == "IGPSendGameInfo:::") {
            // Offline compatibility host. Do not inspect or forward any
            // telemetry arguments, construct network requests or mark as sent.
            ++offlineRequests;
            result = 0;
        } else if (target == "NSLocale" && selector == "preferredLanguages") {
            result = newObject("NSArray");
            auto lang = GetUserDefaultUILanguage();
            if (PRIMARYLANGID(lang) == LANG_CHINESE)
                arrays[result].push_back(
                    newString(SUBLANGID(lang) == SUBLANG_CHINESE_SIMPLIFIED ? "zh-Hans" : "zh-Hant"));
            arrays[result].push_back(newString("en"));
        } else if (arrays.contains(receiver) && selector == "count") {
            result = static_cast<uint32_t>(arrays.at(receiver).size());
        } else if (arrays.contains(receiver) && selector == "objectAtIndex:") {
            result = arrays.at(receiver).at(word(sp + 12));
        } else if (arrays.contains(receiver) && selector == "lastObject") {
            result = arrays.at(receiver).empty() ? 0 : arrays.at(receiver).back();
        } else if (receiver == bundle && selector == "bundlePath") {
            result = newString("/Game/GangstarMV.app");
        } else if (receiver == bundle && selector == "resourcePath") {
            result = newString("/Game/GangstarMV.app/Contents/Resources");
        } else if (receiver == bundle && selector == "executablePath") {
            result = newString("/Game/GangstarMV.app/Contents/MacOS/GangstarMV");
        } else if (receiver == bundle && selector == "pathForResource:ofType:") {
            auto base = stringValue(word(sp + 12));
            auto ext = stringValue(word(sp + 16));
            auto file = base + (ext.empty() ? "" : "." + ext);
            if (file != "intro.mov" && file != "MainMenu.nib")
                return "unregistered bundle resource";
            result = newString("/Game/GangstarMV.app/Contents/Resources/" + file);
            if (file == "intro.mov")
                introPath = result;
        } else if (strings.contains(receiver) &&
                   (selector == "UTF8String" || selector == "fileSystemRepresentation" ||
                    (selector == "cStringUsingEncoding:" && (word(sp + 12) == 4 || word(sp + 12) == 1)))) {
            result = word(receiver + 8);
        } else if (strings.contains(receiver) && (selector == "isEqualToString:" || selector == "isEqual:")) {
            result = word(sp + 12) && strings.at(receiver) == stringValue(word(sp + 12));
        } else if (strings.contains(receiver) && selector == "stringByAppendingString:") {
            result = newString(strings.at(receiver) + stringValue(word(sp + 12)));
        } else if (strings.contains(receiver) && (selector == "hasPrefix:" || selector == "hasSuffix:")) {
            const auto other = stringValue(word(sp + 12));
            result = selector == "hasPrefix:" ? strings.at(receiver).starts_with(other)
                                              : strings.at(receiver).ends_with(other);
        } else if (strings.contains(receiver) && selector == "compare:") {
            auto order = strings.at(receiver).compare(stringValue(word(sp + 12)));
            result = order < 0 ? UINT32_MAX : order > 0 ? 1u : 0u;
        } else if (strings.contains(receiver) && selector == "release") {
            if (synchronizedPrefs.empty() ||
                std::none_of(synchronizedPrefs.begin(), synchronizedPrefs.end(),
                             [receiver](const auto& p) { return p.second == receiver; })) {
                strings.erase(receiver);
                instances.erase(receiver);
            }
        } else if (strings.contains(receiver) &&
                   (selector == "substringToIndex:" || selector == "substringFromIndex:" ||
                    selector == "substringWithRange:" || selector == "lowercaseString" ||
                    selector == "uppercaseString" || selector == "characterAtIndex:")) {
            auto text = strings.at(receiver);
            if (std::any_of(text.begin(), text.end(), [](unsigned char c) { return c > 127; }))
                return "Unicode NSString indexing required";
            if (selector == "lowercaseString" || selector == "uppercaseString") {
                for (auto& c : text)
                    c = static_cast<char>(selector == "lowercaseString" ? std::tolower(c) : std::toupper(c));
                result = newString(text);
            } else {
                auto index = word(sp + 12);
                if (index > text.size())
                    return "NSString index out of range";
                if (selector == "characterAtIndex:")
                    result = static_cast<unsigned char>(text.at(index));
                else if (selector == "substringWithRange:") {
                    if (word(sp + 16) > text.size() - index)
                        return "NSString range";
                    result = newString(text.substr(index, word(sp + 16)));
                } else
                    result = newString(selector == "substringToIndex:" ? text.substr(0, index)
                                                                       : text.substr(index));
            }
        } else if (strings.contains(receiver) && selector == "length") {
            result = static_cast<uint32_t>(strings.at(receiver).size());
        } else if (strings.contains(receiver) && selector == "stringByAppendingPathComponent:") {
            result = newString(strings.at(receiver) + "/" + stringValue(word(sp + 12)));
        } else if (target == "NSNotification" && selector == "object") {
            result = receiver == endNotice ? movie : application;
        } else if ((target == "NSApplication" || target == "GameApplication") &&
                   selector == "sharedApplication") {
            result = application;
        } else if (receiver == application && selector == "delegate") {
            result = delegate;
        } else if (classes.contains(target) && selector == "alloc") {
            result = instance(target);
        } else if (instances.contains(receiver) && classes.contains(target) &&
                   classes.at(target).methods.contains(selector)) {
            pc = classes.at(target).methods.at(selector).implementation;
            return {};
        } else if (target == "NSAutoreleasePool" && selector == "alloc") {
            result = allocate(16);
            pools.insert(result);
        } else if (pools.contains(receiver) && selector == "init") {
            result = receiver;
        } else if (pools.contains(receiver) && (selector == "drain" || selector == "release")) {
            pools.erase(receiver);
            releaseBlock(receiver);
        } else
            return "_objc_msgSend [" + target + " " + selector + "]";
        return completeCall(pc, sp, result);
    }
    std::string controllerCall(const std::string& name, uint32_t& pc, uint32_t sp) {
        uint32_t result = 0;
        if (name == "_SDL_GL_SwapBuffers") {
            return swapDisplay(pc, sp);
        } else if ((name == "_SDL_Init" || name == "_SDL_InitSubSystem") && word(sp + 4) == 0x21 && current &&
                   mainWindow) {
            sdl |= 0x21;
            started = std::chrono::steady_clock::now();
        } else if (name == "_SDL_PumpEvents" && sdl) {
            if (++eventPumps > 5200u && phase < wire::Phase::title)
                return "input poll limit";
            // frameNo starts at the menu. A title motion needs the same
            // window notification before the view can receive mouseMoved:.
            if (!keyWindow && (frameNo || (phase == wire::Phase::title && !inputs.empty()))) {
                keyWindow = true;
                appActive = true;
                return dispatchInput(pc, sp, "windowDidBecomeKey:", true);
            }
            if (!inputs.empty() && inputs.front().kind <= Kind::rightRelease) {
                auto event = inputs.front();
                if (phase == wire::Phase::menu && page == Page::main)
                    event = input::mainMenuPointer(event, drag, rightDrag);
                // Win32 can deliver a press without a preceding move (e.g.
                // after a page change). Let the menu sample the exact target
                // first, leaving the one real press at the head of the queue.
                const bool hover = (phase == wire::Phase::menu || inSettings()) && event.kind == Kind::press &&
                                   (!lastMove || lastMove < menuOpened || mx != event.x || my != event.y);
                if (hover)
                    event.kind = Kind::motion;
                const auto now = std::chrono::steady_clock::now();
                const auto settling = std::chrono::milliseconds(50);
                if (!cameraActive && ((event.kind == Kind::press && lastMove &&
                                       (frameNo - lastMove < 2 || now - movedAt < settling)) ||
                                      (event.kind == Kind::release &&
                                       (frameNo - lastPress < 2 || now - pressedAt < settling)) ||
                                      (event.kind == Kind::motion && lastRelease && frameNo < lastRelease + 2)))
                    return completeCall(pc, sp, 0);
                if (!hover)
                    inputs.pop_front();
                mx = event.x;
                my = event.y;
                // Keep hover tracking and the software cursor in display coordinates.
                // Only the original VIDEO widgets need their old hit-test positions.
                nativeMouseY = inSettings() && settings.video()
                                   ? input::Settings::videoPointerY(mx, my)
                                   : my;
                ++mouseEvents;
                // The 1.0.0 view has rightMouseDown/Up but no rightMouseDragged.
                rightEvent = event.kind == Kind::rightPress || event.kind == Kind::rightRelease;
                const char* sel = drag ? "mouseDragged:" : "mouseMoved:";
                if (rightEvent) {
                    rightDrag = event.kind == Kind::rightPress;
                    sel = rightDrag ? "rightMouseDown:" : "rightMouseUp:";
                }
                if (event.kind == Kind::motion) {
                    lastMove = frameNo;
                    movedAt = now;
                }
                if (event.kind == Kind::press) {
                    sel = "mouseDown:";
                    drag = true;
                    confirmYes = false;
                    lastPress = frameNo;
                    pressedAt = now;
                }
                if (event.kind == Kind::release) {
                    sel = "mouseUp:";
                    drag = false;
                    lastRelease = frameNo;
                }
                return dispatchInput(pc, sp, sel);
            }
        } else if (name == "_SDL_PeepEvents" && sdl) {
            const auto action = word(sp + 12), from = word(sp + 16), to = word(sp + 20);
            if (!action && word(sp + 8))
                return "SDL event enqueue";
            const auto kind = 0x300u + keyStep;
            // This build polls the SDL keyboard range using SDL_GETEVENT.
            // The key symbol is at offset 16, after the physical scancode.

            if (keyAt && keyStep < 2 && swaps >= keyAt + keyStep * 2 && from <= kind &&
                to >= kind && action == 2 && word(sp + 8)) {
                const uint32_t event[7] = {kind, 1u, keyStep ? 0u : 1u, 44u, 32u, 0u, 32u};
                machine.write(word(sp + 4), event, sizeof event);
                result = 1;
                ++keyStep;
            } else if (!inputs.empty() && action == 2 && word(sp + 8)) {
                const auto event = inputs.front();
                if (event.kind == Kind::keyDown || event.kind == Kind::keyUp) {
                    const bool down = event.kind == Kind::keyDown;
                    const uint32_t type = down ? 0x300 : 0x301;
                    if (type >= from && type <= to) {
                        inputs.pop_front();
                        const auto scan = keys.change(event.code, down);
                        if (!scan)
                            return completeCall(pc, sp, 0);
                        const auto data = input::keyboard(scan, down);
                        machine.write(word(sp + 4), data.data(), sizeof data);
                        ++keyEvents;
                        result = 1;
                    }
                }
            }
        } else if (name == "_SDL_JoystickUpdate" && joystickStarted) {
            result = 0;
        } else if (name == "_SDL_GetKeyName" || name == "_SDL_GetScancodeName") {
            const auto code = word(sp + 4);
            const auto sym = name == "_SDL_GetScancodeName" ? input::symbol(code) : code;
            if (!keyNames.contains(sym))
                keyNames[sym] = word(newString(input::keyName(sym)) + 8);
            result = keyNames.at(sym);
        } else if (name == "_SDL_EnableUNICODE" && sdl) {
            result = unicode;
            if (word(sp + 4) <= 1)
                unicode = word(sp + 4);
        } else if (name == "_SDL_GL_SetAttribute" && sdl) {
            attributes[word(sp + 4)] = word(sp + 8);
        } else if (name == "_SDL_WM_SetCaption" && sdl) {
            caption = cString(word(sp + 4));
        } else if (name == "_SDL_SetVideoMode" && sdl) {
            return name + " " + std::to_string(word(sp + 4)) + "x" + std::to_string(word(sp + 8)) +
                   " flags=" + std::to_string(word(sp + 16));
        } else if (name == "_SDL_WasInit") {
            const auto mask = word(sp + 4);
            result = (sdl | (joystickStarted ? 0x200 : 0)) & (mask ? mask : UINT32_MAX);
        } else if (name == "_SDL_GetTicks" && (sdl & 1)) {
            result = static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                               std::chrono::steady_clock::now() - started)
                                               .count());
        } else if (name == "_SDL_ShowCursor" && (sdl & 0x20)) {
            result = showCursor;
            if (word(sp + 4) != UINT32_MAX)
                showCursor = word(sp + 4) != 0;
        } else if (name == "_SDL_GetAppState" && (sdl & 0x20)) {
            result = appActive ? 7 : 4;
        } else if (name == "_SDL_GetError" && sdl) {
            result = word(newString("") + 8);
        } else if ((name == "_SDL_Init" || name == "_SDL_InitSubSystem") && word(sp + 4) == 0x200) {
            joystickStarted = true;
            pads = 0;
            for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i) {
                XINPUT_STATE state{};
                if (XInputGetState(i, &state) == ERROR_SUCCESS)
                    ++pads;
            }
        } else if (name == "_SDL_NumJoysticks" && joystickStarted) {
            result = pads;
        } else if (name == "_SDL_JoystickOpened" && joystickStarted) {
            result = joystickHandles.contains(word(sp + 4)) ? 1 : 0;
        } else if (name == "_SDL_JoystickOpen" && joystickStarted) {
            const auto index = word(sp + 4);
            if (index < pads) {
                if (!joystickHandles.contains(index))
                    joystickHandles.emplace(index, allocate(16));
                result = joystickHandles.at(index);
            }
        } else if (name == "_SDL_JoystickClose" && joystickStarted) {
            const auto addr = word(sp + 4);
            std::erase_if(joystickHandles, [addr](const auto& entry) { return entry.second == addr; });
        } else if (name == "_SDL_QuitSubSystem" && word(sp + 4) == 0x200) {
            joystickStarted = false;
            joystickHandles.clear();
            pads = 0;
        } else if (name.starts_with("_SDL_")) {
            std::ostringstream s;
            s << name << "(0x" << std::hex << word(sp + 4) << ")";
            return s.str();
        } else
            return name;
        return completeCall(pc, sp, result);
    }
    std::string completeCall(uint32_t& pc, uint32_t sp, uint32_t result, uint32_t pop = 0) {
        pc = word(sp);
        const auto next = sp + 4 + pop;
        machine.set(Reg::esp, next);
        machine.set(Reg::eax, result);
        return {};
    }

  public:
    std::string counts() const {
        std::string trace;
        trace = "settings=" + std::to_string(settingsVisits) + " info=" + std::to_string(infoVisits) +
                " back=" + std::to_string(menuReturns) + " confirm=" + std::to_string(confirmVisits) +
                " prefs=" + std::to_string(sessionFiles.preferences.bytes.size()) +
                " save bytes=" + std::to_string(sessionFiles.save.bytes.size()) +
                " mouse=" + std::to_string(mouseEvents) + " nav=" + std::to_string(navEvents) +
                " keys=" + std::to_string(keyEvents) +
                " menu fade resets skipped=" + std::to_string(menuFadeResets) +
                " held during fade=" + std::to_string(fadingWithButton) +
                " camera samples=" + std::to_string(cameraSamples) +
                " pointer frames=" + std::to_string(lastMove) + "/" + std::to_string(lastPress) + "/" +
                std::to_string(lastRelease) + " main@" + std::to_string(menuOpened) +
                " new=" + std::to_string(sawNewGameButton) + " skip=" + std::to_string(skipLabel) +
                " dialog=" + std::to_string(dialog) + " world=" + std::to_string(worldStart) +
                " key=" + std::to_string(keyStep) + "@" + std::to_string(keyAt) +
                " drawView ticks=" + std::to_string(timerFrames) + " btn=" + std::to_string(menuHits) + "@" +
                std::to_string(menuStart) + " timers=" + std::to_string(timers.size()) +
                " repeats=" + std::to_string(repeats) + " polls=" + std::to_string(eventPumps) +
                " ticks=" + std::to_string(importTicks) + " ";
        for (auto& [key, t] : timers)
            trace += stringAt(t.selector) + "@" + std::to_string(t.delay) + " ";
        for (auto& name : called)
            trace += name + " ";

        return (played ? "QTMovie play -> 220 frames | " + trace + " | " : "") +
               (sink ? "audio frames=" + std::to_string(mixedFrames) +
                           " audible=" + std::to_string(audibleBlocks) +
                           " story audio=" + std::to_string(storyAudio) + " | "
                     : "") +
               "gl calls=" + std::to_string(glCalls) + " clears=" + std::to_string(clears) +
               " swaps=" + std::to_string(swaps) + " warmups=" + std::to_string(warmups) +
               " indexed=" + std::to_string(batches) +
               " | workers=" + std::to_string(threadCount - 1 - bool(mixThread)) +
               " | stream refs=" + std::to_string(streams) +
               ", exit callbacks=" + std::to_string(handlers.size()) + ", logs=" + std::to_string(logs) +
               (openCount
                    ? " | DAT opens=" + std::to_string(openCount) + " first=" + std::to_string(firstId) +
                          " last=" + std::to_string(lastId) + " live=" + std::to_string(files.size()) +
                          " read=" + std::to_string(bytesRead) + " textures=" + std::to_string(uploads)
                    : "") +
               (offlineRequests ? " | offline requests declined=" + std::to_string(offlineRequests) : "") +
               (appStarted ? " | GameDelegate launch dispatched" : "") +
               (displayQueried ? " | primary=" + std::to_string(screen.dmPelsWidth) + "x" +
                                     std::to_string(screen.dmPelsHeight)
                               : "") +
               (configured ? " | seeded" : " | fresh") +
               (mainWindow ? " | GameWindow=" + std::to_string(int(windows.at(mainWindow).frame.w)) + "x" +
                                 std::to_string(int(windows.at(mainWindow).frame.h))
                           : "") +
               (context ? " | context current=" + std::to_string(context == current) +
                              " backing=" + std::to_string(backWidth) + "x" + std::to_string(backHeight)
                        : "");
    }
    Cpu(const mac::Image& image, std::span<const uint8_t> file, const Query& callback,
        const PlayIntro& player, const Submit& dispatch, const mac::DatReader& resources, const DrawUi& ui,
        const PlayAudio& audio, const std::filesystem::path& saves)
        : query(callback), play(player), submit(dispatch), drawUi(ui), playAudio(audio), dat(resources),
          sessionFiles(saves) {
        worldSettings.initialize(machine);
        glyphs.initialize(machine);
        for (auto& seg : image.segments) {
            if (!seg.protection || !seg.size)
                continue;
            if (seg.size > 64u * 1024 * 1024 || uint64_t(seg.address) + seg.size > heap)
                throw std::runtime_error("guest range outside probe limits");
            machine.map(seg.address, seg.size, seg.protection & 7);
            if (seg.fileSize)
                machine.write(seg.address, file.data() + seg.fileOffset, seg.fileSize);
        }
        readClasses(image);
        application = instance("GameApplication");
        std::unordered_map<std::string, uint32_t> addresses;
        const std::string_view compares[] = {"_strcmp", "_strncmp", "_strcasecmp", "_strncasecmp"};
        for (const auto& item : image.imports) {
            if (!item.addend && (item.name == "_fmin" || item.name == "_fmax")) {
                const uint32_t fn = minFn + (item.name == "_fmax" ? 64u : 0u);
                machine.write(item.slot, &fn, 4);
                continue;
            }
            if (!item.addend) {
                auto it = std::find(std::begin(compares), std::end(compares), item.name);
                if (it != std::end(compares)) {
                    const uint32_t cmp = compareFn + 64 * static_cast<uint32_t>(it - std::begin(compares));
                    machine.write(item.slot, &cmp, 4);
                    continue;
                }
            }
            if (item.name == "_ftell" && !item.addend) {
                machine.write(item.slot, &tellFn, 4);
                continue;
            }
            if (item.name == "_memcpy" && !item.addend) {
                machine.write(item.slot, &copyFn, 4);
                continue;
            }
            auto [it, inserted] =
                addresses.emplace(item.name, external + gap * static_cast<uint32_t>(names.size()));
            if (inserted)
                names.push_back(item.name);
            if (inserted && item.name == "__ZNSs4_Rep20_S_empty_rep_storageE") {
                emptyStringRep = it->second;
                machine.map(emptyStringRep, gap, readable);
            }
            if (inserted &&
                (item.name == "_NSViewGlobalFrameDidChangeNotification" ||
                 item.name == "_NSWorkspaceDidWakeNotification" ||
                 item.name == "_NSWorkspaceWillSleepNotification" ||
                 item.name == "_QTMovieDidEndNotification" || item.name == "_NSDefaultRunLoopMode" ||
                 item.name == "_kTISPropertyInputSourceID")) {
                auto token = newString(item.name.substr(1));
                machine.map(it->second, gap, readable);
                machine.write(it->second, &token, 4);
            }
            if (inserted && (item.name.starts_with("__ZTVSt") || item.name.starts_with("__ZTTSt"))) {
                machine.map(it->second, gap, readable);
                if (item.name.starts_with("__ZTVSt18basic_stringstream") ||
                    item.name.starts_with("__ZTVSt19basic_ostringstream")) {
                    const uint32_t offset = item.name.starts_with("__ZTVSt18") ? 52u : 44u;
                    machine.write(it->second, &offset, 4);
                }
            }
            if (inserted && item.name == "_kCFBundleVersionKey") {
                auto key = newString("CFBundleVersion");
                machine.map(it->second, gap, readable);
                machine.write(it->second, &key, 4);
            }
            if (inserted && (item.name == "___stderrp" || item.name == "___stdoutp")) {
                auto obj = allocate(128);
                stdStreams.insert(obj);
                machine.map(it->second, gap, readable);
                machine.write(it->second, &obj, 4);
            }
            if (inserted && item.name == "__DefaultRuneLocale") {
                // 32-bit Darwin C locale. Three 256-entry tables follow the 52-byte header.
                struct RuneTables {
                    uint8_t header[52];
                    uint32_t flags[256], lower[256], upper[256];
                };
                RuneTables locale{};
                for (int c = 0; c < 256; ++c) {
                    locale.lower[c] = static_cast<uint32_t>(std::tolower(c));
                    locale.upper[c] = static_cast<uint32_t>(std::toupper(c));
                    if (c >= 128)
                        continue;
                    locale.flags[c] = (std::isalpha(c) ? 0x100u : 0) | (std::iscntrl(c) ? 0x200u : 0) |
                                      (std::isdigit(c) ? 0x400u + c - '0' : 0) |
                                      (std::isgraph(c) ? 0x800u : 0) | (std::islower(c) ? 0x1000u : 0) |
                                      (std::ispunct(c) ? 0x2000u : 0) | (std::isspace(c) ? 0x4000u : 0) |
                                      (std::isupper(c) ? 0x8000u : 0) | (std::isxdigit(c) ? 0x10000u : 0) |
                                      (std::isblank(c) ? 0x20000u : 0) | (std::isprint(c) ? 0x40000u : 0);
                }
                machine.map(it->second, gap, readable);
                machine.write(it->second, &locale, sizeof locale);
            }
            if (inserted && item.name == "_NSApp") {
                machine.map(it->second, gap, readable);
                machine.write(it->second, &application, 4);
            }
            if (inserted && item.name == "___stack_chk_guard") {
                std::array<uint8_t, 32> guard{};
                if (BCryptGenRandom(nullptr, guard.data(), static_cast<ULONG>(guard.size()),
                                    BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
                    throw std::runtime_error("system random source unavailable");
                machine.map(it->second, gap, readable);
                machine.write(it->second, guard.data(), guard.size());
            }
            const uint32_t value = it->second + item.addend;
            machine.write(item.slot, &value, 4);
        }
        menuSoundReturn = external + gap * static_cast<uint32_t>(names.size());
        names.emplace_back("GMV_menuSoundReturn");
        machine.seal();
        machine.save(initialState);
    }

    std::string run(uint32_t function, bool startup, const Pending* deferred = nullptr) {
        uint32_t sp = stack + stackSize - 0x1000;
        const uint32_t argv0 = sp + 128;
        const char app[] = "GangstarMV";
        machine.write(argv0, app, sizeof app);
        const uint32_t params[] = {1, argv0, 0, 0, 0};
        machine.write(sp, params, sizeof params);
        if (deferred) {
            const uint32_t args[] = {returned, deferred->target, deferred->sel, deferred->param};
            sp -= 20;
            machine.write(sp, args, sizeof args);
        } else if (!startup) {
            const uint32_t arguments[] = {returned, 1, sp + 4, sp + 12, sp + 16};
            sp -= sizeof arguments;
            machine.write(sp, arguments, sizeof arguments);
        }
        machine.set(Reg::esp, sp);
        // The application entry enumerates display modes via Win32. Allow
        // for a busy desktop without relaxing individual initializer limits.
        const auto timeout = deferred ? 48 : startup ? 12 : 2;
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeout);
        unsigned frameStart = swaps;
        threads[tid].pc = function;
        unsigned slices = 0;
        std::array<std::string_view, 8> lastCalls{};
        unsigned calls = 0;
        // Fullscreen startup may query every entry returned by
        // CGDisplayCopyAllDisplayModes before the first deferred callback.
        const unsigned limit = deferred ? 7000000u : startup ? 2048u + 32u * 4096u : 2048u;
        for (; calls < limit && std::chrono::steady_clock::now() < deadline; calls++) {
            if (deferred && swaps != frameStart) {
                deadline = std::chrono::steady_clock::now() + std::chrono::seconds(40);
                frameStart = swaps;
                calls = 0;
                slices = 0;
            }
            guestMicros += 20;
            if (yieldNow || ((threadCount > 1 || audioRunning) && calls % 64 == 0)) {
                yieldNow = false;
                if (!switchThread(function))
                    return "guest threads waiting";
            }
            ++importTicks;
            const auto exit = machine.run(function, 48000);
            const auto pc = exit.pc;
            if (exit.why == Stop::returnedToHost) {
                if (tid == 1)
                    return {};
                if (tid == mixThread)
                    finishMix();
                function = 0;
                threads[tid].pc = 0;
                yieldNow = true;
                continue;
            }
            if (exit.why == Stop::budget && deferred && ++slices <= 3000) {
                function = pc;
                yieldNow = threadCount > 1;
                continue;
            }
            if (exit.why == Stop::import && (pc - external) / gap < names.size()) {
                const auto& name = names[(pc - external) / gap];
                lastCalls[calls % 8] = name;
                auto reason = platformCall(name, function);
                if (!reason.empty())
                    return reason;
                if (function == returned) {
                    if (tid == 1)
                        return {};
                    if (tid == mixThread)
                        finishMix();
                    function = 0;
                    threads[tid].pc = 0;
                    yieldNow = true;
                }
                continue;
            }
            std::ostringstream text;
            text << (exit.why == Stop::budget ? "budget" : "unknown import") << " pc=0x" << std::hex << pc;
            return text.str();
        }
        std::ostringstream budget;
        budget << "call budget " << calls << " slices=" << slices << " tid=" << tid << " pc=0x" << std::hex
               << function;
        for (uint32_t i = 0; i < 8; i++)
            budget << " " << lastCalls[(i + calls) % 8];
        for (auto& [k, s] : files)
            budget << std::dec << " " << (k == recentStream ? "*" : "") << s.pos << "/" << s.bytes.size();
        return budget.str();
    }
    std::string dispatch() {
        for (unsigned i = 0; i < 1800u; ++i) {
            if (pending.empty() && played) {
                auto it = std::find_if(timers.begin(), timers.end(),
                                       [&](auto& t) { return stringAt(t.second.selector) == "drawView"; });
                if (it != timers.end()) {
                    const auto& timer = it->second;
                    pending.push_back({virtualTime + timer.delay, timer.target, timer.selector, it->first});
                    if (!timer.repeat)
                        timers.erase(it);
                    ++timerFrames;
                }
            }
            if (pending.empty())
                break;
            const auto next = std::min_element(pending.begin(), pending.end(),
                                               [](auto& a, auto& b) { return a.due < b.due; });
            const auto call = *next;
            pending.erase(next);
            if (call.due > 120.0)
                return "deferred callback outside startup";
            virtualTime = call.due;
            const auto& type = instances.at(call.target);
            const auto sel = stringAt(call.sel);
            if (!classes.contains(type) || !classes.at(type).methods.contains(sel))
                return "unimplemented deferred selector " + sel;
            if (called.size() < 8 && (called.empty() || called.back() != sel))
                called.push_back(sel);
            auto why = run(classes.at(type).methods.at(sel).implementation, false, &call);
            if (!why.empty())
                return why;
        }
        return "startup event queue empty";
    }
};
} // namespace

std::string run(const mac::Image& image, std::span<const uint8_t> file, const Query& callback,
                const PlayIntro& play, const Submit& submit, const mac::DatReader& resources,
                const DrawUi& ui, const PlayAudio& audio, const std::filesystem::path& saves) {
    // Use exactly one guest. The entry must observe all initializer side effects.
    std::ostringstream r;
    try {
        Cpu init(image, file, callback, play, submit, resources, ui, audio, saves);
        size_t n = 0;
        std::string why;
        const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(12);
        for (auto fn : image.initFunctions) {
            if (std::chrono::steady_clock::now() >= limit) {
                why = "time limit";
                break;
            }
            why = init.run(fn, false);
            if (!why.empty())
                break;
            ++n;
        }
        r << "initializers returned: " << n << "/" << image.initFunctions.size();
        if (n == image.initFunctions.size()) {
            r << "\nentry reached: 0x" << std::hex << image.entry;
            why = init.run(image.entry, true);
            if (why.empty())
                why = init.dispatch();
        }
        if (why == "original menu presented" ||
            why == "original story presented" || why == "menu quit")
            r << " | milestone: " << why;
        else if (!why.empty())
            r << " | first stop: " << why;
        r << "\n" << init.counts();
    } catch (const std::exception& e) {
        r << " runtime error: " << e.what();
    }
    return r.str();
}
} // namespace guest
