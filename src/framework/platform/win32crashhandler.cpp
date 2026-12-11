/*
 * Copyright (c) 2010-2026 OTClient <https://github.com/edubart/otclient>
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#include "framework/core/application.h"
#if defined(WIN32) && defined(CRASH_HANDLER)

#include <windows.h>

#ifdef _MSC_VER

#pragma warning (push)
#pragma warning (disable:4091) // warning C4091: 'typedef ': ignored on left of '' when no variable is declared
#include <imagehlp.h>
#pragma warning (pop)

#else

#include <imagehlp.h>

#endif

#include <framework/core/graphicalapplication.h>
#include <framework/core/resourcemanager.h>
#include <framework/stdext/string.h>

#include <cstring>
#include <filesystem>

const char* getExceptionName(const DWORD exceptionCode)
{
    switch (exceptionCode) {
        case EXCEPTION_ACCESS_VIOLATION:         return "Access violation";
        case EXCEPTION_DATATYPE_MISALIGNMENT:    return "Datatype misalignment";
        case EXCEPTION_BREAKPOINT:               return "Breakpoint";
        case EXCEPTION_SINGLE_STEP:              return "Single step";
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:    return "Array bounds exceeded";
        case EXCEPTION_FLT_DENORMAL_OPERAND:     return "Float denormal operand";
        case EXCEPTION_FLT_DIVIDE_BY_ZERO:       return "Float divide by zero";
        case EXCEPTION_FLT_INEXACT_RESULT:       return "Float inexact result";
        case EXCEPTION_FLT_INVALID_OPERATION:    return "Float invalid operation";
        case EXCEPTION_FLT_OVERFLOW:             return "Float overflow";
        case EXCEPTION_FLT_STACK_CHECK:          return "Float stack check";
        case EXCEPTION_FLT_UNDERFLOW:            return "Float underflow";
        case EXCEPTION_INT_DIVIDE_BY_ZERO:       return "Integer divide by zero";
        case EXCEPTION_INT_OVERFLOW:             return "Integer overflow";
        case EXCEPTION_PRIV_INSTRUCTION:         return "Privileged instruction";
        case EXCEPTION_IN_PAGE_ERROR:            return "In page error";
        case EXCEPTION_ILLEGAL_INSTRUCTION:      return "Illegal instruction";
        case EXCEPTION_NONCONTINUABLE_EXCEPTION: return "Noncontinuable exception";
        case EXCEPTION_STACK_OVERFLOW:           return "Stack overflow";
        case EXCEPTION_INVALID_DISPOSITION:      return "Invalid disposition";
        case EXCEPTION_GUARD_PAGE:               return "Guard page";
        case EXCEPTION_INVALID_HANDLE:           return "Invalid handle";
    }
    return "Unknown exception";
}

void Stacktrace(LPEXCEPTION_POINTERS e, std::stringstream& ss)
{
    STACKFRAME sf;
    HANDLE process, thread;
    ULONG_PTR dwModBase, Disp;
    BOOL more = FALSE;
    DWORD machineType;
    int count = 0;
    char modname[MAX_PATH];
    alignas(IMAGEHLP_SYMBOL) char symBuffer[sizeof(IMAGEHLP_SYMBOL) + 255];

    auto* pSym = (PIMAGEHLP_SYMBOL)symBuffer;

    ZeroMemory(&sf, sizeof(sf));
#ifdef _WIN64
    sf.AddrPC.Offset = e->ContextRecord->Rip;
    sf.AddrStack.Offset = e->ContextRecord->Rsp;
    sf.AddrFrame.Offset = e->ContextRecord->Rbp;
    machineType = IMAGE_FILE_MACHINE_AMD64;
#else
    sf.AddrPC.Offset = e->ContextRecord->Eip;
    sf.AddrStack.Offset = e->ContextRecord->Esp;
    sf.AddrFrame.Offset = e->ContextRecord->Ebp;
    machineType = IMAGE_FILE_MACHINE_I386;
#endif

    sf.AddrPC.Mode = AddrModeFlat;
    sf.AddrStack.Mode = AddrModeFlat;
    sf.AddrFrame.Mode = AddrModeFlat;

    process = GetCurrentProcess();
    thread = GetCurrentThread();

    while (true) {
        more = StackWalk(machineType, process, thread, &sf, e->ContextRecord, nullptr, SymFunctionTableAccess, SymGetModuleBase, nullptr);
        if (!more || sf.AddrFrame.Offset == 0)
            break;

        dwModBase = SymGetModuleBase(process, sf.AddrPC.Offset);
        if (dwModBase) {
            GetModuleFileName(reinterpret_cast<HINSTANCE>(dwModBase), modname, MAX_PATH);
            // Runaria: sama nazwa modułu, bez ścieżki (C:\Users\<nazwa konta Windows>\... to dane gracza,
            // a raport może trafić do nas). memmove, bo zakresy się nakładają.
            if (const char* ukosnik = strrchr(modname, '\\'))
                memmove(modname, ukosnik + 1, strlen(ukosnik + 1) + 1);
        } else {
#ifdef _MSC_VER
            strcpy_s(modname, sizeof(modname), "Unknown");
#else
            strncpy(modname, "Unknown", sizeof(modname));
            modname[sizeof(modname) - 1] = '\0';
#endif
        }

        Disp = 0;
        pSym->SizeOfStruct = sizeof(IMAGEHLP_SYMBOL);
        pSym->MaxNameLength = 254;

        // Runaria: przesunięcie względem początku modułu (RVA), żeby adres dało się odczytać z PDB
        // (Runaria-symbole.zip z wydania); bez PDB obok exe nazwy funkcji poniżej są przypadkowe.
        const std::string rva = dwModBase ? fmt::format(" +0x{:X}", sf.AddrPC.Offset - dwModBase) : std::string();
        if (SymGetSymFromAddr(process, sf.AddrPC.Offset, &Disp, pSym))
            ss << fmt::format("    {}: {}{} ({}+{:#x}) [0x{:016X}]\n", count, modname, rva, pSym->Name, Disp, sf.AddrPC.Offset);
        else
            ss << fmt::format("    {}: {}{} [0x{:016X}]\n", count, modname, rva, sf.AddrPC.Offset);
        ++count;
    }
}

LONG CALLBACK ExceptionHandler(const LPEXCEPTION_POINTERS e)
{
    SymInitialize(GetCurrentProcess(), nullptr, TRUE);

    std::string crashReport = fmt::format(
        "== application crashed\n"
        "app name: {}\n"
        "app version: {}\n"
        "build compiler: {} - {}\n"
        "build date: {}\n"
        "build type: {}\n"
        "build revision: {} ({})\n"
        "crash date: {}\n"
        "exception: {} (0x{:08X})\n"
        "exception address: 0x{:08X}\n"
        "  backtrace:\n",
        g_app.getName(),
        g_app.getVersion(),
        g_app.getBuildCompiler(), g_app.getBuildArch(),
        g_app.getBuildDate(),
        g_app.getBuildType(),
        g_app.getBuildRevision(), g_app.getBuildCommit(),
        stdext::date_time_string(),
        getExceptionName(e->ExceptionRecord->ExceptionCode), e->ExceptionRecord->ExceptionCode,
        reinterpret_cast<std::uintptr_t>(e->ExceptionRecord->ExceptionAddress)
    );

    std::stringstream oss;
    oss << crashReport;
    Stacktrace(e, oss);
    oss << "\n";

    SymCleanup(GetCurrentProcess());

    g_logger.info(oss.str());

    // Runaria: raport w katalogu zapisu użytkownika (zawsze zapisywalny, w odróżnieniu od folderu gry), skąd
    // moduł client_raport_awarii przy następnym starcie proponuje wysłanie go do nas.
    // Katalog zapisu jest w UTF-8 (np. polskie litery w nazwie konta Windows), więc ścieżka przez UTF-16.
    std::string fileName;
    std::filesystem::path filePath;
    const std::string writeDir = g_resources.getWriteDir();
    if (!writeDir.empty() && stdext::is_valid_utf8(writeDir)) {
        fileName = writeDir;
        if (fileName.back() != '/' && fileName.back() != '\\')
            fileName += '\\';
        fileName += "raport-awarii.log";
        filePath = std::filesystem::path(stdext::utf8_to_utf16(fileName));
    } else {
        char dir[MAX_PATH];
        DWORD len = GetCurrentDirectory(sizeof(dir), dir);
        if (len == 0 || len >= sizeof(dir)) {
            g_logger.error("Failed to get current directory for crash report");
            return EXCEPTION_CONTINUE_SEARCH;
        }
        fileName = fmt::format("{}\\raport-awarii.log", dir);
        filePath = std::filesystem::path(fileName);
    }

    std::ofstream fout(filePath, std::ios::out | std::ios::app);
    if (fout.is_open()) {
        fout << oss.str();
        fout.close();
        g_logger.info("Crash report saved to file {}", fileName);
    } else {
        g_logger.error("Failed to save crash report to {}", fileName);
    }

    // Runaria: komunikat po polsku i angielsku (bajty UTF-8 jako escape, MSVC bez /utf-8), MessageBoxW
    std::string msg = fmt::format(
        "Runaria zamkn\xC4\x99\xC5\x82" "a si\xC4\x99 z b\xC5\x82\xC4\x99" "dem. Przy nast\xC4\x99pnym uruchomieniu gra zapyta, "
        "czy wys\xC5\x82" "a\xC4\x87 nam raport.\n\n"
        "Runaria has crashed. On the next start the game will ask whether to send us the report.\n\n{}",
        fileName
    );
    const auto text = stdext::is_valid_utf8(msg) ? stdext::utf8_to_utf16(msg) : stdext::latin1_to_utf16(msg);
    MessageBoxW(nullptr, text.c_str(), L"Runaria", MB_OK | MB_ICONERROR);

    return EXCEPTION_CONTINUE_SEARCH;
}

void installCrashHandler()
{
    SetUnhandledExceptionFilter(ExceptionHandler);
}

#endif