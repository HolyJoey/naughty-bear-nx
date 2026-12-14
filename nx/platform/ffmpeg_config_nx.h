// What differs on the Switch from FFmpeg's Linux ARM64 configuration
#undef HAVE_MMAP
#define HAVE_MMAP 0
#undef HAVE_SYSCTL
#define HAVE_SYSCTL 0
#undef HAVE_SCHED_GETAFFINITY
#define HAVE_SCHED_GETAFFINITY 0
#undef HAVE_GETAUXVAL
#define HAVE_GETAUXVAL 0
#undef HAVE_ISATTY
#define HAVE_ISATTY 0
#undef HAVE_PTHREAD_CANCEL
#define HAVE_PTHREAD_CANCEL 0
