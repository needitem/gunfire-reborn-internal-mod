#include "pycall.h"
#include "pymem.h"
#include "../core/log.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

namespace PyCall {
namespace {
// _PyThreadState_Swap: mov rax, [current]; mov [current], rcx; ret
const uint8_t kSwapSite[] = { 0x48, 0x8B, 0x05, 0, 0, 0, 0, 0x48, 0x89, 0x0D, 0, 0, 0, 0, 0xC3 };
const uint8_t kSwapMask[] = { 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0, 1 };
constexpr int kTstateInterp = 0x10;
constexpr int kTstateException = 0x50;
constexpr int kInterpThreads = 0x08;
constexpr int kInterpEvalFrame = 0x68;
constexpr int kFrameBack = 0x18;
constexpr int kFrameCode = 0x20;
constexpr int kTypeDealloc = 0x30;
constexpr int kTypeCall = 0x80;
constexpr int kStrLength = 0x10;
constexpr int kStrData = 0x30;
constexpr int kExceptionArgs = 0x18;
constexpr int kGcHead = 32;
constexpr DWORD kCallTimeoutMs = 3000;
constexpr DWORD kUnloadWaitMs = 3000;
constexpr size_t kMaxQueued = 256;
constexpr int kFunctionCode = 0x10;

using EvalFrame = void* (*)(void* frame, int throwflag);
using TypeCall = void* (*)(void* callable, void* args, void* kwargs);
using Dealloc = void (*)(void* object);

struct Queued {
    Call call;
    DWORD postedAt;
};

uint8_t* s_image = nullptr;
size_t s_imageSize = 0;
void** s_currentThread = nullptr;
void** s_evalSlot = nullptr;
EvalFrame s_original = nullptr;
// A tuple the interpreter never frees, refilled for each call: the callee copies the items into its
// frame and does not keep the tuple.
void** s_tuple = nullptr;
bool s_scanned = false;

std::mutex s_lock;
std::vector<Queued> s_queue;
std::atomic<int> s_pending{ 0 };
char s_lastText[160] = "";
unsigned s_finished = 0;

// Touched by the logic thread only, apart from Remove reading s_depth.
std::atomic<int> s_depth{ 0 };
bool s_inCall = false;

bool InImage(const void* address) {
    return (uint8_t*)address >= s_image && (uint8_t*)address < s_image + s_imageSize;
}

int ScanSection(const uint8_t* from, size_t size, const uint8_t** hit) {
    int matches = 0;
    __try {
        for (size_t i = 0; i + sizeof(kSwapSite) <= size; i++) {
            if (from[i] != kSwapSite[0]) continue;
            size_t k = 1;
            while (k < sizeof(kSwapSite) && (!kSwapMask[k] || from[i + k] == kSwapSite[k])) k++;
            if (k < sizeof(kSwapSite)) continue;
            // Both instructions must address the same global.
            const uint8_t* load = from + i + 7 + *(const int32_t*)(from + i + 3);
            const uint8_t* store = from + i + 14 + *(const int32_t*)(from + i + 10);
            if (load != store) continue;
            *hit = from + i;
            matches++;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return matches;
}

bool FindCurrentThread(char* status, int capacity) {
    HMODULE module = GetModuleHandleA("m1logic4.dll");
    if (!module) return false;
    s_image = (uint8_t*)module;
    auto nt = (IMAGE_NT_HEADERS*)(s_image + ((IMAGE_DOS_HEADER*)s_image)->e_lfanew);
    s_imageSize = nt->OptionalHeader.SizeOfImage;
    auto section = IMAGE_FIRST_SECTION(nt);
    const uint8_t* hit = nullptr;
    int matches = 0;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        // The interpreter is in .text; the other executable sections belong to the image's protector.
        if (memcmp(section[i].Name, ".text\0\0\0", 8)) continue;
        matches += ScanSection(s_image + section[i].VirtualAddress, section[i].Misc.VirtualSize, &hit);
    }
    if (matches != 1) {
        _snprintf_s(status, capacity, _TRUNCATE, "not found: swap site matched %d times", matches);
        return false;
    }
    s_currentThread = (void**)(hit + 7 + *(const int32_t*)(hit + 3));
    return true;
}

void Decref(void* object) {
    if (!object) return;
    auto& count = *(long long*)object;
    if (count >= Py::kImmortal / 2) return;
    if (--count != 0) return;
    auto dealloc = *(Dealloc*)((char*)*(void**)((char*)object + 8) + kTypeDealloc);
    dealloc(object);
}

// Takes the pending exception off the thread state and words it.
void TakeException(char* text, int capacity) {
    void** slots = (void**)((char*)*s_currentThread + kTstateException);
    void* type = slots[0];
    void* value = slots[1];
    void* traceback = slots[2];
    slots[0] = slots[1] = slots[2] = nullptr;
    char name[48] = "error";
    char message[96] = "";
    if (type) Py::TypeName(type, name, sizeof(name));
    if (value && !Py::Str(value, message, sizeof(message)) && Py::TypeOf(value) != Py::ty.tuple) {
        void** items = nullptr;
        void* args = Py::Ptr((char*)value + kExceptionArgs);
        if (Py::Items(args, &items) > 0) Py::Str(Py::Ptr(items), message, sizeof(message));
    }
    _snprintf_s(text, capacity, _TRUNCATE, "raised %s%s%s", name, message[0] ? ": " : "", message);
    Decref(type);
    Decref(value);
    Decref(traceback);
}

void Describe(void* result, char* text, int capacity) {
    char name[48] = "?";
    long long number;
    Py::TypeName(Py::TypeOf(result), name, sizeof(name));
    if (Py::Int(result, number)) _snprintf_s(text, capacity, _TRUNCATE, "returned %s %lld", name, number);
    else _snprintf_s(text, capacity, _TRUNCATE, "returned %s", name);
}

void Execute(const Call& call) {
    char outcome[128];
    void* type = Py::TypeOf(call.callable);
    void* entry = type ? Py::Ptr((char*)type + kTypeCall) : nullptr;
    bool argsOk = call.count >= 0 && call.count <= kMaxArgs;
    for (int i = 0; argsOk && i < call.count; i++) argsOk = call.args[i] != nullptr;
    if (!entry || !InImage(entry) || !argsOk) {
        strcpy_s(outcome, "dropped: not callable");
    } else if (call.selfType && (call.count < 1 || Py::TypeOf(call.args[0]) != call.selfType)) {
        strcpy_s(outcome, "dropped: target is gone");
    } else {
        s_tuple[2] = (void*)(intptr_t)call.count;
        for (int i = 0; i < call.count; i++) s_tuple[3 + i] = call.args[i];
        s_inCall = true;
        void* result = ((TypeCall)entry)(call.callable, s_tuple, nullptr);
        s_inCall = false;
        if (result) {
            Describe(result, outcome, sizeof(outcome));
            Decref(result);
        } else {
            TakeException(outcome, sizeof(outcome));
        }
    }
    ModLog("[PyCall] %s: %s\n", call.label, outcome);
    std::lock_guard<std::mutex> guard(s_lock);
    _snprintf_s(s_lastText, sizeof(s_lastText), _TRUNCATE, "%s: %s", call.label, outcome);
    s_finished++;
}

// A frame without a caller frame is the host entering the logic (a timer, a packet, a frame step):
// nothing of the logic is on the stack above it, so no operation is half done.
bool IsEntry(void* frame) {
    return *(void**)((char*)frame + kFrameBack) == nullptr;
}

void RunQueued() {
    std::vector<Queued> taken;
    {
        std::lock_guard<std::mutex> guard(s_lock);
        taken.swap(s_queue);
        s_pending.store(0, std::memory_order_release);
    }
    for (const Queued& queued : taken) Execute(queued.call);
}

void* Detour(void* frame, int throwflag) {
    s_depth.store(s_depth.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    if (s_pending.load(std::memory_order_relaxed) > 0 && !s_inCall && !throwflag && IsEntry(frame)) RunQueued();
    void* result = s_original(frame, throwflag);
    s_depth.store(s_depth.load(std::memory_order_relaxed) - 1, std::memory_order_relaxed);
    return result;
}
}

bool Installed() {
    return s_evalSlot != nullptr;
}

bool Install(char* status, int capacity) {
    if (s_evalSlot) return true;
    if (!Py::Init()) return false;
    if (!s_scanned) {
        s_scanned = true;
        if (!FindCurrentThread(status, capacity)) s_currentThread = nullptr;
    }
    if (!s_currentThread) return false;
    void* thread = Py::Ptr(s_currentThread);
    void* interp = thread ? Py::Ptr((char*)thread + kTstateInterp) : nullptr;
    if (!interp || Py::Ptr((char*)interp + kInterpThreads) != thread) {
        _snprintf_s(status, capacity, _TRUNCATE, "waiting for the interpreter");
        return false;
    }
    void** slot = (void**)((char*)interp + kInterpEvalFrame);
    void* original = Py::Ptr(slot);
    if (!InImage(original)) {
        _snprintf_s(status, capacity, _TRUNCATE, "not found: frame evaluator is not the game's");
        return false;
    }
    if (!s_tuple) {
        auto block = (char*)Py::Alloc(kGcHead + (3 + kMaxArgs) * sizeof(void*));
        if (!block) return false;
        memset(block, 0, kGcHead + (3 + kMaxArgs) * sizeof(void*));
        s_tuple = (void**)(block + kGcHead);
        s_tuple[0] = (void*)(intptr_t)Py::kImmortal;
        s_tuple[1] = Py::ty.tuple;
    }
    s_original = (EvalFrame)original;
    if (InterlockedCompareExchangePointer(slot, (void*)&Detour, original) != original) return false;
    s_evalSlot = slot;
    _snprintf_s(status, capacity, _TRUNCATE, "ready");
    return true;
}

void Remove() {
    if (!s_evalSlot) return;
    InterlockedCompareExchangePointer(s_evalSlot, (void*)s_original, (void*)&Detour);
    s_evalSlot = nullptr;
    {
        std::lock_guard<std::mutex> guard(s_lock);
        s_queue.clear();
        s_pending.store(0, std::memory_order_release);
    }
    // Frames entered through the detour return into it: wait until the logic thread is between steps.
    DWORD started = GetTickCount();
    while (s_depth.load(std::memory_order_relaxed) != 0 && GetTickCount() - started < kUnloadWaitMs) Sleep(5);
    Sleep(50);
}

void* Method(void* object, const char* name) {
    void* type = Py::TypeOf(object);
    void** slot = type ? Py::ClassAttr(type, name) : nullptr;
    void* function = slot ? Py::Ptr(slot) : nullptr;
    char kind[16];
    if (!function || !Py::TypeName(Py::TypeOf(function), kind, sizeof(kind)) || strcmp(kind, "function")) return nullptr;
    return function;
}

void* Function(const char* name, const char* fileContains) {
    for (void* code : Py::CodeObjects()) {
        if (!Py::CodeIs(code, name, fileContains, 0)) continue;
        std::vector<Py::Hit> hits;
        Py::FindWords(&code, 1, hits);
        for (const Py::Hit& hit : hits) {
            void* function = (char*)hit.at - kFunctionCode;
            char kind[16];
            if (Py::TypeName(Py::TypeOf(function), kind, sizeof(kind)) && !strcmp(kind, "function")) return function;
        }
    }
    return nullptr;
}

bool Post(const Call& call) {
    if (!s_evalSlot) return false;
    std::lock_guard<std::mutex> guard(s_lock);
    if (s_queue.size() >= kMaxQueued) return false;
    s_queue.push_back({ call, GetTickCount() });
    s_pending.store((int)s_queue.size(), std::memory_order_release);
    return true;
}

int Expire() {
    if (s_pending.load(std::memory_order_relaxed) == 0) return 0;
    std::lock_guard<std::mutex> guard(s_lock);
    DWORD now = GetTickCount();
    int dropped = 0;
    for (size_t i = 0; i < s_queue.size();) {
        if (now - s_queue[i].postedAt < kCallTimeoutMs) {
            i++;
            continue;
        }
        _snprintf_s(s_lastText, sizeof(s_lastText), _TRUNCATE, "%s: the logic is not running here (guest or lobby)", s_queue[i].call.label);
        s_queue.erase(s_queue.begin() + i);
        dropped++;
    }
    s_pending.store((int)s_queue.size(), std::memory_order_release);
    return dropped;
}

unsigned Results(char* text, int capacity) {
    std::lock_guard<std::mutex> guard(s_lock);
    strncpy_s(text, capacity, s_lastText, _TRUNCATE);
    return s_finished;
}
}
