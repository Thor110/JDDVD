#include "engine/Crash.hpp"

#include "core/Log.hpp"

#include <atomic>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <format>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include <windows.h>
#include <dbghelp.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#endif

namespace jddvd::crash {
namespace {
std::atomic<const char*> g_step{""};
std::atomic<bool> g_reported{false};

#ifdef _WIN32
// The calls on this thread's stack, named from the symbols (the .pdb beside
// a debug build), innermost first.
void logStack() {
    HANDLE process = GetCurrentProcess();
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_LOAD_LINES | SYMOPT_DEFERRED_LOADS);
    const bool symbols = SymInitialize(process, nullptr, TRUE) != FALSE;
    void* frames[48] = {};
    const USHORT n = CaptureStackBackTrace(0, 48, frames, nullptr);
    alignas(SYMBOL_INFO) char buffer[sizeof(SYMBOL_INFO) + 256] = {};
    auto* sym = reinterpret_cast<SYMBOL_INFO*>(buffer);
    for (USHORT i = 0; i < n; ++i) {
        const auto addr = reinterpret_cast<DWORD64>(frames[i]);
        std::string line = std::format("crash:   #{:2} 0x{:X}", i, addr);
        HMODULE module = nullptr;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCSTR>(frames[i]), &module) && module) {
            char path[MAX_PATH] = {};
            GetModuleFileNameA(module, path, MAX_PATH);
            std::string name(path);
            if (const auto slash = name.find_last_of("\\/"); slash != std::string::npos) name = name.substr(slash + 1);
            line += std::format(" {}+0x{:X}", name, addr - reinterpret_cast<DWORD64>(module));
        }
        if (symbols) {
            sym->SizeOfStruct = sizeof(SYMBOL_INFO);
            sym->MaxNameLen = 255;
            DWORD64 displacement = 0;
            if (SymFromAddr(process, addr, &displacement, sym)) line += std::format(" {}", sym->Name);
            IMAGEHLP_LINE64 where{};
            where.SizeOfStruct = sizeof(where);
            DWORD column = 0;
            if (SymGetLineFromAddr64(process, addr, &column, &where)) {
                std::string file(where.FileName);
                if (const auto slash = file.find_last_of("\\/"); slash != std::string::npos) file = file.substr(slash + 1);
                line += std::format(" ({}:{})", file, where.LineNumber);
            }
        }
        log::error("{}", line);
    }
    if (symbols) SymCleanup(process);
}

LONG WINAPI onException(EXCEPTION_POINTERS* info) {
    if (!g_reported.exchange(true)) {
        const auto* rec = info ? info->ExceptionRecord : nullptr;
        const auto code = rec ? static_cast<std::uint32_t>(rec->ExceptionCode) : 0u;
        const auto at = rec ? reinterpret_cast<std::uintptr_t>(rec->ExceptionAddress) : std::uintptr_t{0};
        log::error("crash: exception 0x{:08X} at 0x{:X} during '{}'", code, at, g_step.load());
        if (rec && rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && rec->NumberParameters >= 2)
            log::error("crash: {} address 0x{:X}", rec->ExceptionInformation[0] == 0 ? "reading" : rec->ExceptionInformation[0] == 1 ? "writing" : "executing",
                       static_cast<std::uintptr_t>(rec->ExceptionInformation[1]));
        if (!rec || rec->ExceptionCode != EXCEPTION_STACK_OVERFLOW) logStack();
        else log::error("crash: stack overflow (endless recursion?)");
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
#else
void onSignal(int sig) {
    if (!g_reported.exchange(true)) log::error("crash: signal {} during '{}'", sig, g_step.load());
    std::signal(sig, SIG_DFL);
    std::raise(sig);
}
#endif

void onTerminate() {
    if (!g_reported.exchange(true)) {
        std::string what = "no exception";
        if (auto e = std::current_exception()) {
            try {
                std::rethrow_exception(e);
            } catch (const std::exception& ex) {
                what = ex.what();
            } catch (...) {
                what = "an exception of unknown type";
            }
        }
        log::error("crash: terminate ({}) during '{}'", what, g_step.load());
#ifdef _WIN32
        logStack();
#endif
    }
    std::abort();
}
} // namespace

void install() {
    std::set_terminate(onTerminate);
#ifdef _WIN32
    ULONG reserve = 64 * 1024; // room for the handler after a stack overflow
    SetThreadStackGuarantee(&reserve);
    SetUnhandledExceptionFilter(onException);
#else
    for (int sig : {SIGSEGV, SIGABRT, SIGFPE, SIGILL}) std::signal(sig, onSignal);
#endif
}

Step::Step(const char* name) noexcept : outer_(g_step.exchange(name)) {}
Step::~Step() { g_step.store(outer_); }

const char* current() noexcept { return g_step.load(); }

} // namespace jddvd::crash
