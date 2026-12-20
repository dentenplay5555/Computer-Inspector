#pragma once
#include <string>
// what a program is, readable from its file: the server finds it in an uploaded one (README
// "Updates"). `agent --build-info` prints it, which also shows that the program starts at all
#ifdef _WIN32
#define CI_OS "windows"
#elif defined(__APPLE__)
#define CI_OS "macos"
#else
#define CI_OS "linux"
#endif
#if defined(__aarch64__)||defined(_M_ARM64)
#define CI_ARCH "arm64"
#elif defined(__x86_64__)||defined(_M_X64)
#define CI_ARCH "x64"
#else
#define CI_ARCH "other"
#endif
#define CI_MARK(kind) "CI-BUILD|" kind "|" CI_OS "|" CI_ARCH "|END"
