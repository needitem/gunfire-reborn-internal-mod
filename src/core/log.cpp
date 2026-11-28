#include "log.h"
#include <cstdarg>
#include <cstdio>
#include <share.h>

static FILE* s_logFile = nullptr;

void OpenLog(const char* path) {
    s_logFile = _fsopen(path, "w", _SH_DENYNO);
}

void CloseLog() {
    if (s_logFile) fclose(s_logFile);
    s_logFile = nullptr;
}

void ModLog(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
    if (s_logFile) {
        va_start(args, fmt);
        vfprintf(s_logFile, fmt, args);
        va_end(args);
        fflush(s_logFile);
    }
}
