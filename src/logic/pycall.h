#pragma once

// Calls callables of the game's embedded CPython 3.6 (m1logic4.dll) on the logic's own thread.
//
// The interpreter has no GIL and keeps its current thread state in a global, so nothing may enter it
// from another thread. Every frame it runs goes through interp->eval_frame (PEP 523); Install swaps
// that pointer for a pass-through that, when calls are queued, runs them as the host next enters the
// logic (a frame with no caller frame), a point where no operation of the logic is half done. A call is
// Py_TYPE(callable)->tp_call(callable, args, NULL), so no interpreter function is located by address.
//
// Maintenance after a game update. What this relies on, all plain CPython 3.6 except where noted:
//   - _PyThreadState_Swap, found by the pattern kSwapSite (pycall.cpp); it yields the address of the
//     current-thread-state global. "swap site matched N times" in the log means the pattern moved.
//   - tstate: interp +0x10, curexc_type/value/traceback +0x50/+0x58/+0x60. interp: tstate_head +0x08,
//     eval_frame +0x68. frame: f_back +0x18, f_code +0x20. type: tp_dealloc +0x30, tp_call +0x80.
//   - Queued calls that expire unrun mean no frame without a caller was seen for three seconds: the
//     logic does not run on this machine (guest, lobby), or f_back moved.
// Install, Remove, Post, Method and Function belong to the logic worker thread of logicmods.cpp.
namespace PyCall {
constexpr int kMaxArgs = 6;

struct Call {
    char label[32];
    void* callable;
    void* args[kMaxArgs];
    int count;
    // When set, args[0] must still be of this type as the call runs, or it is dropped: the object was
    // read by another thread a moment earlier and may be gone.
    void* selfType;
};

// False until the frame evaluator is swapped. Cheap once it succeeded; why is written to status.
bool Install(char* status, int capacity);
void Remove();
bool Installed();
// The plain function behind object.name, to be called with the object as first argument.
void* Method(void* object, const char* name);
// A module-level function, found through its code object. One sweep of the heap: keep the result.
void* Function(const char* name, const char* fileContains);
bool Post(const Call& call);
// Drops calls that waited longer than the limit (the logic is not stepping: no run). Returns how many.
int Expire();
// Outcome of the call that finished last and how many finished so far.
unsigned Results(char* text, int capacity);
}
