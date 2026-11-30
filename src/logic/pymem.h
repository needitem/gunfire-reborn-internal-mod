#pragma once
#include <Windows.h>
#include <cstdint>
#include <vector>

// Reads, fabricates and locates objects of the CPython 3.6 interpreter embedded in m1logic4.dll.
// Nothing here calls into the interpreter: objects are found by sweeping its heap and changed by
// repointing one value slot at a time. Every read is guarded, because the interpreter keeps running
// while a sweep is in progress. Fabricated objects live in pages that are never freed and carry a
// refcount the interpreter can never bring to zero.
//
// Only the logic worker thread may call the functions that allocate or cache (Long, Real, Dict,
// CodeObjects, the Find* sweeps).
namespace Py {
constexpr long long kImmortal = 1LL << 40;

struct Types {
    void* type;
    void* str;
    void* integer;
    void* real;
    void* dict;
    void* tuple;
    void* list;
    void* code;
};
extern Types ty;

// False until m1logic4.dll is loaded and its builtin types are found. Cheap once it succeeded.
bool Init();

bool Copy(const void* from, void* to, size_t size);
bool Write(void* to, const void* from, size_t size);
template <class T>
T Get(const void* at, T fallback = T{}) {
    T value;
    return Copy(at, &value, sizeof(value)) ? value : fallback;
}
inline void* Ptr(const void* at) { return Get<void*>(at); }
inline void* TypeOf(const void* object) { return object ? Ptr((const char*)object + 8) : nullptr; }
inline bool Put(void** slot, void* value) { return Write(slot, &value, sizeof(value)); }

// True for an object this module fabricated.
bool IsOurs(const void* object);
bool Str(const void* object, char* out, int capacity);
bool StrIs(const void* object, const char* text);
bool Int(const void* object, long long& out);
bool Real(const void* object, double& out);
bool TypeName(const void* type, char* out, int capacity);

struct Entry {
    void* key;
    void* value;
    void** slot;
};
// Live entries of a dict, combined or split table. False when the object does not read as a dict.
bool Entries(const void* dict, std::vector<Entry>& out, int capacity = 4096);
void** Find(const void* dict, const char* key);
void** FindInt(const void* dict, long long key);
// Instance attributes.
void* InstanceDict(const void* object);
void** Attr(const void* object, const char* name);
inline void* AttrValue(const void* object, const char* name) {
    void** slot = Attr(object, name);
    return slot ? Ptr(slot) : nullptr;
}
// The dict of a class itself, without its bases.
void* ClassDict(const void* type);
// A class attribute found along the MRO; owner receives the class whose dict holds it.
void** ClassAttr(void* type, const char* name, void** owner = nullptr);
// Items of a tuple or list; returns the count, or -1 when the object is neither.
int Items(const void* object, void*** items);

void* Alloc(size_t size);
void* Long(long long value);
void* Real(double value);
struct DictItem {
    long long key;
    void* keyObject;
    void* valueObject;
};
// A new int-keyed dict. lookup is the dk_lookup of a dict the game built with int keys.
void* Dict(const DictItem* items, int count, void* lookup);
void* LookupOf(const void* intKeyedDict);
// What PyType_Modified does: drop the cached attribute lookups of a class and its subclasses.
void InvalidateType(void* type);

// Heap sweeps. Each is one pass over the interpreter's memory. The list of regions that hold Python
// objects is rebuilt once a minute; ForgetRegions makes the next sweep rebuild it, for when an object
// that must exist was not found.
struct Hit {
    void** at;
    void* value;
};
void ForgetRegions();
void FindWords(void* const* needles, int count, std::vector<Hit>& out);
void FindStrings(const char* text, std::vector<void*>& out);
void FindClasses(const char* name, std::vector<void*>& out);
void Instances(void* const* types, int count, std::vector<void*>& out);
// Value slots of every dict entry keyed by this name: module globals and config tables alike.
void NamedSlots(const char* name, std::vector<void**>& out);
// Every code object of the process. Cached, since code objects are never freed; ReleaseCodeObjects
// drops the cache once nobody needs to search it any more.
const std::vector<void*>& CodeObjects();
void ReleaseCodeObjects();
bool CodeIs(const void* code, const char* name, const char* fileContains, int firstLine);

// The custom bytecode layout of this game: all opcodes, 0x6A, then one argument per opcode (two bytes
// for a wide opcode).
// Code object layout and the game's opcode numbers. The game ships a CPython with shuffled opcode
// numbers and a rearranged co_code: N opcodes, kSeparator, then one argument byte per opcode (two
// for the opcodes IsWide lists: the jumps and EXTENDED_ARG). After a game update, tools/logicdump/
// opmap.py rebuilds the number table from a dump (opmap.json); if these differ there, change them
// here and in the features that match bytecode (logicmods.cpp: monster curve, arsenal, merchant).
// The struct offsets are plain CPython 3.6 and change only with the interpreter version; the type
// objects are found by name at start-up (pymem.cpp, StaticTypes), not by address.
namespace Co {
constexpr int kCode = 40;
constexpr int kConsts = 48;
constexpr int kNames = 56;
constexpr int kFirstLine = 36;
constexpr int kFileName = 96;
constexpr int kName = 104;
constexpr int kBytesData = 32;
constexpr uint8_t kSeparator = 106;
constexpr uint8_t kLoadAttr = 170;
constexpr uint8_t kCompare = 253;
constexpr uint8_t kJumpIfFalse = 197;
bool IsWide(uint8_t opcode);
}
}
