#include "crvr/common/process.h"

#include <windows.h>

#include <vector>

namespace crvr {

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

namespace {

void drainAvailable(HANDLE pipe, std::string& out) {
    char buf[4096];
    DWORD avail = 0;
    while (PeekNamedPipe(pipe, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
        DWORD got = 0;
        const DWORD want = avail < sizeof buf ? avail : static_cast<DWORD>(sizeof buf);
        if (!ReadFile(pipe, buf, want, &got, nullptr) || got == 0) break;
        out.append(buf, got);
    }
}

}  // namespace

// Notas:
//  * Solo se hereda el extremo de escritura de la tubería (PROC_THREAD_ATTRIBUTE_HANDLE_LIST). Sin esto, procesos
//    persistentes lanzados por el hijo (p. ej. el demonio de adb) heredarían nuestros sockets y mantendrían los
//    puertos ocupados.
//  * Nunca se lee de forma bloqueante: el demonio de adb puede conservar la tubería abierta tras salir el hijo.
ProcessResult runProcess(const std::wstring& exe, const std::wstring& args, uint32_t timeoutMs) {
    ProcessResult result;
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE readPipe = nullptr, writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &sa, 0)) return result;
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    std::vector<uint8_t> attrBuf(attrSize);
    auto* attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
    HANDLE inherit[1] = {writePipe};
    const bool attrsOk = InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize) &&
                         UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof inherit,
                                                   nullptr, nullptr);

    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdOutput = writePipe;
    si.StartupInfo.hStdError = writePipe;
    si.StartupInfo.hStdInput = nullptr;
    si.lpAttributeList = attrsOk ? attrs : nullptr;
    PROCESS_INFORMATION pi{};

    std::wstring cmd = L"\"" + exe + L"\" " + args;
    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(L'\0');
    const DWORD flags = CREATE_NO_WINDOW | (attrsOk ? EXTENDED_STARTUPINFO_PRESENT : 0);
    const BOOL ok = CreateProcessW(exe.c_str(), cmdBuf.data(), nullptr, nullptr, TRUE, flags, nullptr, nullptr,
                                   &si.StartupInfo, &pi);
    if (attrsOk) DeleteProcThreadAttributeList(attrs);
    CloseHandle(writePipe);
    if (!ok) {
        CloseHandle(readPipe);
        return result;
    }
    result.started = true;

    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    for (;;) {
        drainAvailable(readPipe, result.output);
        if (WaitForSingleObject(pi.hProcess, 10) == WAIT_OBJECT_0) break;
        if (GetTickCount64() > deadline) {
            TerminateProcess(pi.hProcess, 1);
            result.timedOut = true;
            break;
        }
    }
    drainAvailable(readPipe, result.output);

    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    result.exitCode = static_cast<int>(code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(readPipe);
    return result;
}

}  // namespace crvr
