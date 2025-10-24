#pragma once
#if defined(RR_STATIC)
#define RR_API
#elif defined(_WIN32)
#if defined(RR_BUILD)
#define RR_API __declspec(dllexport)
#else
#define RR_API __declspec(dllimport)
#endif
#else
#define RR_API
#endif

#define RR_NO_COPY(cls) cls(const cls&) = delete; cls& operator=(const cls&) = delete
