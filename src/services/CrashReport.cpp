#include "services/CrashReport.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringList>
#include <QtGlobal>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

#if defined(Q_OS_WIN) && defined(Q_PROCESSOR_X86_64)
#define APRON_CRASH_REPORTS
#include <windows.h>
#include <csignal>
#endif

namespace apron {
namespace {

constexpr int kKeptReports = 10;
constexpr int kLogLines = 60;

#ifdef APRON_CRASH_REPORTS
// After a crash the heap, Qt and any lock may be broken. So: buffers made in advance, and Windows functions only.
wchar_t g_folder[MAX_PATH] = {};
char g_about[512] = {};
char g_why[512] = {};
char g_line[1024];
wchar_t g_path[MAX_PATH + 64];
wchar_t g_module[MAX_PATH];
CONTEXT g_context;
HANDLE g_file = INVALID_HANDLE_VALUE;
volatile LONG g_started = 0;

void put(const char* text) {
    DWORD written = 0;
    WriteFile(g_file, text, static_cast<DWORD>(std::strlen(text)), &written, nullptr);
}

// "ApronDispatch.exe + 0x1A2B3C", the same on every PC
void putAddress(DWORD64 address) {
    HMODULE module = nullptr;
    const DWORD flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    if (!GetModuleHandleExW(flags, reinterpret_cast<LPCWSTR>(address), &module) ||
        !GetModuleFileNameW(module, g_module, MAX_PATH)) {
        wsprintfA(g_line, "    0x%08X%08X\r\n", static_cast<DWORD>(address >> 32), static_cast<DWORD>(address));
        put(g_line);
        return;
    }
    const wchar_t* name = wcsrchr(g_module, L'\\');
    wsprintfA(g_line, "    %ls + 0x%X\r\n", name ? name + 1 : g_module,
              static_cast<DWORD>(address - reinterpret_cast<DWORD64>(module)));
    put(g_line);
}

const char* nameOf(DWORD code) {
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION: return "bad memory access";
    case EXCEPTION_STACK_OVERFLOW: return "stack overflow";
    case EXCEPTION_ILLEGAL_INSTRUCTION: return "illegal instruction";
    case EXCEPTION_INT_DIVIDE_BY_ZERO: return "division by zero";
    case EXCEPTION_IN_PAGE_ERROR: return "file or memory could not be read";
    default: return "error";
    }
}

// Uses g_context up. Every line is written at once: if the stack is damaged too, the report ends there.
void writeReport(const EXCEPTION_RECORD* error) {
    SYSTEMTIME t;
    GetSystemTime(&t);
    wsprintfW(g_path, L"%ls\\crash-%04d%02d%02d-%02d%02d%02d.new", g_folder, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    g_file = CreateFileW(g_path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (g_file == INVALID_HANDLE_VALUE) return;

    put("CRASH REPORT\r\n\r\n");
    put(g_about);
    wsprintfA(g_line, "\r\nTime:   %04d-%02d-%02d %02d:%02d:%02dZ\r\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    put(g_line);
    if (error) {
        wsprintfA(g_line, "Reason: %s (0x%08X)", nameOf(error->ExceptionCode), error->ExceptionCode);
        put(g_line);
        if (error->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && error->NumberParameters >= 2) {
            const ULONG_PTR kind = error->ExceptionInformation[0];
            const ULONG_PTR where = error->ExceptionInformation[1];
            wsprintfA(g_line, ", %s 0x%08X%08X", kind == 0 ? "reading" : kind == 1 ? "writing" : "running",
                      static_cast<DWORD>(where >> 32), static_cast<DWORD>(where));
            put(g_line);
        }
    } else {
        put("Reason: ");
        put(g_why[0] ? g_why : "the program stopped itself");
    }
    put("\r\n\r\nCalls, the last one first:\r\n");
    for (int i = 0; i < 60 && (g_context.Rip || i == 0); ++i) {
        putAddress(g_context.Rip);
        DWORD64 base = 0;
        if (const PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(g_context.Rip, &base, nullptr)) {
            void* handlerData = nullptr;
            DWORD64 frame = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, g_context.Rip, function, &g_context, &handlerData, &frame, nullptr);
        } else { // a function without a frame of its own: the return address is on top of the stack
            g_context.Rip = *reinterpret_cast<DWORD64*>(g_context.Rsp);
            g_context.Rsp += 8;
        }
    }
    CloseHandle(g_file);
}

LONG WINAPI onCrash(EXCEPTION_POINTERS* info) {
    // A C++ exception that nobody catches: go on, std::terminate comes next and knows its text.
    if (info->ExceptionRecord->ExceptionCode == 0x20474343 && !(info->ExceptionRecord->ExceptionFlags & EXCEPTION_NONCONTINUABLE)) {
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (InterlockedExchange(&g_started, 1) != 0) return EXCEPTION_CONTINUE_SEARCH;
    g_context = *info->ContextRecord;
    writeReport(info->ExceptionRecord);
    return EXCEPTION_CONTINUE_SEARCH; // Windows ends the program and notes it in its event log
}

[[noreturn]] void reportAndEnd() {
    if (InterlockedExchange(&g_started, 1) == 0) {
        RtlCaptureContext(&g_context);
        writeReport(nullptr);
    }
    TerminateProcess(GetCurrentProcess(), 3);
    std::abort();
}

void onAbort(int) { reportAndEnd(); }

#if defined(__GNUC__)
__attribute__((noinline))
#endif
int useUpTheStack(volatile char* above) {
    volatile char block[4096];
    block[0] = above ? above[0] : 1;
    return useUpTheStack(block) + block[0];
}
#endif

} // namespace

void installCrashHandler(const QString& folder, const QString& about) {
#ifdef APRON_CRASH_REPORTS
    QDir().mkpath(folder);
    const QString native = QDir::toNativeSeparators(QDir(folder).absolutePath());
    if (native.size() >= MAX_PATH) return;
    g_folder[native.toWCharArray(g_folder)] = L'\0';
    qstrncpy(g_about, about.toUtf8().constData(), sizeof g_about);
    ULONG forHandler = 64 * 1024; // what is left for the handler after a stack overflow
    SetThreadStackGuarantee(&forHandler);
    SetUnhandledExceptionFilter(onCrash);
    std::signal(SIGABRT, onAbort);
#else
    Q_UNUSED(folder);
    Q_UNUSED(about);
#endif
}

void endWithCrashReport(const QString& why) {
#ifdef APRON_CRASH_REPORTS
    if (g_folder[0]) {
        qstrncpy(g_why, why.toUtf8().constData(), sizeof g_why);
        reportAndEnd();
    }
#else
    Q_UNUSED(why);
#endif
    std::abort();
}

QString takeCrashReport(const QString& folder, const QString& logFile) {
    QDir dir(folder);
    const QStringList fresh = dir.entryList({"crash-*.new"}, QDir::Files, QDir::Name);
    QString newest;
    for (const QString& name : fresh) {
        const QString target = name.chopped(4) + ".txt";
        dir.remove(target);
        if (dir.rename(name, target)) newest = dir.filePath(target);
    }
    QStringList reports = dir.entryList({"crash-*.txt"}, QDir::Files, QDir::Name);
    while (reports.size() > kKeptReports) dir.remove(reports.takeFirst());
    if (newest.isEmpty()) return {};

    QFile log(logFile);
    QFile report(newest);
    if (log.open(QIODevice::ReadOnly) && report.open(QIODevice::Append)) {
        log.seek(std::max<qint64>(0, log.size() - 32 * 1024));
        QList<QByteArray> lines = log.readAll().replace("\r\n", "\n").split('\n');
        while (!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast();
        const QString text = QString::fromUtf8(lines.mid(std::max<qsizetype>(0, lines.size() - kLogLines)).join("\r\n"));
        QString clean = text;
        clean.replace(QDir::homePath(), "~", Qt::CaseInsensitive);
        clean.replace(QDir::toNativeSeparators(QDir::homePath()), "~", Qt::CaseInsensitive);
        report.write("\r\nLast lines of the log:\r\n" + clean.toUtf8() + "\r\n");
    }
    return newest;
}

void crashForTest(const QString& kind) {
#ifdef APRON_CRASH_REPORTS
    if (kind == "stack") useUpTheStack(nullptr);
#endif
    if (kind == "exception") throw std::runtime_error("test of the crash report");
    if (kind == "fatal") qFatal("test of the crash report");
    if (kind == "memory") *reinterpret_cast<volatile int*>(quintptr(16)) = 1;
}

} // namespace apron
