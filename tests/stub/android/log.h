#pragma once

#include <cstdio>

// Minimal stand-in for android/log.h used by host-side unit tests. The real
// log.h only needs __android_log_print to exist.
#define __android_log_print(prio, tag, ...) do { std::fprintf(stderr, "[%s] ", tag); std::fprintf(stderr, __VA_ARGS__); std::fprintf(stderr, "\n"); } while (0)