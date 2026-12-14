// POSIX calls the runtime and FFmpeg use that newlib doesn't have.

#include <cerrno>
#include <cstdlib>
#include <malloc.h>
#include <reent.h>
#include <unistd.h>

#include <switch.h>

extern "C" int posix_memalign(void** result, size_t alignment, size_t size) {
    void* memory = memalign(alignment, size);
    if (!memory) return ENOMEM;
    *result = memory;
    return 0;
}

extern "C" long sysconf(int name) {
    switch (name) {
    case _SC_PAGESIZE:
        return 0x1000;
    case _SC_NPROCESSORS_CONF:
    case _SC_NPROCESSORS_ONLN:
        return 3; // the fourth core belongs to the system
    default:
        errno = EINVAL;
        return -1;
    }
}

extern "C" int _getentropy_r(_reent*, void* buffer, size_t size) {
    randomGet(buffer, size);
    return 0;
}
