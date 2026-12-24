#pragma once
#include <windows.h>
#include <cstdio>
#include <cstdarg>
#include <cwchar>

// v51：原来每次 tyLog 都 CreateFile/Close，一次按键要开关十几次文件。
// 改为进程内缓存一个追加句柄只打开一次；失败记为 -1 不再重试，避免每次白试。
// 默认不记录日志；排障时设环境变量 TONGYU_IME_DEBUGLOG=1 开启（输出到 %TEMP%\tongyu_native.log）。
inline HANDLE TyLogFile() {
    static volatile PVOID g_h = nullptr;
    PVOID cur = InterlockedCompareExchangePointer(&g_h, nullptr, nullptr);
    if (cur) {
        return (cur == (PVOID)(LONG_PTR)-1) ? INVALID_HANDLE_VALUE : (HANDLE)cur;
    }
    wchar_t tmp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp);
    wchar_t path[MAX_PATH] = {};
    swprintf(path, MAX_PATH, L"%lstongyu_native.log", tmp);
    HANDLE nh = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    PVOID init = (nh == INVALID_HANDLE_VALUE) ? (PVOID)(LONG_PTR)-1 : (PVOID)nh;
    PVOID old = InterlockedCompareExchangePointer(&g_h, init, nullptr);
    if (old) {
        if (nh != INVALID_HANDLE_VALUE) CloseHandle(nh);
        return (old == (PVOID)(LONG_PTR)-1) ? INVALID_HANDLE_VALUE : (HANDLE)old;
    }
    return nh;
}

// 极简日志：写到 %TEMP%\tongyu_native.log，UTF-8，带时间戳和 PID
inline void tyLog(const char* fmt, ...) {
    static int s_disabled = -1;
    if (s_disabled == -1) {
        char v[8] = {};
        s_disabled = (GetEnvironmentVariableA("TONGYU_IME_DEBUGLOG", v, sizeof(v)) > 0 && v[0] == '1') ? 0 : 1;
    }
    if (s_disabled) return;
    HANDLE h = TyLogFile();
    if (h == INVALID_HANDLE_VALUE) return;

    SYSTEMTIME st;
    GetLocalTime(&st);
    char buf[2048];
    int n = snprintf(buf, sizeof(buf), "[%02d:%02d:%02d.%03d][pid %lu t%lu] ",
                     st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                     (unsigned long)GetCurrentProcessId(),
                     (unsigned long)GetCurrentThreadId());
    if (n < 0) return;

    va_list ap;
    va_start(ap, fmt);
    int m = vsnprintf(buf + n, sizeof(buf) - n, fmt, ap);
    va_end(ap);
    if (m < 0) return;
    n += m;
    if (n > (int)sizeof(buf) - 2) n = (int)sizeof(buf) - 2;
    buf[n++] = '\r';
    buf[n++] = '\n';

    DWORD written = 0;
    WriteFile(h, buf, (DWORD)n, &written, nullptr);
}
