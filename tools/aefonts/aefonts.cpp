// Copied from DupliX (tools/aefonts; only the environment variables renamed DUPLIX_ -> FUCHIDORY_). Build: tools/aefonts/build.ps1.
// DupliX tests: After Effects started with few fonts (the user, 11/30). Measured there (tests/ae/measure_ae_start.ps1):
// AE's main window came after about 40 s, of which about 25 s its main thread spent in CoolType reading every installed
// font's data through GDI (EnumFontFamiliesExW, then GetFontData: 896 families, 2072 files). With only AE's own fonts
// it comes after 13 to 15 s. Injected into AfterFX.exe right after it starts (tools/ae/ae_bg.ps1 Start-AeHidden),
// it hides the fonts not asked for from what CoolType looks at: GDI's list (EnumFontFamiliesExW), the font folders'
// files (FindFirstFileW / FindNextFileW) and the registry's list (RegEnumValueW of ...\Windows NT\CurrentVersion\Fonts).
// AE's own (MS Gothic, Arial: it does not start without them) are always shown.
//   FUCHIDORY_AE_FONTS=none                 only AE's own
//   FUCHIDORY_AE_FONTS=Yu Gothic;Times      those too: a font whose name or file name holds one of the words (any case)
//   FUCHIDORY_AE_FONTS=log                  nothing hidden; what was asked is counted, and every module's load logged
//   (all: ae_bg.ps1 does not load this at all)
//   FUCHIDORY_AE_FONTS_LOG=<file>           the log (a summary every 5 s)
//   FUCHIDORY_AE_SAMPLE=1                   the main thread's stack every 0.5 s in the log (what the start waits for)
//   FUCHIDORY_AE_FONTS_HOOKS=find|reg|none  diagnostics: only some of the hooks
// The hooks are the import tables of every module, patched now and whenever a module loads (LdrRegisterDllNotification).
// The user's machine is never touched: only this AE process sees fewer fonts.
#include <windows.h>
#include <winternl.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cwctype>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace {

enum class Mode { Off, Log, Filter };
Mode g_mode = Mode::Off;
std::vector<std::wstring> g_allow;  // lower case
std::wstring g_logPath;
std::mutex g_mu;     // the hooks' state
std::mutex g_logMu;  // the log only (Log is called with g_mu held: one lock for both hung AE, 11/30)
std::vector<std::wstring> g_fontDirs;  // lower case, ending in '\'
std::atomic<long> g_seen{0}, g_hidden{0}, g_regSeen{0}, g_regHidden{0};
ULONGLONG g_t0 = 0, g_first = 0, g_last = 0;

std::wstring Lower(std::wstring s)
{
    for (wchar_t& c : s) c = (wchar_t)towlower(c);
    return s;
}

void Log(const wchar_t* fmt, ...)
{
    if (g_logPath.empty()) return;
    wchar_t b[2048];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(b, _countof(b), _TRUNCATE, fmt, ap);
    va_end(ap);
    std::lock_guard<std::mutex> lk(g_logMu);
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_logPath.c_str(), L"a, ccs=UTF-8") || !f) return;
    fwprintf(f, L"%8.3f %ls\n", (GetTickCount64() - g_t0) / 1000.0, b);
    fclose(f);
}

void Touch()
{
    const ULONGLONG t = GetTickCount64();
    if (!g_first) g_first = t;
    g_last = t;
}

// the fonts After Effects needs, always shown (11/30, a Japanese Windows: without MS Gothic it stops at "Cannot create
// font ＭＳ Ｐゴシック", without Arial at "Unknown BIB Error. Invalid, CT, 0 (83 :: 3)", and a comp opened in the viewer
// without Tahoma at "Cannot create font "Tahoma"")
const wchar_t* const kAeOwn[] = {L"msgothic", L"ms gothic",     L"ms pgothic",      L"ms ui gothic", L"ＭＳ ゴシック",
                                 L"ＭＳ Ｐゴシック", L"ＭＳ ＵＩ Gothic", L"arial",           L"tahoma"};

bool Allowed(const std::wstring& name)
{
    if (g_mode != Mode::Filter) return true;
    const std::wstring n = Lower(name);
    for (const wchar_t* a : kAeOwn)
        if (n.find(Lower(a)) != std::wstring::npos) return true;
    for (const std::wstring& a : g_allow)
        if (n.find(a) != std::wstring::npos) return true;
    return false;
}

// a font file (by its extension)
bool FontFile(const std::wstring& name)
{
    const std::wstring n = Lower(name);
    for (const wchar_t* e : {L".ttf", L".ttc", L".otf", L".otc", L".fon", L".fnt", L".pfb", L".pfm", L".afm", L".pfa"})
        if (n.size() > wcslen(e) && n.compare(n.size() - wcslen(e), wcslen(e), e) == 0) return true;
    return false;
}

// ---- the font folders' searches ----
std::set<HANDLE> g_fontFinds;  // behind g_mu

bool InFontDir(const wchar_t* pattern)
{
    if (!pattern) return false;
    const std::wstring p = Lower(pattern);
    for (const std::wstring& d : g_fontDirs)
        if (p.compare(0, d.size(), d) == 0) return true;
    return false;
}

using FindFirstFileW_t = HANDLE(WINAPI*)(LPCWSTR, LPWIN32_FIND_DATAW);
using FindNextFileW_t = BOOL(WINAPI*)(HANDLE, LPWIN32_FIND_DATAW);
using FindClose_t = BOOL(WINAPI*)(HANDLE);
using FindFirstFileExW_t = HANDLE(WINAPI*)(LPCWSTR, FINDEX_INFO_LEVELS, LPVOID, FINDEX_SEARCH_OPS, LPVOID, DWORD);
FindFirstFileW_t RealFindFirstFileW;
FindNextFileW_t RealFindNextFileW;
FindClose_t RealFindClose;
FindFirstFileExW_t RealFindFirstFileExW;

// true if this entry is shown
bool KeepEntry(const WIN32_FIND_DATAW* d)
{
    if (d->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY || !FontFile(d->cFileName)) return true;
    g_seen++;
    Touch();
    if (Allowed(d->cFileName)) return true;
    g_hidden++;
    return false;
}

// past the hidden entries of a font folder's search; false at its end
BOOL NextKept(HANDLE h, LPWIN32_FIND_DATAW d)
{
    while (RealFindNextFileW(h, d))
        if (KeepEntry(d)) return TRUE;
    return FALSE;
}

HANDLE FirstKept(HANDLE h, LPWIN32_FIND_DATAW d, const wchar_t* pattern)
{
    if (h == INVALID_HANDLE_VALUE) return h;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_fontFinds.insert(h);
    }
    // (not logged one by one: 1883 lines added about 30 s to AE's start, 11/30)
    if (KeepEntry(d) || NextKept(h, d)) return h;
    // nothing shown: as Windows answers a search that finds nothing
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_fontFinds.erase(h);
    }
    RealFindClose(h);
    SetLastError(ERROR_FILE_NOT_FOUND);
    return INVALID_HANDLE_VALUE;
}

HANDLE WINAPI HookFindFirstFileW(LPCWSTR pattern, LPWIN32_FIND_DATAW d)
{
    HANDLE h = RealFindFirstFileW(pattern, d);
    return InFontDir(pattern) ? FirstKept(h, d, pattern) : h;
}

HANDLE WINAPI HookFindFirstFileExW(LPCWSTR pattern, FINDEX_INFO_LEVELS lvl, LPVOID d, FINDEX_SEARCH_OPS op, LPVOID filter, DWORD flags)
{
    HANDLE h = RealFindFirstFileExW(pattern, lvl, d, op, filter, flags);
    return InFontDir(pattern) ? FirstKept(h, (LPWIN32_FIND_DATAW)d, pattern) : h;
}

BOOL WINAPI HookFindNextFileW(HANDLE h, LPWIN32_FIND_DATAW d)
{
    bool font;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        font = g_fontFinds.count(h) != 0;
    }
    return font ? NextKept(h, d) : RealFindNextFileW(h, d);
}

BOOL WINAPI HookFindClose(HANDLE h)
{
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_fontFinds.erase(h);
    }
    return RealFindClose(h);
}

// ---- the fonts GDI lists (what CoolType reads: it enumerates them and reads each one's data with GetFontData; this
// is where AE's start waits, 11/30: the main thread in GetFontData from 14 to 37 s) ----
using EnumFontFamiliesExW_t = int(WINAPI*)(HDC, LPLOGFONTW, FONTENUMPROCW, LPARAM, DWORD);
EnumFontFamiliesExW_t RealEnumFontFamiliesExW;
std::atomic<long> g_gdiSeen{0}, g_gdiHidden{0};
struct EnumCall {
    FONTENUMPROCW proc;
    LPARAM lp;
};
int CALLBACK FilterFont(const LOGFONTW* lf, const TEXTMETRICW* tm, DWORD type, LPARAM lp)
{
    const EnumCall* c = (const EnumCall*)lp;
    g_gdiSeen++;
    Touch();
    if (!Allowed(lf->lfFaceName)) {
        g_gdiHidden++;
        return 1;  // go on with the next one
    }
    return c->proc(lf, tm, type, c->lp);
}
int WINAPI HookEnumFontFamiliesExW(HDC dc, LPLOGFONTW lf, FONTENUMPROCW proc, LPARAM lp, DWORD flags)
{
    if (!proc) return RealEnumFontFamiliesExW(dc, lf, proc, lp, flags);
    EnumCall c{proc, lp};
    return RealEnumFontFamiliesExW(dc, lf, FilterFont, (LPARAM)&c, flags);
}

// ---- font files opened (measured only: when AE reads its fonts) ----
using CreateFileW_t = HANDLE(WINAPI*)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
CreateFileW_t RealCreateFileW;
std::atomic<long> g_opened{0};
ULONGLONG g_openFirst = 0, g_openLast = 0;

HANDLE WINAPI HookCreateFileW(LPCWSTR path, DWORD acc, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE tmpl)
{
    if (path && FontFile(path)) {
        g_opened++;
        const ULONGLONG t = GetTickCount64();
        if (!g_openFirst) g_openFirst = t;
        g_openLast = t;
    }
    return RealCreateFileW(path, acc, share, sa, disp, flags, tmpl);
}

// ---- the registry's font list ----
using RegOpenKeyExW_t = LSTATUS(WINAPI*)(HKEY, LPCWSTR, DWORD, REGSAM, PHKEY);
using RegEnumValueW_t = LSTATUS(WINAPI*)(HKEY, DWORD, LPWSTR, LPDWORD, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
using RegCloseKey_t = LSTATUS(WINAPI*)(HKEY);
using RegQueryInfoKeyW_t = LSTATUS(WINAPI*)(HKEY, LPWSTR, LPDWORD, LPDWORD, LPDWORD, LPDWORD, LPDWORD, LPDWORD, LPDWORD, LPDWORD,
                                            LPDWORD, PFILETIME);
RegOpenKeyExW_t RealRegOpenKeyExW;
RegEnumValueW_t RealRegEnumValueW;
RegCloseKey_t RealRegCloseKey;
RegQueryInfoKeyW_t RealRegQueryInfoKeyW;
// the open font-list keys: for each, the indices of the values shown (made on the first enumeration)
std::map<HKEY, std::vector<DWORD>> g_fontKeys;  // behind g_mu
std::set<HKEY> g_fontKeysOpen;

LSTATUS WINAPI HookRegOpenKeyExW(HKEY root, LPCWSTR sub, DWORD opt, REGSAM sam, PHKEY out)
{
    const LSTATUS r = RealRegOpenKeyExW(root, sub, opt, sam, out);
    if (r == ERROR_SUCCESS && sub && out) {
        const std::wstring s = Lower(sub);
        const std::wstring tail = L"\\windows nt\\currentversion\\fonts";
        if (s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0) {
            std::lock_guard<std::mutex> lk(g_mu);
            g_fontKeysOpen.insert(*out);
            g_fontKeys.erase(*out);
        }
    }
    return r;
}

LSTATUS WINAPI HookRegCloseKey(HKEY k)
{
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_fontKeysOpen.erase(k);
        g_fontKeys.erase(k);
    }
    return RealRegCloseKey(k);
}

// the shown values of a font key (registry index of each)
const std::vector<DWORD>* Shown(HKEY k)
{
    std::lock_guard<std::mutex> lk(g_mu);
    if (!g_fontKeysOpen.count(k)) return nullptr;
    auto it = g_fontKeys.find(k);
    if (it != g_fontKeys.end()) return &it->second;
    std::vector<DWORD> shown;
    for (DWORD i = 0;; i++) {
        wchar_t name[512];
        DWORD n = _countof(name);
        BYTE data[1024];
        DWORD dn = sizeof(data), type = 0;
        const LSTATUS r = RealRegEnumValueW(k, i, name, &n, nullptr, &type, data, &dn);
        if (r == ERROR_NO_MORE_ITEMS) break;
        if (r != ERROR_SUCCESS && r != ERROR_MORE_DATA) break;
        std::wstring file = type == REG_SZ ? std::wstring((const wchar_t*)data, dn / sizeof(wchar_t)) : L"";
        g_regSeen++;
        Touch();
        if (Allowed(name) || (!file.empty() && Allowed(file))) shown.push_back(i);
        else g_regHidden++;
    }
    return &(g_fontKeys[k] = shown);
}

LSTATUS WINAPI HookRegEnumValueW(HKEY k, DWORD i, LPWSTR name, LPDWORD n, LPDWORD res, LPDWORD type, LPBYTE data, LPDWORD dn)
{
    const std::vector<DWORD>* shown = g_mode == Mode::Filter ? Shown(k) : nullptr;
    if (!shown) {
        if (g_mode == Mode::Log && i == 0) {
            std::lock_guard<std::mutex> lk(g_mu);
            if (g_fontKeysOpen.count(k)) Log(L"registry font list enumerated");
        }
        return RealRegEnumValueW(k, i, name, n, res, type, data, dn);
    }
    if (i >= shown->size()) return ERROR_NO_MORE_ITEMS;
    return RealRegEnumValueW(k, (*shown)[i], name, n, res, type, data, dn);
}

LSTATUS WINAPI HookRegQueryInfoKeyW(HKEY k, LPWSTR cls, LPDWORD cc, LPDWORD r, LPDWORD subs, LPDWORD maxSub, LPDWORD maxCls,
                                    LPDWORD values, LPDWORD maxName, LPDWORD maxData, LPDWORD sd, PFILETIME ft)
{
    const LSTATUS s = RealRegQueryInfoKeyW(k, cls, cc, r, subs, maxSub, maxCls, values, maxName, maxData, sd, ft);
    if (s == ERROR_SUCCESS && values && g_mode == Mode::Filter)
        if (const std::vector<DWORD>* shown = Shown(k)) *values = (DWORD)shown->size();
    return s;
}

// ---- patching the import tables ----
struct Hook {
    const char* name;
    void* hook;
    void** real;
};
Hook g_hooks[] = {
    {"FindFirstFileW", (void*)HookFindFirstFileW, (void**)&RealFindFirstFileW},
    {"FindFirstFileExW", (void*)HookFindFirstFileExW, (void**)&RealFindFirstFileExW},
    {"FindNextFileW", (void*)HookFindNextFileW, (void**)&RealFindNextFileW},
    {"FindClose", (void*)HookFindClose, (void**)&RealFindClose},
    {"RegOpenKeyExW", (void*)HookRegOpenKeyExW, (void**)&RealRegOpenKeyExW},
    {"RegEnumValueW", (void*)HookRegEnumValueW, (void**)&RealRegEnumValueW},
    {"RegCloseKey", (void*)HookRegCloseKey, (void**)&RealRegCloseKey},
    {"RegQueryInfoKeyW", (void*)HookRegQueryInfoKeyW, (void**)&RealRegQueryInfoKeyW},
    {"CreateFileW", (void*)HookCreateFileW, (void**)&RealCreateFileW},
    {"EnumFontFamiliesExW", (void*)HookEnumFontFamiliesExW, (void**)&RealEnumFontFamiliesExW},
};
HMODULE g_self = nullptr;

// the modules that implement these functions: never patched (kernel32's and advapi32's exports go through their own
// import tables to kernelbase, so patching them made every call come back to the hook: AE never started, 11/30)
bool System(HMODULE m)
{
    for (const wchar_t* n : {L"kernel32.dll", L"kernelbase.dll", L"advapi32.dll", L"ntdll.dll", L"sechost.dll", L"gdi32.dll", L"gdi32full.dll"})
        if (GetModuleHandleW(n) == m) return true;
    return false;
}

int PatchModule(HMODULE m)
{
    if (!m || m == g_self || System(m)) return 0;
    auto* base = (BYTE*)m;
    auto* dos = (IMAGE_DOS_HEADER*)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    auto* nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return 0;
    int patched = 0;
    for (auto* d = (IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress); d->Name; d++) {
        if (!d->OriginalFirstThunk) continue;
        auto* names = (IMAGE_THUNK_DATA*)(base + d->OriginalFirstThunk);
        auto* addrs = (IMAGE_THUNK_DATA*)(base + d->FirstThunk);
        for (; names->u1.AddressOfData; names++, addrs++) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            const char* fn = (const char*)((IMAGE_IMPORT_BY_NAME*)(base + names->u1.AddressOfData))->Name;
            for (Hook& h : g_hooks) {
                if (strcmp(fn, h.name) != 0 || (void*)addrs->u1.Function == h.hook) continue;
                DWORD old = 0;
                if (VirtualProtect(&addrs->u1.Function, sizeof(void*), PAGE_READWRITE, &old)) {
                    addrs->u1.Function = (ULONG_PTR)h.hook;
                    VirtualProtect(&addrs->u1.Function, sizeof(void*), old, &old);
                    patched++;
                }
            }
        }
    }
    return patched;
}

int PatchAll()
{
    int n = 0, mods = 0;
    HMODULE ms[2048];
    DWORD need = 0;
    using EnumMods = BOOL(WINAPI*)(HANDLE, HMODULE*, DWORD, LPDWORD);
    auto en = (EnumMods)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "K32EnumProcessModules");
    if (en && en(GetCurrentProcess(), ms, sizeof(ms), &need))
        for (DWORD i = 0; i < need / sizeof(HMODULE) && i < 2048; i++) n += PatchModule(ms[i]), mods++;
    Log(L"patched %d import(s) in %d module(s)", n, mods);
    return n;
}

// a module loaded later is patched before its code runs
struct LdrDllNotificationData {
    ULONG Flags;
    PCUNICODE_STRING FullDllName;
    PCUNICODE_STRING BaseDllName;
    PVOID DllBase;
    ULONG SizeOfImage;
};
using LdrRegister_t = NTSTATUS(NTAPI*)(ULONG, void(CALLBACK*)(ULONG, const LdrDllNotificationData*, PVOID), PVOID, PVOID*);
void CALLBACK OnDll(ULONG reason, const LdrDllNotificationData* d, PVOID)
{
    if (reason != 1 || !d) return;  // 1: loaded
    const int n = PatchModule((HMODULE)d->DllBase);
    // in log mode every module's load is logged with its time (what AE's start waits for: 11/30)
    if (d->FullDllName && (n || g_mode == Mode::Log))
        Log(L"load %.*ls (%d import(s) patched)", (int)(d->FullDllName->Length / 2), d->FullDllName->Buffer, n);
}

// ---- what AE's main thread is doing (FUCHIDORY_AE_SAMPLE=1: its stack every 0.5 s, module!export+offset) ----
std::wstring Where(DWORD64 pc)
{
    HMODULE m = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)pc, &m) || !m)
        return L"?";
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(m, path, MAX_PATH);
    const wchar_t* name = wcsrchr(path, L'\\') ? wcsrchr(path, L'\\') + 1 : path;
    // the nearest export below pc
    auto* base = (BYTE*)m;
    auto* nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    const char* best = nullptr;
    DWORD bestRva = 0;
    const DWORD rva = (DWORD)(pc - (DWORD64)base);
    if (dir.VirtualAddress) {
        auto* ex = (IMAGE_EXPORT_DIRECTORY*)(base + dir.VirtualAddress);
        auto* names = (DWORD*)(base + ex->AddressOfNames);
        auto* ords = (WORD*)(base + ex->AddressOfNameOrdinals);
        auto* funcs = (DWORD*)(base + ex->AddressOfFunctions);
        for (DWORD i = 0; i < ex->NumberOfNames; i++) {
            const DWORD f = funcs[ords[i]];
            if (f <= rva && f > bestRva) bestRva = f, best = (const char*)(base + names[i]);
        }
    }
    wchar_t b[512];
    if (best) swprintf(b, 512, L"%ls!%hs+0x%x", name, best, rva - bestRva);
    else swprintf(b, 512, L"%ls+0x%x", name, rva);
    return b;
}

DWORD MainThread()
{
    DWORD best = 0;
    ULONGLONG bestT = ~0ull;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 te{sizeof(te)};
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != GetCurrentProcessId()) continue;
        HANDLE t = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, te.th32ThreadID);
        FILETIME c, e, k, u;
        if (t && GetThreadTimes(t, &c, &e, &k, &u)) {
            const ULONGLONG ct = ((ULONGLONG)c.dwHighDateTime << 32) | c.dwLowDateTime;
            if (ct < bestT) bestT = ct, best = te.th32ThreadID;
        }
        if (t) CloseHandle(t);
    }
    CloseHandle(snap);
    return best;
}

DWORD WINAPI Sampler(LPVOID)
{
    const DWORD id = MainThread();
    HANDLE t = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, id);
    if (!t) return 0;
    Log(L"sampling the main thread %lu", id);
    for (int n = 0; n < 240; n++) {
        Sleep(500);
        // while it is stopped only addresses are taken (no allocation: it may hold the heap's lock)
        DWORD64 pcs[24] = {};
        int npc = 0;
        if (SuspendThread(t) == (DWORD)-1) break;
        CONTEXT c{};
        c.ContextFlags = CONTEXT_FULL;
        if (GetThreadContext(t, &c)) {
            for (int f = 0; f < 24 && c.Rip; f++) {
                pcs[npc++] = c.Rip;
                DWORD64 imageBase = 0;
                PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(c.Rip, &imageBase, nullptr);
                if (!fn) {  // a leaf: the return address is at rsp
                    c.Rip = *(DWORD64*)c.Rsp;
                    c.Rsp += 8;
                    continue;
                }
                PVOID handler = nullptr;
                DWORD64 frame = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, c.Rip, fn, &c, &handler, &frame, nullptr);
            }
        }
        ResumeThread(t);
        std::wstring s;
        for (int f = 0; f < npc; f++) s += L"\n      " + Where(pcs[f]);
        Log(L"main thread:%ls", s.c_str());
    }
    CloseHandle(t);
    return 0;
}

std::wstring Env(const wchar_t* name)
{
    wchar_t b[4096];
    const DWORD n = GetEnvironmentVariableW(name, b, _countof(b));
    return n && n < _countof(b) ? std::wstring(b, n) : L"";
}

DWORD WINAPI Summary(LPVOID)
{
    for (;;) {
        Sleep(5000);
        Log(L"so far: %ld font file(s) seen, %ld hidden; %ld registry font(s) seen, %ld hidden; first %.3f s, last %.3f s; "
            L"%ld GDI font(s) listed, %ld hidden; %ld font file(s) opened, %.3f .. %.3f s",
            g_seen.load(), g_hidden.load(), g_regSeen.load(), g_regHidden.load(), g_first ? (g_first - g_t0) / 1000.0 : 0,
            g_last ? (g_last - g_t0) / 1000.0 : 0, g_gdiSeen.load(), g_gdiHidden.load(), g_opened.load(),
            g_openFirst ? (g_openFirst - g_t0) / 1000.0 : 0,
            g_openLast ? (g_openLast - g_t0) / 1000.0 : 0);
    }
}

void Start()
{
    g_t0 = GetTickCount64();
    const std::wstring mode = Env(L"FUCHIDORY_AE_FONTS");
    g_logPath = Env(L"FUCHIDORY_AE_FONTS_LOG");
    if (mode.empty()) return;
    // diagnostics: FUCHIDORY_AE_FONTS_HOOKS = find | reg | none (default: both)
    const std::wstring which = Lower(Env(L"FUCHIDORY_AE_FONTS_HOOKS"));
    if (which == L"find" || which == L"none")
        for (Hook& h : g_hooks)
            if (!strncmp(h.name, "Reg", 3)) h.name = "-";
    if (which == L"reg" || which == L"none")
        for (Hook& h : g_hooks)
            if (!strncmp(h.name, "Find", 4)) h.name = "-";
    if (Lower(mode) == L"log") g_mode = Mode::Log;
    else {
        g_mode = Mode::Filter;
        if (Lower(mode) != L"none") {
            size_t a = 0;
            while (a <= mode.size()) {
                size_t b = mode.find_first_of(L";,", a);
                if (b == std::wstring::npos) b = mode.size();
                std::wstring w = Lower(mode.substr(a, b - a));
                w.erase(0, w.find_first_not_of(L' '));
                if (!w.empty()) w.erase(w.find_last_not_of(L' ') + 1);
                if (!w.empty()) g_allow.push_back(w);
                a = b + 1;
            }
        }
    }
    wchar_t win[MAX_PATH];
    GetWindowsDirectoryW(win, MAX_PATH);
    g_fontDirs.push_back(Lower(std::wstring(win) + L"\\Fonts\\"));
    const std::wstring local = Env(L"LOCALAPPDATA");
    if (!local.empty()) g_fontDirs.push_back(Lower(local + L"\\Microsoft\\Windows\\Fonts\\"));
    // the real functions: kernelbase's (kernel32's and advapi32's go through their import tables to these)
    HMODULE kb = GetModuleHandleW(L"kernelbase.dll");
    RealFindFirstFileW = (FindFirstFileW_t)GetProcAddress(kb, "FindFirstFileW");
    RealFindFirstFileExW = (FindFirstFileExW_t)GetProcAddress(kb, "FindFirstFileExW");
    RealFindNextFileW = (FindNextFileW_t)GetProcAddress(kb, "FindNextFileW");
    RealFindClose = (FindClose_t)GetProcAddress(kb, "FindClose");
    RealRegOpenKeyExW = (RegOpenKeyExW_t)GetProcAddress(kb, "RegOpenKeyExW");
    RealRegEnumValueW = (RegEnumValueW_t)GetProcAddress(kb, "RegEnumValueW");
    RealRegCloseKey = (RegCloseKey_t)GetProcAddress(kb, "RegCloseKey");
    RealRegQueryInfoKeyW = (RegQueryInfoKeyW_t)GetProcAddress(kb, "RegQueryInfoKeyW");
    RealCreateFileW = (CreateFileW_t)GetProcAddress(kb, "CreateFileW");
    // gdi32's own export (gdi32 is not patched: it is not one of the modules that import it from itself)
    RealEnumFontFamiliesExW = (EnumFontFamiliesExW_t)GetProcAddress(LoadLibraryW(L"gdi32.dll"), "EnumFontFamiliesExW");
    for (Hook& h : g_hooks)
        if (!*h.real) {
            Log(L"aefonts: %hs not found in kernelbase: nothing is hooked", h.name);
            return;
        }
    std::wstring allow;
    for (const std::wstring& a : g_allow) allow += a + L"; ";
    Log(L"aefonts: mode %ls, allowed: %ls", mode.c_str(), allow.empty() ? L"(none)" : allow.c_str());
    PatchAll();
    auto reg = (LdrRegister_t)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification");
    PVOID cookie = nullptr;
    if (reg) reg(0, OnDll, nullptr, &cookie);
    CreateThread(nullptr, 0, Summary, nullptr, 0, nullptr);
    if (!Env(L"FUCHIDORY_AE_SAMPLE").empty()) CreateThread(nullptr, 0, Sampler, nullptr, 0, nullptr);
}

}  // namespace

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = h;
        DisableThreadLibraryCalls(h);
        HMODULE pin = nullptr;  // never unloaded: the patched tables point here
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCWSTR)&DllMain, &pin);
        Start();
    }
    return TRUE;
}
