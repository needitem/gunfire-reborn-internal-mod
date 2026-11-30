#include "pymem.h"
#include <cstring>
#include <Psapi.h>

namespace Py {
Types ty = {};

namespace {
constexpr int kTpName = 24;
constexpr int kTpBasicSize = 32;
constexpr int kTpFlags = 168;
constexpr int kTpDict = 264;
constexpr int kTpDictOffset = 288;
constexpr int kTpMro = 344;
constexpr int kTpSubclasses = 360;
constexpr uint32_t kHeapType = 0x200;
constexpr uint32_t kValidVersionTag = 1u << 19;
constexpr int kStrData = 48;
constexpr int kStrHash = 24;
constexpr int kKeysHeader = 40;
constexpr int kEntrySize = 24;
constexpr size_t kAllocChunk = 1 << 16;
constexpr DWORD kRegionListAgeMs = 3000;
constexpr DWORD kRecheckPlainMs = 60000;
constexpr int kHitChunk = 2048;
constexpr size_t kPageSize = 4096;
constexpr int kPageBatch = 512;
constexpr long long kMaxRefcount = 1LL << 30;
constexpr int kMaxNameHits = 256;
constexpr int kMaxSubclassDepth = 8;

struct Range {
    uint8_t* base;
    size_t size;
};

uint8_t* s_imageBase = nullptr;
size_t s_imageSize = 0;
bool s_ready = false;
// Every private read-write region seen so far, with whether it holds Python objects. A region is read
// in full only once; later refreshes just list the address space and classify what is new or resized.
struct KnownRegion {
    Range range;
    bool python;
};
std::vector<KnownRegion> s_known;
std::vector<Range> s_regions;
DWORD s_regionsAt = 0;
DWORD s_recheckAt = 0;
bool s_recheckPlain = false;
std::vector<void*> s_codeObjects;
uint8_t* s_allocAt = nullptr;
size_t s_allocLeft = 0;

struct CachedLong {
    long long value;
    void* object;
};
std::vector<CachedLong> s_longs;
struct CachedReal {
    double value;
    void* object;
};
std::vector<CachedReal> s_reals;

bool InImage(const void* p) {
    return (size_t)((const uint8_t*)p - s_imageBase) < s_imageSize;
}

// Guarded scanners. They stay free of C++ objects so SEH can be used.
struct HitBuffer {
    Hit* data;
    int count;
    int capacity;
};

// Returns the word index to resume from when the buffer filled up, or the word count when done.
size_t ScanWords(const Range& range, size_t start, void* const* needles, int count, uintptr_t low, uintptr_t high, HitBuffer& out) {
    size_t total = range.size / sizeof(uintptr_t);
    __try {
        auto words = (uintptr_t*)range.base;
        for (size_t i = start; i < total; i++) {
            uintptr_t w = words[i];
            if (w < low || w > high) continue;
            for (int n = 0; n < count; n++) {
                if (w != (uintptr_t)needles[n]) continue;
                if (out.count == out.capacity) return i;
                out.data[out.count++] = { (void**)&words[i], (void*)w };
                break;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return total;
}

bool HoldsPythonObjects(const Range& range, const uintptr_t* seeds, int count) {
    __try {
        auto words = (uintptr_t*)range.base;
        size_t total = range.size / sizeof(uintptr_t);
        auto low = (uintptr_t)s_imageBase;
        for (size_t i = 0; i < total; i++) {
            uintptr_t w = words[i];
            if (w - low >= s_imageSize) continue;
            for (int n = 0; n < count; n++) {
                if (w == seeds[n]) return true;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return false;
}

// Aligned occurrences of text followed by a NUL: the character data of a compact ASCII str object.
void ScanText(const Range& range, const char* text, size_t length, HitBuffer& out) {
    __try {
        if (range.size < length + 1) return;
        size_t last = range.size - length - 1;
        for (size_t at = 0; at <= last; at += sizeof(uintptr_t)) {
            const uint8_t* p = range.base + at;
            if (p[0] != (uint8_t)text[0] || memcmp(p, text, length + 1) != 0) continue;
            if (out.count < out.capacity) out.data[out.count++] = { (void**)p, nullptr };
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// Occurrences of "\0name\0" for any of the names, anywhere in a range of the module image: candidate
// tp_name strings. Hit.value carries the index of the name.
void ScanTypeNames(const Range& range, const char* const* names, const size_t* lengths, int count, HitBuffer& out) {
    bool first[256] = {};
    for (int n = 0; n < count; n++) first[(uint8_t)names[n][0]] = true;
    __try {
        if (range.size < 4) return;
        const uint8_t* end = range.base + range.size;
        for (const uint8_t* p = range.base + 1; p < end; p++) {
            if (!first[*p] || p[-1] != 0) continue;
            for (int n = 0; n < count; n++) {
                if (p + lengths[n] >= end || memcmp(p, names[n], lengths[n] + 1) != 0) continue;
                if (out.count < out.capacity) out.data[out.count++] = { (void**)p, (void*)(intptr_t)n };
                break;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void CommittedRanges(uint8_t* from, uint8_t* to, bool privateReadWriteOnly, std::vector<Range>& out) {
    MEMORY_BASIC_INFORMATION info;
    for (uint8_t* at = from; at < to;) {
        if (!VirtualQuery(at, &info, sizeof(info))) break;
        uint8_t* base = (uint8_t*)info.BaseAddress;
        uint8_t* next = base + info.RegionSize;
        bool readable = info.State == MEM_COMMIT && !(info.Protect & (PAGE_GUARD | PAGE_NOACCESS));
        bool wanted = privateReadWriteOnly
            ? readable && info.Type == MEM_PRIVATE && info.Protect == PAGE_READWRITE
            : readable;
        if (wanted) {
            uint8_t* start = base < from ? from : base;
            uint8_t* stop = next > to ? to : next;
            if (stop > start) out.push_back({ start, (size_t)(stop - start) });
        }
        if (next <= at) break;
        at = next;
    }
}

// The static type objects of the interpreter, found through their tp_name strings: one pass over the
// image for the names and one for the pointers to them.
void StaticTypes(const std::vector<Range>& image, const char* const* names, void** found, int count) {
    static Hit strings[kMaxNameHits];
    HitBuffer nameHits = { strings, 0, kMaxNameHits };
    size_t lengths[16] = {};
    for (int n = 0; n < count; n++) lengths[n] = strlen(names[n]);
    for (const Range& range : image) ScanTypeNames(range, names, lengths, count, nameHits);
    if (!nameHits.count) return;

    void* needles[kMaxNameHits];
    uintptr_t low = ~(uintptr_t)0, high = 0;
    for (int i = 0; i < nameHits.count; i++) {
        needles[i] = strings[i].at;
        auto value = (uintptr_t)strings[i].at;
        if (value < low) low = value;
        if (value > high) high = value;
    }
    Hit chunk[kHitChunk];
    for (const Range& range : image) {
        for (size_t at = 0, total = range.size / sizeof(uintptr_t); at < total;) {
            HitBuffer hits = { chunk, 0, kHitChunk };
            at = ScanWords(range, at, needles, nameHits.count, low, high, hits);
            for (int i = 0; i < hits.count; i++) {
                int which = -1;
                for (int n = 0; n < nameHits.count && which < 0; n++) {
                    if (strings[n].at == chunk[i].value) which = (int)(intptr_t)strings[n].value;
                }
                if (which < 0 || found[which]) continue;
                void* candidate = (char*)chunk[i].at - kTpName;
                if (Get<long long>(candidate) <= 0) continue;
                void* meta = TypeOf(candidate);
                if (!meta || !InImage(meta) || TypeOf(meta) != meta) continue;
                auto basicSize = Get<long long>((char*)candidate + kTpBasicSize);
                if (basicSize > 0 && basicSize <= 4096) found[which] = candidate;
            }
        }
    }
}

// Classifies a region by reading only the pages that are already in the working set. A committed page
// that was never touched holds nothing, and reading it would make it resident for good.
bool ResidentPagesHoldPython(const Range& range, const uintptr_t* seeds, int count) {
    static PSAPI_WORKING_SET_EX_INFORMATION pages[kPageBatch];
    HANDLE process = GetCurrentProcess();
    for (size_t at = 0; at < range.size;) {
        int batch = 0;
        for (; batch < kPageBatch && at + batch * kPageSize < range.size; batch++) {
            pages[batch].VirtualAddress = range.base + at + batch * kPageSize;
        }
        if (!K32QueryWorkingSetEx(process, pages, (DWORD)(batch * sizeof(pages[0])))) {
            return HoldsPythonObjects(range, seeds, count);
        }
        for (int i = 0; i < batch;) {
            if (!pages[i].VirtualAttributes.Valid) {
                i++;
                continue;
            }
            int run = i;
            while (run < batch && pages[run].VirtualAttributes.Valid) run++;
            size_t offset = at + i * kPageSize;
            size_t size = (run - i) * kPageSize;
            if (offset + size > range.size) size = range.size - offset;
            if (HoldsPythonObjects({ range.base + offset, size }, seeds, count)) return true;
            i = run;
        }
        at += batch * kPageSize;
    }
    return false;
}

void RefreshRegions() {
    DWORD now = GetTickCount();
    if (!s_known.empty() && now - s_regionsAt < kRegionListAgeMs) return;
    std::vector<Range> all;
    SYSTEM_INFO system;
    GetSystemInfo(&system);
    CommittedRanges((uint8_t*)system.lpMinimumApplicationAddress, (uint8_t*)system.lpMaximumApplicationAddress, true, all);
    const uintptr_t seeds[] = {
        (uintptr_t)ty.type, (uintptr_t)ty.str, (uintptr_t)ty.integer, (uintptr_t)ty.dict,
        (uintptr_t)ty.tuple, (uintptr_t)ty.list, (uintptr_t)ty.code, (uintptr_t)ty.real,
    };
    // Both lists are in address order, so the old verdicts are matched in one merge walk.
    std::vector<KnownRegion> next;
    next.reserve(all.size());
    s_regions.clear();
    size_t old = 0;
    for (const Range& range : all) {
        while (old < s_known.size() && s_known[old].range.base < range.base) old++;
        bool same = old < s_known.size() && s_known[old].range.base == range.base && s_known[old].range.size == range.size;
        bool python = same && (s_known[old].python || !s_recheckPlain)
            ? s_known[old].python
            : ResidentPagesHoldPython(range, seeds, _countof(seeds));
        next.push_back({ range, python });
        if (python) s_regions.push_back(range);
    }
    s_known.swap(next);
    s_recheckPlain = false;
    s_regionsAt = GetTickCount();
}

int IndexWidth(long long size) {
    return size <= 0xff ? 1 : size <= 0xffff ? 2 : size <= 0xffffffffLL ? 4 : 8;
}

void Subclasses(void* type, std::vector<void*>& out, int depth) {
    out.push_back(type);
    if (depth >= kMaxSubclassDepth) return;
    void* subclasses = Ptr((char*)type + kTpSubclasses);
    std::vector<Entry> entries;
    if (!subclasses || !Entries(subclasses, entries)) return;
    for (const Entry& entry : entries) {
        void* target = Ptr((char*)entry.value + 16);
        if (!target) continue;
        bool seen = false;
        for (void* known : out) seen = seen || known == target;
        if (!seen && (Get<uint32_t>((char*)target + kTpFlags) & kHeapType)) Subclasses(target, out, depth + 1);
    }
}
}

bool Copy(const void* from, void* to, size_t size) {
    if ((uintptr_t)from < 0x10000) return false;
    __try {
        memcpy(to, from, size);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool Write(void* to, const void* from, size_t size) {
    if ((uintptr_t)to < 0x10000) return false;
    __try {
        memcpy(to, from, size);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool Init() {
    if (s_ready) return true;
    HMODULE module = GetModuleHandleA("m1logic4.dll");
    if (!module) return false;
    auto base = (uint8_t*)module;
    auto nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    s_imageBase = base;
    s_imageSize = nt->OptionalHeader.SizeOfImage;

    std::vector<Range> image;
    CommittedRanges(base, base + s_imageSize, false, image);
    static const char* const kNames[] = { "type", "str", "int", "float", "dict", "tuple", "list", "code" };
    void* types[_countof(kNames)] = {};
    StaticTypes(image, kNames, types, _countof(kNames));
    for (void* type : types) {
        if (!type) return false;
    }
    Types found = { types[0], types[1], types[2], types[3], types[4], types[5], types[6], types[7] };
    ty = found;
    s_ready = true;
    return true;
}

bool IsOurs(const void* object) {
    return object && Get<long long>(object) >= kImmortal;
}

bool Str(const void* object, char* out, int capacity) {
    if (!object || TypeOf(object) != ty.str) return false;
    auto length = Get<long long>((const char*)object + 16, -1);
    auto state = Get<uint8_t>((const char*)object + 32);
    bool compactAscii = (state >> 5 & 1) && (state >> 6 & 1);
    if (length < 0 || length >= capacity || !compactAscii) return false;
    if (!Copy((const char*)object + kStrData, out, (size_t)length)) return false;
    out[length] = 0;
    return true;
}

bool StrIs(const void* object, const char* text) {
    char buffer[128];
    size_t length = strlen(text);
    if (!object || length >= sizeof(buffer) || TypeOf(object) != ty.str) return false;
    if (Get<long long>((const char*)object + 16, -1) != (long long)length) return false;
    return Copy((const char*)object + kStrData, buffer, length) && !memcmp(buffer, text, length);
}

bool Int(const void* object, long long& out) {
    if (!object || TypeOf(object) != ty.integer) return false;
    auto size = Get<long long>((const char*)object + 16, 99);
    long long count = size < 0 ? -size : size;
    if (count > 2) return false;
    uint32_t digits[2] = {};
    if (count && !Copy((const char*)object + 24, digits, (size_t)count * 4)) return false;
    long long value = (long long)digits[0] | (long long)digits[1] << 30;
    out = size < 0 ? -value : value;
    return true;
}

bool Real(const void* object, double& out) {
    if (!object || TypeOf(object) != ty.real) return false;
    return Copy((const char*)object + 16, &out, sizeof(out));
}

bool TypeName(const void* type, char* out, int capacity) {
    const char* name = (const char*)Ptr((const char*)type + kTpName);
    if (!name) return false;
    for (int i = 0; i < capacity; i++) {
        if (!Copy(name + i, out + i, 1)) return false;
        if (!out[i]) return true;
    }
    out[capacity - 1] = 0;
    return true;
}

bool Entries(const void* dict, std::vector<Entry>& out, int capacity) {
    out.clear();
    if (!dict || TypeOf(dict) != ty.dict) return false;
    auto keys = (char*)Ptr((const char*)dict + 32);
    auto values = (void**)Ptr((const char*)dict + 40);
    if (!keys) return false;
    auto size = Get<long long>(keys + 8);
    auto used = Get<long long>(keys + 32, -1);
    if (size <= 0 || size > (1 << 20) || used < 0 || used > size || used > capacity) return false;
    if (!used) return true;

    char* first = keys + kKeysHeader + size * IndexWidth(size);
    std::vector<uintptr_t> raw((size_t)used * 3);
    if (!Copy(first, raw.data(), (size_t)used * kEntrySize)) return false;
    for (long long i = 0; i < used; i++) {
        void* key = (void*)raw[i * 3 + 1];
        void** slot = values ? values + i : (void**)(first + i * kEntrySize + 16);
        void* value = values ? Ptr(slot) : (void*)raw[i * 3 + 2];
        if (key && value) out.push_back({ key, value, slot });
    }
    return true;
}

void** Find(const void* dict, const char* key) {
    static thread_local std::vector<Entry> entries;
    if (!Entries(dict, entries)) return nullptr;
    for (const Entry& entry : entries) {
        if (StrIs(entry.key, key)) return entry.slot;
    }
    return nullptr;
}

void** FindInt(const void* dict, long long key) {
    static thread_local std::vector<Entry> entries;
    if (!Entries(dict, entries)) return nullptr;
    for (const Entry& entry : entries) {
        long long value;
        if (Int(entry.key, value) && value == key) return entry.slot;
    }
    return nullptr;
}

void* InstanceDict(const void* object) {
    void* type = TypeOf(object);
    if (!type) return nullptr;
    auto offset = Get<long long>((char*)type + kTpDictOffset);
    void* dict = Ptr((const char*)object + (offset > 0 ? offset : 16));
    return TypeOf(dict) == ty.dict ? dict : nullptr;
}

void** Attr(const void* object, const char* name) {
    void* dict = InstanceDict(object);
    return dict ? Find(dict, name) : nullptr;
}

void* ClassDict(const void* type) {
    return Ptr((const char*)type + kTpDict);
}

void** ClassAttr(void* type, const char* name, void** owner) {
    void** classes = nullptr;
    int count = Items(Ptr((char*)type + kTpMro), &classes);
    for (int i = 0; i < (count > 0 ? count : 1); i++) {
        void* cls = count > 0 ? Ptr(classes + i) : type;
        void** slot = Find(ClassDict(cls), name);
        if (!slot) continue;
        if (owner) *owner = cls;
        return slot;
    }
    return nullptr;
}

int Items(const void* object, void*** items) {
    void* type = TypeOf(object);
    if (type != ty.tuple && type != ty.list) return -1;
    auto count = Get<long long>((const char*)object + 16, -1);
    if (count < 0 || count > 65536) return -1;
    *items = type == ty.tuple ? (void**)((char*)object + 24) : (void**)Ptr((const char*)object + 24);
    return *items ? (int)count : -1;
}

void* Alloc(size_t size) {
    size = (size + 15) & ~(size_t)15;
    if (size > s_allocLeft) {
        size_t chunk = size > kAllocChunk ? size : kAllocChunk;
        s_allocAt = (uint8_t*)VirtualAlloc(nullptr, chunk, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        s_allocLeft = s_allocAt ? chunk : 0;
        if (!s_allocAt) return nullptr;
    }
    void* block = s_allocAt;
    s_allocAt += size;
    s_allocLeft -= size;
    return block;
}

void* Long(long long value) {
    for (const CachedLong& cached : s_longs) {
        if (cached.value == value) return cached.object;
    }
    unsigned long long magnitude = value < 0 ? 0ULL - (unsigned long long)value : (unsigned long long)value;
    uint32_t digits[3] = {};
    int count = 0;
    for (; magnitude; magnitude >>= 30) digits[count++] = (uint32_t)(magnitude & 0x3fffffff);
    auto object = (long long*)Alloc(24 + 12);
    if (!object) return nullptr;
    object[0] = kImmortal;
    object[1] = (long long)ty.integer;
    object[2] = value < 0 ? -count : count;
    memcpy(object + 3, digits, sizeof(digits));
    s_longs.push_back({ value, object });
    return object;
}

void* Real(double value) {
    for (const CachedReal& cached : s_reals) {
        if (cached.value == value) return cached.object;
    }
    auto object = (long long*)Alloc(24);
    if (!object) return nullptr;
    object[0] = kImmortal;
    object[1] = (long long)ty.real;
    memcpy(object + 2, &value, sizeof(value));
    s_reals.push_back({ value, object });
    return object;
}

// The table is sized so that no two keys share an initial slot: neither insertion nor lookup ever
// probes, so the result does not depend on the probe sequence of this interpreter build. The GC
// header marks the dict untracked; int keys and values are not containers.
void* Dict(const DictItem* items, int count, void* lookup) {
    long long size = 8;
    while (size * 2 / 3 < count) size *= 2;
    for (;; size *= 2) {
        if (size > 65536) return nullptr;
        std::vector<char> taken((size_t)size, 0);
        bool collision = false;
        for (int i = 0; i < count && !collision; i++) {
            if (items[i].key < 0) return nullptr;
            char& slot = taken[(size_t)(items[i].key & (size - 1))];
            collision = slot != 0;
            slot = 1;
        }
        if (!collision) break;
    }

    int width = size <= 255 ? 1 : size <= 65535 ? 2 : 4;
    size_t keysSize = kKeysHeader + (size_t)size * width + (size_t)count * kEntrySize;
    auto block = (uint8_t*)Alloc(24 + 48 + keysSize);
    if (!block) return nullptr;
    auto gc = (long long*)block;
    auto dict = (long long*)(block + 24);
    auto keys = (long long*)(block + 24 + 48);
    uint8_t* indices = (uint8_t*)keys + kKeysHeader;
    auto entries = (long long*)(indices + size * width);

    keys[0] = kImmortal;
    keys[1] = size;
    keys[2] = (long long)lookup;
    keys[3] = size * 2 / 3 - count;
    keys[4] = count;
    memset(indices, 0xff, (size_t)size * width);
    for (int i = 0; i < count; i++) {
        size_t slot = (size_t)(items[i].key & (size - 1));
        if (width == 1) indices[slot] = (uint8_t)i;
        else if (width == 2) ((int16_t*)indices)[slot] = (int16_t)i;
        else ((int32_t*)indices)[slot] = i;
        entries[i * 3] = items[i].key;
        entries[i * 3 + 1] = (long long)items[i].keyObject;
        entries[i * 3 + 2] = (long long)items[i].valueObject;
    }
    gc[0] = 0;
    gc[1] = 0;
    gc[2] = -4;
    dict[0] = kImmortal;
    dict[1] = (long long)ty.dict;
    dict[2] = count;
    dict[3] = 1;
    dict[4] = (long long)keys;
    dict[5] = 0;
    return dict;
}

void* LookupOf(const void* intKeyedDict) {
    void* keys = Ptr((const char*)intKeyedDict + 32);
    return keys ? Ptr((char*)keys + 16) : nullptr;
}

void InvalidateType(void* type) {
    std::vector<void*> classes;
    Subclasses(type, classes, 0);
    for (void* cls : classes) {
        auto flags = Get<uint32_t>((char*)cls + kTpFlags);
        if (!(flags & kValidVersionTag)) continue;
        flags &= ~kValidVersionTag;
        Write((char*)cls + kTpFlags, &flags, sizeof(flags));
    }
}

void ForgetRegions() {
    DWORD now = GetTickCount();
    if (s_recheckAt && now - s_recheckAt < kRecheckPlainMs) return;
    s_recheckAt = now ? now : 1;
    s_recheckPlain = true;
    s_regionsAt = now - kRegionListAgeMs;
}

void FindWords(void* const* needles, int count, std::vector<Hit>& out) {
    out.clear();
    if (!s_ready || count <= 0) return;
    RefreshRegions();
    uintptr_t low = ~(uintptr_t)0, high = 0;
    for (int i = 0; i < count; i++) {
        auto value = (uintptr_t)needles[i];
        if (value < low) low = value;
        if (value > high) high = value;
    }
    Hit chunk[kHitChunk];
    for (const Range& range : s_regions) {
        for (size_t at = 0, total = range.size / sizeof(uintptr_t); at < total;) {
            HitBuffer hits = { chunk, 0, kHitChunk };
            at = ScanWords(range, at, needles, count, low, high, hits);
            out.insert(out.end(), chunk, chunk + hits.count);
        }
    }
}

void FindStrings(const char* text, std::vector<void*>& out) {
    out.clear();
    if (!s_ready) return;
    RefreshRegions();
    static Hit buffer[4096];
    HitBuffer hits = { buffer, 0, _countof(buffer) };
    size_t length = strlen(text);
    for (const Range& range : s_regions) ScanText(range, text, length, hits);
    for (int i = 0; i < hits.count; i++) {
        void* object = (char*)buffer[i].at - kStrData;
        if (TypeOf(object) == ty.str && Get<long long>((char*)object + 16) == (long long)length) out.push_back(object);
    }
}

void FindClasses(const char* name, std::vector<void*>& out) {
    out.clear();
    std::vector<void*> strings;
    FindStrings(name, strings);
    if (strings.empty()) return;
    std::vector<void*> needles;
    for (void* object : strings) needles.push_back((char*)object + kStrData);
    std::vector<Hit> hits;
    FindWords(needles.data(), (int)needles.size(), hits);
    for (const Hit& hit : hits) {
        void* type = (char*)hit.at - kTpName;
        auto refcount = Get<long long>(type);
        auto basicSize = Get<long long>((char*)type + kTpBasicSize);
        if (refcount <= 0 || refcount >= kMaxRefcount || basicSize < 16 || basicSize > 4096) continue;
        if (!(Get<uint32_t>((char*)type + kTpFlags) & kHeapType)) continue;
        out.push_back(type);
    }
}

void Instances(void* const* types, int count, std::vector<void*>& out) {
    out.clear();
    std::vector<Hit> hits;
    FindWords(types, count, hits);
    for (const Hit& hit : hits) {
        void* object = hit.at - 1;
        auto refcount = Get<long long>(object);
        if (refcount > 0 && refcount < kMaxRefcount) out.push_back(object);
    }
}

void NamedSlots(const char* name, std::vector<void**>& out) {
    out.clear();
    std::vector<void*> strings;
    FindStrings(name, strings);
    if (strings.empty()) return;
    std::vector<Hit> hits;
    FindWords(strings.data(), (int)strings.size(), hits);
    for (const Hit& hit : hits) {
        // A dict entry is {hash, key, value}: the word before the key holds the string's hash.
        auto hash = Get<long long>((char*)hit.value + kStrHash, -1);
        if (hash == -1 || Get<long long>(hit.at - 1) != hash) continue;
        out.push_back(hit.at + 1);
    }
}

// The logic imports modules as a run starts, so a list taken in the lobby misses most of the code
// that matters; a list older than this is taken again.
constexpr DWORD kCodeListMaxAgeMs = 15000;
DWORD s_codeObjectsAt = 0;

const std::vector<void*>& CodeObjects() {
    DWORD now = GetTickCount();
    if (s_codeObjects.size() > 1000 && now - s_codeObjectsAt < kCodeListMaxAgeMs) return s_codeObjects;
    Instances(&ty.code, 1, s_codeObjects);
    s_codeObjectsAt = now;
    return s_codeObjects;
}

void ReleaseCodeObjects() {
    std::vector<void*>().swap(s_codeObjects);
}

bool CodeIs(const void* code, const char* name, const char* fileContains, int firstLine) {
    if (TypeOf(code) != ty.code) return false;
    if (!StrIs(Ptr((const char*)code + Co::kName), name)) return false;
    if (firstLine && Get<int>((const char*)code + Co::kFirstLine) != firstLine) return false;
    char file[260];
    return Str(Ptr((const char*)code + Co::kFileName), file, sizeof(file)) && strstr(file, fileContains);
}

bool Co::IsWide(uint8_t opcode) {
    static const uint8_t kWide[] = { 195, 217, 197, 140, 236, 110, 208, 240, 118, 151, 185, 220 };
    for (uint8_t wide : kWide) {
        if (wide == opcode) return true;
    }
    return false;
}
}
