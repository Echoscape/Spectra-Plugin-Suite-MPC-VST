// win_compat.h - force-included in Windows desktop builds: small POSIX bits some MPC plugins use (the MPC is Linux).
#pragma once
#define _USE_MATH_DEFINES
#include <cmath>
#ifdef _WIN32
#include <direct.h>
#include <sys/stat.h>
inline int mkdir(const char* path, int) { return _mkdir(path); }
#endif
