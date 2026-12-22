// Printer driver backup / restore tool (Win32, GDI+)
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define NOMINMAX
#include <windows.h>
#include <winspool.h>
#include <sddl.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <commctrl.h>
#include <commdlg.h>
#include <xmllite.h>
#include <map>
#pragma comment(lib, "xmllite.lib")
#pragma comment(lib, "comdlg32.lib")
#include <process.h>
#include <stdio.h>
#include <stdarg.h>
#include <algorithm>
#include <string>
#include <vector>
using std::min;
using std::max;
#include <gdiplus.h>
#include "resource.h"

#pragma comment(lib, "winspool.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

typedef std::wstring ws;

#define WM_APP_LOG   (WM_APP + 1)
#define WM_APP_DONE  (WM_APP + 2)

enum Kind { K_PHYS = 0, K_VIRT = 1, K_NET = 2 };

struct PrinterInfo {
    ws name, driver, port, shareName;
    DWORD attrs = 0;
    Kind kind = K_PHYS;
};

struct DrvVal { DWORD type = 0; ws name, hex; };   // one PrinterDriverData value (hex text)

struct RestoreItem {
    ws dir, name, driver, port, ip, unc, inf, shareName, location, comment, sddl, time;
    ws attrs, priority, defPriority, startTime, untilTime, sepFile, procName, datatype, params;
    std::vector<std::pair<ws, ws>> portReg;   // TCP/IP port registry values: name -> "dword:N" / "sz:text"
    ws devHex;                                // default DEVMODE as hex
    std::vector<DrvVal> drvData;              // PrinterDriverData values
    Kind kind = K_PHYS;
    bool shared = false;
};

struct Job {
    HWND hwnd = NULL;
    bool restore = false;
    ws root;
    bool brm = false;      // backup: also export Print Management file
    ws brmFile;            // restore: .printerExport to import
    std::vector<PrinterInfo> printers;
    std::vector<RestoreItem> items;
};

struct BtnData { bool hover = false; };

// ---------- globals ----------
static HINSTANCE g_inst;
static HWND g_hwnd, g_tab, g_lvB, g_lvR, g_log, g_path, g_hint, g_title, g_pathLbl;
static HWND g_btn[9], g_chkBrm;
static const int g_btnIds[9] = { IDC_BTN_SELALL, IDC_BTN_DESEL, IDC_BTN_REFRESH, IDC_BTN_BROWSE,
                                 IDC_BTN_BACKUP, IDC_BTN_RESTORE, IDC_BTN_CLEAR, IDC_BTN_BRMIMP, IDC_BTN_SAVE };
static HFONT g_font, g_fontTitle;
static int g_curTab = 0;
static ws g_dirB, g_dirR;
static bool g_busy = false;
static std::vector<PrinterInfo> g_printers;
static std::vector<RestoreItem> g_restore;
static Gdiplus::Image* g_logo = NULL;
static IStream* g_logoStream = NULL;
static int g_logoW = 0;

// ---------- helpers ----------
static ws Fmt(const wchar_t* f, ...) {
    va_list a;
    va_start(a, f);
    int n = _vscwprintf(f, a);
    va_end(a);
    if (n < 0) return L"";
    std::vector<wchar_t> b((size_t)n + 1);
    va_start(a, f);
    vswprintf_s(b.data(), b.size(), f, a);
    va_end(a);
    return ws(b.data());
}

static ws S(const wchar_t* p) { return p ? ws(p) : ws(); }

static ws Lower(ws s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}

static ws Trim(const ws& s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == ws::npos) return L"";
    size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}

static ws NowStr() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    return Fmt(L"%04d-%02d-%02d %02d:%02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
}

static ws GetText(HWND h) {
    int n = GetWindowTextLengthW(h);
    std::vector<wchar_t> b((size_t)n + 2);
    GetWindowTextW(h, b.data(), n + 1);
    return ws(b.data());
}

static ws SanitizeName(const ws& n) {
    ws r = n;
    for (auto& c : r) {
        if (wcschr(L"\\/:*?\"<>|", c) || c < 32) c = L'_';
    }
    while (!r.empty() && (r.back() == L' ' || r.back() == L'.')) r.pop_back();
    if (r.empty()) r = L"printer";
    return r;
}

static const wchar_t* KindText(Kind k) {
    return k == K_VIRT ? L"虛擬印表機" : (k == K_NET ? L"網路共用" : L"實體印表機");
}

static const wchar_t* KindToken(Kind k) {
    return k == K_VIRT ? L"Virtual" : (k == K_NET ? L"Network" : L"Physical");
}

static Kind TokenToKind(const ws& t) {
    ws l = Lower(t);
    if (l == L"virtual") return K_VIRT;
    if (l == L"network") return K_NET;
    return K_PHYS;
}

static Kind Classify(const ws& name, const ws& driver, DWORD attrs) {
    static const wchar_t* virt[] = { L"fineprint", L"pdffactory", L"power pdf", L"right pdf",
                                     L"microsoft print to pdf", L"onenote", L"xps" };
    ws hay = Lower(name + L"|" + driver);
    for (auto v : virt)
        if (hay.find(v) != ws::npos) return K_VIRT;
    if ((attrs & PRINTER_ATTRIBUTE_NETWORK) || name.compare(0, 2, L"\\\\") == 0) return K_NET;
    return K_PHYS;
}

// ---------- logging ----------
static void PostLog(HWND h, const ws& s) {
    PostMessageW(h, WM_APP_LOG, 0, (LPARAM) new ws(s));
}

// folder for log / settings: the exe folder, or its parent when the exe runs from "build"
static ws DataDir() {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    PathRemoveFileSpecW(exe);
    if (_wcsicmp(PathFindFileNameW(exe), L"build") == 0) PathRemoveFileSpecW(exe);
    return ws(exe);
}

static void WriteLogFile(const ws& line) {
    ws path = DataDir() + L"\\printer_backup.log";
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER sz;
    DWORD w;
    if (GetFileSizeEx(h, &sz) && sz.QuadPart == 0) {
        const BYTE bom[3] = { 0xEF, 0xBB, 0xBF };
        WriteFile(h, bom, 3, &w, NULL);
    }
    int n = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), NULL, 0, NULL, NULL);
    if (n > 0) {
        std::string u((size_t)n, '\0');
        WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), &u[0], n, NULL, NULL);
        WriteFile(h, u.data(), (DWORD)u.size(), &w, NULL);
    }
    CloseHandle(h);
}

static void AppendLog(const ws& s) {
    ws line = L"[" + NowStr() + L"] " + s + L"\r\n";
    int len = GetWindowTextLengthW(g_log);
    SendMessageW(g_log, EM_SETSEL, len, len);
    SendMessageW(g_log, EM_REPLACESEL, FALSE, (LPARAM)line.c_str());
    SendMessageW(g_log, EM_SCROLLCARET, 0, 0);
    WriteLogFile(line);
}

// ---------- process helper ----------
static bool RunHidden(const ws& cmd, DWORD& exitCode) {
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = {};
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    if (!CreateProcessW(NULL, buf.data(), NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        exitCode = GetLastError();
        return false;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

static ws SysPath(const wchar_t* rel) {
    wchar_t d[MAX_PATH];
    GetSystemDirectoryW(d, MAX_PATH);
    return ws(d) + L"\\" + rel;
}

static ws PnpUtilCmd(const ws& args) { return L"\"" + SysPath(L"pnputil.exe") + L"\" " + args; }

// ---------- printer helpers ----------
static HANDLE OpenPrinterRead(const ws& name) {
    HANDLE h = NULL;
    PRINTER_DEFAULTSW pd = { NULL, NULL, PRINTER_READ };
    if (OpenPrinterW((LPWSTR)name.c_str(), &h, &pd)) return h;
    if (OpenPrinterW((LPWSTR)name.c_str(), &h, NULL)) return h;
    return NULL;
}

static bool GetPrinterBuf(HANDLE h, DWORD level, std::vector<BYTE>& buf) {
    DWORD need = 0;
    GetPrinterW(h, level, NULL, 0, &need);
    if (!need) return false;
    buf.assign(need, 0);
    return GetPrinterW(h, level, buf.data(), need, &need) != FALSE;
}

static bool GetDriverBuf(HANDLE h, DWORD level, std::vector<BYTE>& buf) {
    DWORD need = 0;
    GetPrinterDriverW(h, NULL, level, NULL, 0, &need);
    if (!need) return false;
    buf.assign(need, 0);
    return GetPrinterDriverW(h, NULL, level, buf.data(), need, &need) != FALSE;
}

static ws SdToSddl(PSECURITY_DESCRIPTOR sd) {
    ws r;
    if (!sd) return r;
    LPWSTR s = NULL;
    if (ConvertSecurityDescriptorToStringSecurityDescriptorW(sd, SDDL_REVISION_1, DACL_SECURITY_INFORMATION, &s, NULL)) {
        r = s;
        LocalFree(s);
    }
    return r;
}

static ws ReadPortHost(const ws& port) {
    ws key = L"SYSTEM\\CurrentControlSet\\Control\\Print\\Monitors\\Standard TCP/IP Port\\Ports\\" + port;
    HKEY hk;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hk) != ERROR_SUCCESS) return L"";
    ws r;
    const wchar_t* names[] = { L"HostName", L"IPAddress" };
    for (auto n : names) {
        DWORD type = 0, sz = 0;
        if (RegQueryValueExW(hk, n, NULL, &type, NULL, &sz) == ERROR_SUCCESS && type == REG_SZ && sz >= 2) {
            std::vector<wchar_t> b(sz / 2 + 2, 0);
            DWORD sz2 = sz;
            if (RegQueryValueExW(hk, n, NULL, &type, (LPBYTE)b.data(), &sz2) == ERROR_SUCCESS) {
                r = Trim(b.data());
                if (!r.empty()) break;
            }
        }
    }
    RegCloseKey(hk);
    return r;
}

static bool PortExists(const ws& name) {
    DWORD need = 0, cnt = 0;
    EnumPortsW(NULL, 1, NULL, 0, &need, &cnt);
    if (!need) return false;
    std::vector<BYTE> b(need);
    if (!EnumPortsW(NULL, 1, b.data(), need, &need, &cnt)) return false;
    PORT_INFO_1W* p = (PORT_INFO_1W*)b.data();
    for (DWORD i = 0; i < cnt; i++)
        if (p[i].pName && _wcsicmp(p[i].pName, name.c_str()) == 0) return true;
    return false;
}

static bool DriverInstalled(const ws& name) {
    DWORD need = 0, cnt = 0;
    EnumPrinterDriversW(NULL, NULL, 2, NULL, 0, &need, &cnt);
    if (!need) return false;
    std::vector<BYTE> b(need);
    if (!EnumPrinterDriversW(NULL, NULL, 2, b.data(), need, &need, &cnt)) return false;
    DRIVER_INFO_2W* d = (DRIVER_INFO_2W*)b.data();
    for (DWORD i = 0; i < cnt; i++)
        if (d[i].pName && _wcsicmp(d[i].pName, name.c_str()) == 0) return true;
    return false;
}

static bool PrinterExists(const ws& name) {
    HANDLE h = NULL;
    if (OpenPrinterW((LPWSTR)name.c_str(), &h, NULL)) {
        ClosePrinter(h);
        return true;
    }
    return false;
}

// ---------- extra settings: port registry, DEVMODE, driver data ----------
static const wchar_t* kTcpPortsKey = L"SYSTEM\\CurrentControlSet\\Control\\Print\\Monitors\\Standard TCP/IP Port\\Ports\\";

static ws Hex(const BYTE* p, DWORD n) {
    static const wchar_t* d = L"0123456789ABCDEF";
    ws r;
    r.reserve((size_t)n * 2);
    for (DWORD i = 0; i < n; i++) { r += d[p[i] >> 4]; r += d[p[i] & 15]; }
    return r;
}

static bool HexDecode(const ws& s, std::vector<BYTE>& out) {
    out.clear();
    if (s.size() % 2) return false;
    auto v = [](wchar_t c) -> int {
        if (c >= L'0' && c <= L'9') return c - L'0';
        if (c >= L'A' && c <= L'F') return c - L'A' + 10;
        if (c >= L'a' && c <= L'f') return c - L'a' + 10;
        return -1;
    };
    for (size_t i = 0; i < s.size(); i += 2) {
        int a = v(s[i]), b = v(s[i + 1]);
        if (a < 0 || b < 0) return false;
        out.push_back((BYTE)(a * 16 + b));
    }
    return true;
}

static bool WriteBytes(const ws& path, const void* d, DWORD n) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0;
    BOOL ok = WriteFile(h, d, n, &w, NULL);
    CloseHandle(h);
    return ok && w == n;
}

static bool ReadBytes(const ws& path, std::vector<BYTE>& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD sz = GetFileSize(h, NULL), r = 0;
    out.assign(sz, 0);
    BOOL ok = sz == 0 ? TRUE : ReadFile(h, out.data(), sz, &r, NULL);
    CloseHandle(h);
    return ok && r == sz;
}

// collect all values (REG_SZ / REG_DWORD) of the TCP/IP port key
static void CollectPortRegistry(const ws& port, std::vector<std::pair<ws, ws>>& out) {
    ws key = ws(kTcpPortsKey) + port;
    HKEY hk;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hk) != ERROR_SUCCESS) return;
    for (DWORD i = 0;; i++) {
        wchar_t nm[256];
        DWORD nl = 256, type = 0, sz = 0;
        LONG r = RegEnumValueW(hk, i, nm, &nl, NULL, &type, NULL, &sz);
        if (r == ERROR_NO_MORE_ITEMS) break;
        if (r != ERROR_SUCCESS) continue;
        std::vector<BYTE> b(sz + 4, 0);
        DWORD sz2 = sz;
        if (RegQueryValueExW(hk, nm, NULL, &type, b.data(), &sz2) != ERROR_SUCCESS) continue;
        if (type == REG_DWORD && sz2 >= 4) out.push_back({ nm, L"dword:" + std::to_wstring(*(DWORD*)b.data()) });
        else if (type == REG_SZ) out.push_back({ nm, L"sz:" + ws((wchar_t*)b.data()) });
    }
    RegCloseKey(hk);
}

static std::vector<std::pair<ws, ws>> IniSection(const ws& path, const wchar_t* sec) {
    std::vector<wchar_t> b(65536, 0);
    GetPrivateProfileSectionW(sec, b.data(), (DWORD)b.size(), path.c_str());
    std::vector<std::pair<ws, ws>> r;
    for (const wchar_t* p = b.data(); *p; p += wcslen(p) + 1) {
        ws line = p;
        size_t e = line.find(L'=');
        if (e == ws::npos || e == 0) continue;
        r.push_back({ line.substr(0, e), line.substr(e + 1) });
    }
    return r;
}

static ws PortRegGet(const RestoreItem& it, const wchar_t* k) {
    for (auto& kv : it.portReg)
        if (_wcsicmp(kv.first.c_str(), k) == 0) return kv.second.compare(0, 3, L"sz:") == 0 ? kv.second.substr(3) : kv.second;
    return L"";
}

static DWORD PortRegDword(const RestoreItem& it, const wchar_t* k, DWORD def) {
    for (auto& kv : it.portReg)
        if (_wcsicmp(kv.first.c_str(), k) == 0 && kv.second.compare(0, 6, L"dword:") == 0)
            return (DWORD)wcstoul(kv.second.c_str() + 6, NULL, 10);
    return def;
}

static int ApplyPortRegistry(const RestoreItem& it) {
    ws key = ws(kTcpPortsKey) + it.port;
    HKEY hk;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, key.c_str(), 0, NULL, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, NULL, &hk, NULL) != ERROR_SUCCESS) return -1;
    int n = 0;
    for (auto& kv : it.portReg) {
        if (kv.second.compare(0, 6, L"dword:") == 0) {
            DWORD v = (DWORD)wcstoul(kv.second.c_str() + 6, NULL, 10);
            if (RegSetValueExW(hk, kv.first.c_str(), 0, REG_DWORD, (const BYTE*)&v, sizeof(v)) == ERROR_SUCCESS) n++;
        } else if (kv.second.compare(0, 3, L"sz:") == 0) {
            ws v = kv.second.substr(3);
            if (RegSetValueExW(hk, kv.first.c_str(), 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS) n++;
        }
    }
    RegCloseKey(hk);
    return n;
}

// default printing preferences (global DEVMODE) as hex text
static ws GetDevModeHex(HANDLE h) {
    std::vector<BYTE> b, b2;
    DEVMODEW* dm = NULL;
    if (GetPrinterBuf(h, 8, b)) dm = ((PRINTER_INFO_8W*)b.data())->pDevMode;
    if (!dm && GetPrinterBuf(h, 2, b2)) dm = ((PRINTER_INFO_2W*)b2.data())->pDevMode;
    if (!dm) return L"";
    return Hex((const BYTE*)dm, (DWORD)dm->dmSize + dm->dmDriverExtra);
}

static void ApplyDevMode(HWND hw, const ws& name, const ws& hex) {
    if (hex.empty()) return;
    std::vector<BYTE> d;
    if (!HexDecode(hex, d) || d.size() < 68) {
        PostLog(hw, L"[警告] DEVMODE 資料無法解析，略過列印喜好設定");
        return;
    }
    DEVMODEW* dm = (DEVMODEW*)d.data();
    if (d.size() < (size_t)dm->dmSize + dm->dmDriverExtra) {
        PostLog(hw, L"[警告] DEVMODE 大小不符，略過列印喜好設定");
        return;
    }
    PRINTER_DEFAULTSW pd = { NULL, NULL, PRINTER_ALL_ACCESS };
    HANDLE h = NULL;
    if (!OpenPrinterW((LPWSTR)name.c_str(), &h, &pd)) {
        PostLog(hw, Fmt(L"[警告] 開啟印表機以還原列印喜好設定失敗 (錯誤碼 %lu)", GetLastError()));
        return;
    }
    PRINTER_INFO_8W p8 = {};
    p8.pDevMode = dm;
    BOOL r = SetPrinterW(h, 8, (LPBYTE)&p8, 0);
    DWORD err = GetLastError();
    if (!r) {
        std::vector<BYTE> b;
        if (GetPrinterBuf(h, 2, b)) {
            PRINTER_INFO_2W* i = (PRINTER_INFO_2W*)b.data();
            i->pDevMode = dm;
            i->pSecurityDescriptor = NULL;
            r = SetPrinterW(h, 2, (LPBYTE)i, 0);
            err = GetLastError();
        }
    }
    ClosePrinter(h);
    if (r) PostLog(hw, L"已還原預設列印喜好設定 (DEVMODE)");
    else PostLog(hw, Fmt(L"[警告] 還原列印喜好設定失敗 (錯誤碼 %lu)", err));
}

// installable options etc. stored in PrinterDriverData
static int GetDriverData(HANDLE h, std::vector<DrvVal>& out) {
    DWORD need = 0, cnt = 0;
    DWORD r = EnumPrinterDataExW(h, L"PrinterDriverData", NULL, 0, &need, &cnt);
    if (r != ERROR_MORE_DATA && r != ERROR_SUCCESS) return -1;
    if (!need) return 0;
    std::vector<BYTE> b(need);
    r = EnumPrinterDataExW(h, L"PrinterDriverData", b.data(), need, &need, &cnt);
    if (r != ERROR_SUCCESS) return -1;
    PRINTER_ENUM_VALUESW* v = (PRINTER_ENUM_VALUESW*)b.data();
    for (DWORD i = 0; i < cnt; i++) {
        DrvVal dv;
        dv.type = v[i].dwType;
        dv.name = v[i].pValueName ? v[i].pValueName : L"";
        dv.hex = Hex(v[i].pData, v[i].cbData);
        out.push_back(dv);
    }
    return (int)cnt;
}

static void ApplyDriverData(HWND hw, const ws& name, const std::vector<DrvVal>& vals) {
    if (vals.empty()) return;
    PRINTER_DEFAULTSW pd = { NULL, NULL, PRINTER_ALL_ACCESS };
    HANDLE h = NULL;
    if (!OpenPrinterW((LPWSTR)name.c_str(), &h, &pd)) {
        PostLog(hw, Fmt(L"[警告] 開啟印表機以還原裝置設定失敗 (錯誤碼 %lu)", GetLastError()));
        return;
    }
    int okc = 0, bad = 0;
    for (auto& v : vals) {
        std::vector<BYTE> data;
        if (!HexDecode(v.hex, data)) { bad++; continue; }
        BYTE dummy = 0;
        DWORD r = SetPrinterDataExW(h, L"PrinterDriverData", v.name.c_str(), v.type, data.empty() ? &dummy : data.data(), (DWORD)data.size());
        if (r == ERROR_SUCCESS) okc++; else bad++;
    }
    ClosePrinter(h);
    PostLog(hw, Fmt(L"已還原裝置設定 (PrinterDriverData)：成功 %d 項，失敗 %d 項", okc, bad));
}

// ---------- settings xml (printer_meta.xml) ----------
static ws XmlEsc(const ws& s) {
    ws r;
    for (wchar_t c : s) {
        switch (c) {
        case L'&': r += L"&amp;"; break;
        case L'<': r += L"&lt;"; break;
        case L'>': r += L"&gt;"; break;
        case L'"': r += L"&quot;"; break;
        default:
            if (c >= 0x20 || c == L'\t' || c == L'\n' || c == L'\r') r += c;
        }
    }
    return r;
}

static ws PrinterXmlBlock(const std::vector<std::pair<ws, ws>>& kv, const std::vector<std::pair<ws, ws>>& portReg,
                          const ws& devHex, const std::vector<DrvVal>& drv) {
    ws x = L"  <Printer>\r\n";
    for (auto& e : kv) x += L"    <" + e.first + L">" + XmlEsc(e.second) + L"</" + e.first + L">\r\n";
    x += L"    <Port>\r\n";
    for (auto& e : portReg) {
        size_t c = e.second.find(L':');
        x += L"      <Value Name=\"" + XmlEsc(e.first) + L"\" Type=\"" + e.second.substr(0, c) + L"\">" + XmlEsc(e.second.substr(c + 1)) + L"</Value>\r\n";
    }
    x += L"    </Port>\r\n    <DevMode>" + devHex + L"</DevMode>\r\n    <DriverData>\r\n";
    for (auto& d : drv)
        x += L"      <Value Name=\"" + XmlEsc(d.name) + L"\" Type=\"" + std::to_wstring(d.type) + L"\">" + d.hex + L"</Value>\r\n";
    x += L"    </DriverData>\r\n  </Printer>\r\n";
    return x;
}

static bool WriteUtf8(const ws& path, const ws& x) {
    int n = WideCharToMultiByte(CP_UTF8, 0, x.c_str(), (int)x.size(), NULL, 0, NULL, NULL);
    std::string u(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, x.c_str(), (int)x.size(), &u[0], n, NULL, NULL);
    return WriteBytes(path, u.data(), (DWORD)u.size());
}

static bool WriteMetaXml(const ws& path, const std::vector<std::pair<ws, ws>>& kv, const std::vector<std::pair<ws, ws>>& portReg,
                         const ws& devHex, const std::vector<DrvVal>& drv) {
    ws x = L"<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n<PrinterBackup Version=\"1\">\r\n" + PrinterXmlBlock(kv, portReg, devHex, drv) +
           L"</PrinterBackup>\r\n";
    return WriteUtf8(path, x);
}

static bool LoadMetaXml(const ws& path, std::map<ws, ws>& kv, RestoreItem& it) {
    IStream* stm = NULL;
    if (FAILED(SHCreateStreamOnFileW(path.c_str(), STGM_READ, &stm))) return false;
    IXmlReader* rd = NULL;
    if (FAILED(CreateXmlReader(__uuidof(IXmlReader), (void**)&rd, NULL))) { stm->Release(); return false; }
    rd->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit);
    rd->SetInput(stm);
    std::vector<ws> st;
    ws text, aName, aType;
    auto finish = [&]() {
        if (st.size() == 3) {
            if (st[2] == L"DevMode") it.devHex = Trim(text);
            else kv[st[2]] = text;
        } else if (st.size() == 4 && st[2] == L"Port") {
            it.portReg.push_back({ aName, aType + L":" + text });
        } else if (st.size() == 4 && st[2] == L"DriverData") {
            DrvVal v;
            v.type = (DWORD)wcstoul(aType.c_str(), NULL, 10);
            v.name = aName;
            v.hex = Trim(text);
            it.drvData.push_back(v);
        }
    };
    XmlNodeType nt;
    HRESULT hr;
    while ((hr = rd->Read(&nt)) == S_OK) {
        if (nt == XmlNodeType_Element) {
            const wchar_t* ln = NULL;
            rd->GetLocalName(&ln, NULL);
            st.push_back(ln ? ln : L"");
            text.clear(); aName.clear(); aType.clear();
            if (rd->MoveToFirstAttribute() == S_OK) {
                do {
                    const wchar_t *an = NULL, *av = NULL;
                    rd->GetLocalName(&an, NULL);
                    rd->GetValue(&av, NULL);
                    if (an && av) {
                        if (wcscmp(an, L"Name") == 0) aName = av;
                        else if (wcscmp(an, L"Type") == 0) aType = av;
                    }
                } while (rd->MoveToNextAttribute() == S_OK);
                rd->MoveToElement();
            }
            if (rd->IsEmptyElement()) { finish(); st.pop_back(); text.clear(); }
        } else if (nt == XmlNodeType_Text || nt == XmlNodeType_CDATA) {
            const wchar_t* v = NULL;
            rd->GetValue(&v, NULL);
            if (v) text += v;
        } else if (nt == XmlNodeType_EndElement) {
            finish();
            if (!st.empty()) st.pop_back();
            text.clear();
        }
    }
    rd->Release();
    stm->Release();
    return hr == S_FALSE && !kv.empty();
}

// ---------- meta ini ----------
static bool InitIni(const ws& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    const wchar_t* init = L"\xFEFF[Printer]\r\n";
    DWORD w;
    WriteFile(h, init, (DWORD)(wcslen(init) * sizeof(wchar_t)), &w, NULL);
    CloseHandle(h);
    return true;
}

static ws IniGet(const ws& path, const wchar_t* key) {
    std::vector<wchar_t> b(32768, 0);
    GetPrivateProfileStringW(L"Printer", key, L"", b.data(), (DWORD)b.size(), path.c_str());
    return ws(b.data());
}

// ---------- backup ----------
struct PMeta {
    ws ip, unc, inf, share, loc, cmt, sddl, attrs, prio, defprio, stime, utime, sep, proc, dtype, params, devHex;
    std::vector<DrvVal> drv;
    bool shared = false;
};

// read all settings of one printer from the spooler
static void CollectMeta(HWND hw, const PrinterInfo& p, PMeta& m) {
    ws &ip = m.ip, &unc = m.unc, &inf = m.inf, &share = m.share, &loc = m.loc, &cmt = m.cmt, &sddl = m.sddl;
    ws &attrs = m.attrs, &prio = m.prio, &defprio = m.defprio, &stime = m.stime, &utime = m.utime, &sep = m.sep;
    ws &proc = m.proc, &dtype = m.dtype, &params = m.params, &devHex = m.devHex;
    std::vector<DrvVal>& drv = m.drv;
    bool& shared = m.shared;
    if (p.kind == K_NET) {
        unc = p.name;
    } else {
        HANDLE h = OpenPrinterRead(p.name);
        if (!h) {
            PostLog(hw, Fmt(L"[警告] OpenPrinter 失敗 (錯誤碼 %lu)，僅備份基本資訊", GetLastError()));
        } else {
            std::vector<BYTE> b;
            if (GetPrinterBuf(h, 2, b)) {
                PRINTER_INFO_2W* i = (PRINTER_INFO_2W*)b.data();
                loc = S(i->pLocation);
                cmt = S(i->pComment);
                attrs = std::to_wstring(i->Attributes);
                prio = std::to_wstring(i->Priority);
                defprio = std::to_wstring(i->DefaultPriority);
                stime = std::to_wstring(i->StartTime);
                utime = std::to_wstring(i->UntilTime);
                sep = S(i->pSepFile);
                proc = S(i->pPrintProcessor);
                dtype = S(i->pDatatype);
                params = S(i->pParameters);
                if (i->Attributes & PRINTER_ATTRIBUTE_SHARED) {
                    shared = true;
                    share = S(i->pShareName);
                    sddl = SdToSddl(i->pSecurityDescriptor);
                    PostLog(hw, Fmt(L"共用印表機：共用名稱=%s，SDDL %s", share.c_str(), sddl.empty() ? L"取得失敗" : L"已取得"));
                }
            } else {
                PostLog(hw, Fmt(L"[警告] GetPrinter 失敗 (錯誤碼 %lu)", GetLastError()));
            }
            if (p.kind == K_PHYS) {
                std::vector<BYTE> d;
                if (GetDriverBuf(h, 8, d)) {
                    DRIVER_INFO_8W* di = (DRIVER_INFO_8W*)d.data();
                    inf = S(di->pszInfPath);
                } else {
                    PostLog(hw, Fmt(L"[警告] GetPrinterDriver 失敗 (錯誤碼 %lu)", GetLastError()));
                }
            }
            devHex = GetDevModeHex(h);
            if (!devHex.empty()) PostLog(hw, L"已備份預設列印喜好設定 (DEVMODE)");
            else PostLog(hw, L"[警告] 無法取得預設列印喜好設定 (DEVMODE)");
            int dn = GetDriverData(h, drv);
            if (dn >= 0) PostLog(hw, Fmt(L"已備份裝置設定 (PrinterDriverData)：%d 項", dn));
            else PostLog(hw, L"[警告] 無法取得裝置設定 (PrinterDriverData)");
            ClosePrinter(h);
        }
        ip = ReadPortHost(p.port);
        if (!ip.empty()) PostLog(hw, Fmt(L"TCP/IP 連接埠 %s -> %s", p.port.c_str(), ip.c_str()));
    }
}

static std::vector<std::pair<ws, ws>> MetaKv(const PrinterInfo& p, const PMeta& m) {
    return {
        { L"Type", KindToken(p.kind) },     { L"PrinterName", p.name }, { L"DriverName", p.driver },
        { L"PortName", p.port },            { L"IPAddress", m.ip },     { L"UncPath", m.unc },
        { L"InfFile", m.inf },              { L"IsShared", m.shared ? L"1" : L"0" },
        { L"ShareName", m.share },          { L"Location", m.loc },     { L"Comment", m.cmt },
        { L"SecuritySDDL", m.sddl },        { L"BackupTime", NowStr() },
        { L"Attributes", m.attrs },         { L"Priority", m.prio },    { L"DefaultPriority", m.defprio },
        { L"StartTime", m.stime },          { L"UntilTime", m.utime },  { L"SepFile", m.sep },
        { L"PrintProcessor", m.proc },      { L"Datatype", m.dtype },   { L"Parameters", m.params }
    };
}

static bool BackupOne(HWND hw, const PrinterInfo& p, const ws& root) {
    ws sub = root + L"\\" + SanitizeName(p.name);
    int rc = SHCreateDirectoryExW(NULL, sub.c_str(), NULL);
    if (rc != ERROR_SUCCESS && rc != ERROR_ALREADY_EXISTS && rc != ERROR_FILE_EXISTS) {
        PostLog(hw, Fmt(L"[失敗] 無法建立資料夾 %s (錯誤碼 %d)", sub.c_str(), rc));
        return false;
    }
    PostLog(hw, Fmt(L"開始備份：%s（%s）", p.name.c_str(), KindText(p.kind)));
    bool ok = true;
    PMeta m;
    CollectMeta(hw, p, m);
    ws &ip = m.ip, &unc = m.unc, &inf = m.inf, &share = m.share, &loc = m.loc, &cmt = m.cmt, &sddl = m.sddl;
    ws &attrs = m.attrs, &prio = m.prio, &defprio = m.defprio, &stime = m.stime, &utime = m.utime, &sep = m.sep;
    ws &proc = m.proc, &dtype = m.dtype, &params = m.params, &devHex = m.devHex;
    std::vector<DrvVal>& drv = m.drv;
    bool shared = m.shared;

    if (p.kind == K_PHYS) {
        ws fn = inf.empty() ? ws() : ws(PathFindFileNameW(inf.c_str()));
        ws lf = Lower(fn);
        if (lf.size() > 7 && lf.compare(0, 3, L"oem") == 0 && lf.compare(lf.size() - 4, 4, L".inf") == 0) {
            PostLog(hw, Fmt(L"匯出驅動程式 %s ...", fn.c_str()));
            DWORD ec = 0;
            if (RunHidden(PnpUtilCmd(L"/export-driver " + fn + L" \"" + sub + L"\""), ec)) {
                PostLog(hw, Fmt(L"pnputil /export-driver 結束碼 = %lu", ec));
                if (ec != 0) ok = false;
            } else {
                PostLog(hw, Fmt(L"[失敗] 無法執行 pnputil (錯誤碼 %lu)", ec));
                ok = false;
            }
        } else if (Lower(inf).find(L"\\driverstore\\filerepository\\") != ws::npos) {
            // INF is in the driver store: copy the whole package folder (inf, cat, dll, ...)
            wchar_t dir[MAX_PATH];
            wcsncpy_s(dir, inf.c_str(), _TRUNCATE);
            PathRemoveFileSpecW(dir);
            PostLog(hw, Fmt(L"複製驅動程式套件 %s ...", dir));
            DWORD ec = 0;
            ws cmd = L"\"" + SysPath(L"robocopy.exe") + L"\" \"" + dir + L"\" \"" + sub + L"\" /E /R:1 /W:1 /NFL /NDL /NJH /NJS /NP";
            if (RunHidden(cmd, ec)) {
                PostLog(hw, Fmt(L"robocopy 結束碼 = %lu（小於 8 為成功）", ec));
                if (ec >= 8) ok = false;
            } else {
                PostLog(hw, Fmt(L"[失敗] 無法執行 robocopy (錯誤碼 %lu)", ec));
                ok = false;
            }
        } else {
            PostLog(hw, Fmt(L"[警告] 無法匯出驅動程式（INF 路徑：%s）", inf.empty() ? L"未取得" : inf.c_str()));
        }
    } else if (p.kind == K_VIRT) {
        PostLog(hw, L"[提示] 虛擬印表機不匯出驅動程式，還原時需用原廠安裝程式重新安裝");
    } else {
        PostLog(hw, L"網路印表機僅記錄 UNC 路徑");
    }

    auto kv = MetaKv(p, m);
    std::vector<std::pair<ws, ws>> preg;
    if (p.kind != K_NET && !p.port.empty()) {
        CollectPortRegistry(p.port, preg);
        if (!preg.empty()) PostLog(hw, Fmt(L"已備份連接埠設定（通訊協定、佇列名稱、SNMP 等）：%d 項", (int)preg.size()));
    }
    ws xml = sub + L"\\PrinterDriverBackup.xml";
    if (!WriteMetaXml(xml, kv, preg, devHex, drv)) {
        PostLog(hw, Fmt(L"[失敗] 無法寫入 %s (錯誤碼 %lu)", xml.c_str(), GetLastError()));
        return false;
    }
    PostLog(hw, L"已寫入設定檔 PrinterDriverBackup.xml");
    PostLog(hw, ok ? L"[完成] 備份成功" : L"[完成] 備份完成但有錯誤");
    return ok;
}

// ---------- restore ----------
static bool ApplyShare(HWND hw, const RestoreItem& it) {
    PRINTER_DEFAULTSW pd = { NULL, NULL, PRINTER_ALL_ACCESS };
    HANDLE h = NULL;
    if (!OpenPrinterW((LPWSTR)it.name.c_str(), &h, &pd)) {
        PostLog(hw, Fmt(L"[失敗] 開啟印表機以設定共用失敗 (錯誤碼 %lu)", GetLastError()));
        return false;
    }
    std::vector<BYTE> b;
    if (!GetPrinterBuf(h, 2, b)) {
        PostLog(hw, Fmt(L"[失敗] GetPrinter 失敗 (錯誤碼 %lu)", GetLastError()));
        ClosePrinter(h);
        return false;
    }
    PRINTER_INFO_2W* i = (PRINTER_INFO_2W*)b.data();
    PSECURITY_DESCRIPTOR sd = NULL;
    if (!it.sddl.empty()) {
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(it.sddl.c_str(), SDDL_REVISION_1, &sd, NULL)) {
            PostLog(hw, Fmt(L"[警告] SDDL 轉換失敗 (錯誤碼 %lu)，將略過權限還原", GetLastError()));
            sd = NULL;
        }
    }
    ws share = it.shareName.empty() ? SanitizeName(it.name) : it.shareName;
    i->pShareName = (LPWSTR)share.c_str();
    i->pLocation = (LPWSTR)it.location.c_str();
    i->pComment = (LPWSTR)it.comment.c_str();
    i->Attributes |= PRINTER_ATTRIBUTE_SHARED;
    if (sd) i->pSecurityDescriptor = sd;
    BOOL r = SetPrinterW(h, 2, (LPBYTE)i, 0);
    DWORD err = GetLastError();
    if (!r && sd) {
        PostLog(hw, Fmt(L"[警告] 含 SDDL 設定失敗 (錯誤碼 %lu)，改為不含權限重試", err));
        i->pSecurityDescriptor = NULL;
        r = SetPrinterW(h, 2, (LPBYTE)i, 0);
        err = GetLastError();
    }
    if (sd) LocalFree(sd);
    ClosePrinter(h);
    if (r) {
        PostLog(hw, Fmt(L"已設定共用：%s", share.c_str()));
        return true;
    }
    PostLog(hw, Fmt(L"[失敗] SetPrinter 共用設定失敗 (錯誤碼 %lu)。請檢查 LanmanServer (Server) 服務是否啟動，以及防火牆「檔案及印表機共用」是否允許", err));
    return false;
}

// Standard TCP/IP port through the port monitor (XcvData), no UI
struct PortData1 {   // layout of PORT_DATA_1 (tcpxcv.h, not in the SDK)
    WCHAR sztPortName[64];
    DWORD dwVersion, dwProtocol, cbSize, dwReserved;
    WCHAR sztHostAddress[49];
    WCHAR sztSNMPCommunity[33];
    DWORD dwDoubleSpool;
    WCHAR sztQueue[33];
    WCHAR sztIPAddress[16];
    BYTE Reserved[540];
    DWORD dwPortNumber, dwSNMPEnabled, dwSNMPDevIndex;
};

static DWORD AddTcpPort(const RestoreItem& it) {
    bool lpr = PortRegDword(it, L"Protocol", 1) == 2;
    PortData1 d = {};
    wcsncpy_s(d.sztPortName, it.port.c_str(), _TRUNCATE);
    d.dwVersion = 1;
    d.dwProtocol = lpr ? 2 : 1;   // 1 = RAW, 2 = LPR
    d.cbSize = sizeof(d);
    wcsncpy_s(d.sztHostAddress, it.ip.c_str(), _TRUNCATE);
    wcsncpy_s(d.sztSNMPCommunity, PortRegGet(it, L"SNMP Community").c_str(), _TRUNCATE);
    d.dwDoubleSpool = PortRegDword(it, L"Double Spool", 0);
    wcsncpy_s(d.sztQueue, PortRegGet(it, L"Queue").c_str(), _TRUNCATE);
    d.dwPortNumber = PortRegDword(it, L"PortNumber", lpr ? 515 : 9100);
    d.dwSNMPEnabled = PortRegDword(it, L"SNMP Enabled", 0);
    d.dwSNMPDevIndex = PortRegDword(it, L"SNMP Index", 1);

    PRINTER_DEFAULTSW pd = { NULL, NULL, SERVER_ACCESS_ADMINISTER };
    HANDLE h = NULL;
    if (!OpenPrinterW((LPWSTR)L",XcvMonitor Standard TCP/IP Port", &h, &pd)) return GetLastError();
    DWORD need = 0, status = 0;
    BOOL ok = XcvDataW(h, L"AddPort", (PBYTE)&d, sizeof(d), NULL, 0, &need, &status);
    DWORD err = ok ? status : GetLastError();
    ClosePrinter(h);
    return err;
}

static bool WaitServiceState(SC_HANDLE svc, DWORD state) {
    for (int i = 0; i < 120; i++) {   // up to 60 s
        SERVICE_STATUS st = {};
        if (!QueryServiceStatus(svc, &st)) return false;
        if (st.dwCurrentState == state) return true;
        Sleep(500);
    }
    return false;
}

// stop Spooler (and running dependents), start it again, then restart the dependents
static bool RestartSpooler() {
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    if (!scm) return false;
    SC_HANDLE sp = OpenServiceW(scm, L"Spooler", SERVICE_STOP | SERVICE_START | SERVICE_QUERY_STATUS | SERVICE_ENUMERATE_DEPENDENTS);
    bool ok = false;
    if (sp) {
        std::vector<ws> deps;
        DWORD need = 0, cnt = 0;
        EnumDependentServicesW(sp, SERVICE_ACTIVE, NULL, 0, &need, &cnt);
        if (need) {
            std::vector<BYTE> b(need);
            ENUM_SERVICE_STATUSW* e = (ENUM_SERVICE_STATUSW*)b.data();
            if (EnumDependentServicesW(sp, SERVICE_ACTIVE, e, need, &need, &cnt))
                for (DWORD i = 0; i < cnt; i++) deps.push_back(e[i].lpServiceName);
        }
        SERVICE_STATUS st = {};
        for (auto& n : deps) {
            SC_HANDLE s = OpenServiceW(scm, n.c_str(), SERVICE_STOP | SERVICE_QUERY_STATUS);
            if (!s) continue;
            ControlService(s, SERVICE_CONTROL_STOP, &st);
            WaitServiceState(s, SERVICE_STOPPED);
            CloseServiceHandle(s);
        }
        ControlService(sp, SERVICE_CONTROL_STOP, &st);
        WaitServiceState(sp, SERVICE_STOPPED);
        if (StartServiceW(sp, 0, NULL) || GetLastError() == ERROR_SERVICE_ALREADY_RUNNING)
            ok = WaitServiceState(sp, SERVICE_RUNNING);
        for (auto& n : deps) {
            SC_HANDLE s = OpenServiceW(scm, n.c_str(), SERVICE_START);
            if (!s) continue;
            StartServiceW(s, 0, NULL);
            CloseServiceHandle(s);
        }
        CloseServiceHandle(sp);
    }
    CloseServiceHandle(scm);
    return ok;
}

// inbox driver first, then each INF of the backup package
static bool InstallDriver(HWND hw, const RestoreItem& it) {
    HRESULT hr = InstallPrinterDriverFromPackageW(NULL, NULL, it.driver.c_str(), NULL, 0);
    if (SUCCEEDED(hr)) return true;
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW((it.dir + L"\\*.inf").c_str(), &fd);
    if (f != INVALID_HANDLE_VALUE) {
        do {
            ws inf = it.dir + L"\\" + fd.cFileName;
            wchar_t store[MAX_PATH] = L"";
            ULONG cch = MAX_PATH;
            hr = UploadPrinterDriverPackageW(NULL, inf.c_str(), NULL, UPDP_SILENT_UPLOAD, NULL, store, &cch);
            if (SUCCEEDED(hr)) hr = InstallPrinterDriverFromPackageW(NULL, store, it.driver.c_str(), NULL, 0);
        } while (FAILED(hr) && FindNextFileW(f, &fd));
        FindClose(f);
    }
    if (FAILED(hr)) PostLog(hw, Fmt(L"[警告] 安裝驅動程式失敗 (HRESULT 0x%08lX)", (unsigned long)hr));
    return SUCCEEDED(hr);
}

static bool RestoreOne(HWND hw, const RestoreItem& it) {
    PostLog(hw, Fmt(L"開始還原：%s（%s）", it.name.c_str(), KindText(it.kind)));
    if (it.kind == K_VIRT) {
        PostLog(hw, L"[略過] 虛擬印表機，請使用原廠安裝程式重新安裝");
        return true;
    }
    if (it.kind == K_NET) {
        if (it.unc.empty()) {
            PostLog(hw, L"[失敗] 缺少 UNC 路徑");
            return false;
        }
        if (AddPrinterConnectionW((LPWSTR)it.unc.c_str())) {
            PostLog(hw, Fmt(L"已連線網路印表機 %s", it.unc.c_str()));
            return true;
        }
        PostLog(hw, Fmt(L"[失敗] AddPrinterConnection 失敗 (錯誤碼 %lu)", GetLastError()));
        return false;
    }

    bool ok = true;
    DWORD ec = 0;
    // 1. install driver package
    if (RunHidden(PnpUtilCmd(L"/add-driver \"" + it.dir + L"\\*.inf\" /install"), ec))
        PostLog(hw, Fmt(L"pnputil /add-driver 結束碼 = %lu", ec));
    else
        PostLog(hw, Fmt(L"[警告] 無法執行 pnputil (錯誤碼 %lu)", ec));

    // 2. port
    if (!it.ip.empty()) {
        if (PortExists(it.port)) {
            PostLog(hw, Fmt(L"連接埠 %s 已存在，略過建立", it.port.c_str()));
        } else {
            bool lpr = PortRegDword(it, L"Protocol", 1) == 2;
            PostLog(hw, Fmt(L"建立連接埠：通訊協定 %s", lpr ? L"LPR" : L"Raw"));
            DWORD pe = AddTcpPort(it);
            if (pe != ERROR_SUCCESS) PostLog(hw, Fmt(L"[警告] 建立連接埠失敗 (錯誤碼 %lu)", pe));
            if (!PortExists(it.port)) {
                PostLog(hw, Fmt(L"[警告] 連接埠 %s 仍不存在", it.port.c_str()));
            } else if (PortRegDword(it, L"Byte Count", 0)) {   // not covered by XcvData
                int n = ApplyPortRegistry(it);
                PostLog(hw, Fmt(L"已還原連接埠設定：%d 項", n));
                if (n > 0) {
                    PostLog(hw, L"重新啟動 Print Spooler 以套用連接埠設定 ...");
                    PostLog(hw, RestartSpooler() ? L"Print Spooler 已重新啟動" : L"[警告] 重新啟動 Print Spooler 失敗");
                }
            }
        }
    }

    // 3. driver
    if (DriverInstalled(it.driver)) {
        PostLog(hw, Fmt(L"驅動程式 %s 已安裝於系統", it.driver.c_str()));
    } else if (InstallDriver(hw, it)) {
        PostLog(hw, L"驅動程式安裝成功");
    }

    // 4. printer
    if (PrinterExists(it.name)) {
        PostLog(hw, L"印表機已存在，略過建立");
    } else {
        PRINTER_INFO_2W pi = {};
        pi.pPrinterName = (LPWSTR)it.name.c_str();
        pi.pPortName = (LPWSTR)it.port.c_str();
        pi.pDriverName = (LPWSTR)it.driver.c_str();
        pi.pPrintProcessor = (LPWSTR)(it.procName.empty() ? L"winprint" : it.procName.c_str());
        pi.pDatatype = (LPWSTR)(it.datatype.empty() ? L"RAW" : it.datatype.c_str());
        pi.pLocation = (LPWSTR)it.location.c_str();
        pi.pComment = (LPWSTR)it.comment.c_str();
        if (!it.sepFile.empty()) pi.pSepFile = (LPWSTR)it.sepFile.c_str();
        if (!it.params.empty()) pi.pParameters = (LPWSTR)it.params.c_str();
        const DWORD kMask = PRINTER_ATTRIBUTE_QUEUED | PRINTER_ATTRIBUTE_DIRECT | PRINTER_ATTRIBUTE_KEEPPRINTEDJOBS |
                            PRINTER_ATTRIBUTE_DO_COMPLETE_FIRST | PRINTER_ATTRIBUTE_ENABLE_BIDI | PRINTER_ATTRIBUTE_RAW_ONLY |
                            PRINTER_ATTRIBUTE_HIDDEN;
        pi.Attributes = it.attrs.empty() ? PRINTER_ATTRIBUTE_QUEUED : ((DWORD)wcstoul(it.attrs.c_str(), NULL, 10) & kMask);
        pi.Priority = (DWORD)wcstoul(it.priority.c_str(), NULL, 10);
        pi.DefaultPriority = (DWORD)wcstoul(it.defPriority.c_str(), NULL, 10);
        pi.StartTime = (DWORD)wcstoul(it.startTime.c_str(), NULL, 10);
        pi.UntilTime = (DWORD)wcstoul(it.untilTime.c_str(), NULL, 10);
        HANDLE h = AddPrinterW(NULL, 2, (LPBYTE)&pi);
        if (h) {
            ClosePrinter(h);
            PostLog(hw, L"AddPrinter 成功");
            ApplyDriverData(hw, it.name, it.drvData);
            ApplyDevMode(hw, it.name, it.devHex);
        } else {
            PostLog(hw, Fmt(L"[失敗] AddPrinter 失敗 (錯誤碼 %lu)", GetLastError()));
            return false;
        }
    }

    // 5. sharing
    if (it.shared) {
        if (!ApplyShare(hw, it)) ok = false;
    }
    PostLog(hw, ok ? L"[完成] 還原成功" : L"[完成] 還原完成但有錯誤");
    return ok;
}

// Print Management (PrintBrm.exe) backup / restore of the whole server
static bool RunPrintBrm(HWND hw, bool backup, const ws& file) {
    ws exe = SysPath(L"spool\\tools\\PrintBrm.exe");
    if (!PathFileExistsW(exe.c_str())) {
        PostLog(hw, L"[失敗] 找不到 PrintBrm.exe（需安裝列印管理元件）");
        return false;
    }
    ws cmd = L"\"" + exe + L"\" " + (backup ? L"-B" : L"-R -O FORCE") + L" -F \"" + file + L"\"";
    PostLog(hw, Fmt(L"%s列印管理檔案：%s", backup ? L"匯出" : L"匯入", file.c_str()));
    DWORD ec = 0;
    if (!RunHidden(cmd, ec)) {
        PostLog(hw, Fmt(L"[失敗] 無法執行 PrintBrm (錯誤碼 %lu)", ec));
        return false;
    }
    PostLog(hw, Fmt(L"PrintBrm 結束碼 = %lu", ec));
    if (ec != 0) return false;
    if (backup && !PathFileExistsW(file.c_str())) {
        PostLog(hw, L"[失敗] 未產生 .printerExport 檔案");
        return false;
    }
    PostLog(hw, backup ? L"[完成] 列印管理格式匯出成功" : L"[完成] 列印管理格式匯入成功");
    return true;
}

static ws StampName(const ws& root, const wchar_t* ext) {
    wchar_t cn[MAX_COMPUTERNAME_LENGTH + 1] = L"PC";
    DWORD n = MAX_COMPUTERNAME_LENGTH + 1;
    GetComputerNameW(cn, &n);
    SYSTEMTIME t;
    GetLocalTime(&t);
    return root + L"\\" + Fmt(L"%s_%04d%02d%02d_%02d%02d%02d%s", cn, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, ext);
}

// ---------- archive helpers: 7z first, then tar.exe ----------
static ws Find7z() {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    PathRemoveFileSpecW(exe);
    ws c = ws(exe) + L"\\7z.exe";
    if (PathFileExistsW(c.c_str())) return c;
    wchar_t out[MAX_PATH];
    if (SearchPathW(NULL, L"7z.exe", NULL, MAX_PATH, out, NULL)) return out;
    const wchar_t* envs[] = { L"ProgramFiles", L"ProgramW6432", L"ProgramFiles(x86)" };
    for (auto e : envs) {
        wchar_t pf[MAX_PATH];
        if (GetEnvironmentVariableW(e, pf, MAX_PATH)) {
            c = ws(pf) + L"\\7-Zip\\7z.exe";
            if (PathFileExistsW(c.c_str())) return c;
        }
    }
    return L"";
}

static ws g_arcTool;   // last tool used, for log

// pack root\<names> into zip; returns true when zip exists and tool exit code is 0
static bool ZipPack(const ws& zip, const ws& root, const std::vector<ws>& names) {
    DeleteFileW(zip.c_str());
    DWORD ec = 0;
    ws z7 = Find7z();
    if (!z7.empty()) {
        ws list;
        for (auto& n : names) list += L" \"" + root + (root.back() == L'\\' ? L"" : L"\\") + n + L"\"";
        const wchar_t* opt[] = { L" -mcu=on", L"" };
        for (auto o : opt) {
            ws cmd = L"\"" + z7 + L"\" a -tzip" + o + L" -y \"" + zip + L"\"" + list;
            if (RunHidden(cmd, ec) && ec == 0 && PathFileExistsW(zip.c_str())) { g_arcTool = L"7-Zip (" + z7 + L")"; return true; }
            DeleteFileW(zip.c_str());
        }
    }
    ws tar = SysPath(L"tar.exe");
    if (PathFileExistsW(tar.c_str())) {
        ws cdir = root.back() == L'\\' ? root + L"." : root;
        ws cmd = L"\"" + tar + L"\" -a -c -f \"" + zip + L"\" -C \"" + cdir + L"\"";
        for (auto& n : names) cmd += L" \"" + n + L"\"";
        if (RunHidden(cmd, ec) && ec == 0 && PathFileExistsW(zip.c_str())) { g_arcTool = L"tar.exe"; return true; }
        DeleteFileW(zip.c_str());
    }
    return false;
}

static bool ZipUnpack(const ws& zip, const ws& dest) {
    DWORD ec = 0;
    ws z7 = Find7z();
    if (!z7.empty()) {
        ws cmd = L"\"" + z7 + L"\" x \"" + zip + L"\" \"-o" + dest + L"\" -y";
        if (RunHidden(cmd, ec) && ec == 0) return true;
    }
    ws tar = SysPath(L"tar.exe");
    if (PathFileExistsW(tar.c_str())) {
        ws cmd = L"\"" + tar + L"\" -x -f \"" + zip + L"\" -C \"" + dest + L"\"";
        if (RunHidden(cmd, ec) && ec == 0) return true;
    }
    return false;
}

static void DeleteTree(const ws& dir) {
    ws from = dir;
    from.push_back(0);   // double-null terminated
    SHFILEOPSTRUCTW op = {};
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
    SHFileOperationW(&op);
}

// pack this run's per-printer folders into one .zip, then remove the loose folders
static bool ZipBackups(HWND hw, const ws& root, const std::vector<PrinterInfo>& pr) {
    std::vector<ws> names;
    for (auto& p : pr) {
        ws n = SanitizeName(p.name);
        if (PathIsDirectoryW((root + L"\\" + n).c_str()) && std::find(names.begin(), names.end(), n) == names.end()) names.push_back(n);
    }
    if (names.empty()) return true;
    ws zip = StampName(root, L".zip");
    PostLog(hw, Fmt(L"壓縮備份：%s", zip.c_str()));
    if (!ZipPack(zip, root, names)) {
        PostLog(hw, L"[失敗] 壓縮失敗（7-Zip、tar.exe 皆無法使用；可把 7z.exe 與 7z.dll 放在程式資料夾），保留未壓縮的資料夾");
        return false;
    }
    PostLog(hw, Fmt(L"壓縮工具：%s", g_arcTool.c_str()));
    WIN32_FILE_ATTRIBUTE_DATA fa = {};
    GetFileAttributesExW(zip.c_str(), GetFileExInfoStandard, &fa);
    ULONGLONG sz = ((ULONGLONG)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
    PostLog(hw, Fmt(L"[完成] 已壓縮為 %.1f MB，移除未壓縮的資料夾", sz / 1048576.0));
    for (auto& n : names) DeleteTree(root + L"\\" + n);
    return true;
}

static unsigned __stdcall WorkerProc(void* p) {
    Job* j = (Job*)p;
    int ok = 0, total = 0;
    if (j->restore) {
        total = (int)j->items.size();
        for (auto& it : j->items)
            if (RestoreOne(j->hwnd, it)) ok++;
        if (!j->brmFile.empty()) {
            total++;
            if (RunPrintBrm(j->hwnd, false, j->brmFile)) ok++;
        }
        PostLog(j->hwnd, Fmt(L"=== 還原結束：成功 %d / %d ===", ok, total));
    } else {
        total = (int)j->printers.size();
        for (auto& pr : j->printers)
            if (BackupOne(j->hwnd, pr, j->root)) ok++;
        if (!j->printers.empty()) {
            total++;
            if (ZipBackups(j->hwnd, j->root, j->printers)) ok++;
        }
        if (j->brm) {
            total++;
            if (RunPrintBrm(j->hwnd, true, StampName(j->root, L".printerExport"))) ok++;
        }
        PostLog(j->hwnd, Fmt(L"=== 備份結束：成功 %d / %d ===", ok, total));
    }
    PostMessageW(j->hwnd, WM_APP_DONE, j->restore ? 1 : 0, MAKELPARAM(ok, total));
    delete j;
    return 0;
}

// ---------- owner-draw buttons ----------
struct BtnColors { COLORREF n, h, p, t; bool border; };

static BtnColors ColorsFor(int id) {
    switch (id) {
    case IDC_BTN_BACKUP:  return { RGB(0, 102, 204), RGB(0, 82, 163), RGB(0, 61, 122), RGB(255, 255, 255), false };
    case IDC_BTN_RESTORE: return { RGB(16, 124, 65), RGB(12, 98, 51), RGB(9, 74, 38), RGB(255, 255, 255), false };
    case IDC_BTN_BROWSE:  return { RGB(79, 70, 229), RGB(67, 56, 202), RGB(55, 48, 163), RGB(255, 255, 255), false };
    case IDC_BTN_SELALL:  return { RGB(13, 148, 136), RGB(15, 118, 110), RGB(17, 94, 89), RGB(255, 255, 255), false };
    case IDC_BTN_DESEL:   return { RGB(71, 85, 105), RGB(51, 65, 85), RGB(30, 41, 59), RGB(255, 255, 255), false };
    case IDC_BTN_REFRESH: return { RGB(190, 24, 93), RGB(157, 23, 77), RGB(131, 24, 67), RGB(255, 255, 255), false };
    case IDC_BTN_SAVE:    return { RGB(8, 145, 178), RGB(14, 116, 144), RGB(21, 94, 117), RGB(255, 255, 255), false };
    case IDC_BTN_BRMIMP:  return { RGB(124, 58, 237), RGB(109, 40, 217), RGB(91, 33, 182), RGB(255, 255, 255), false };
    case IDC_BTN_CLEAR:   return { RGB(194, 65, 12), RGB(154, 52, 18), RGB(124, 45, 18), RGB(255, 255, 255), false };
    default:              return { RGB(230, 234, 238), RGB(210, 216, 222), RGB(190, 198, 206), RGB(33, 37, 41), true };
    }
}

static Gdiplus::Color GC(COLORREF c) { return Gdiplus::Color(255, GetRValue(c), GetGValue(c), GetBValue(c)); }

static void RoundPath(Gdiplus::GraphicsPath& gp, Gdiplus::RectF r, float rad) {
    float d = rad * 2;
    gp.AddArc(r.X, r.Y, d, d, 180, 90);
    gp.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90);
    gp.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90);
    gp.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90);
    gp.CloseFigure();
}

static LRESULT CALLBACK BtnProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR ref) {
    BtnData* d = (BtnData*)ref;
    switch (m) {
    case WM_MOUSEMOVE:
        if (!d->hover) {
            d->hover = true;
            TRACKMOUSEEVENT t = { sizeof(t), TME_LEAVE, h, 0 };
            TrackMouseEvent(&t);
            InvalidateRect(h, NULL, FALSE);
        }
        break;
    case WM_MOUSELEAVE:
    case WM_ENABLE:
        d->hover = false;
        InvalidateRect(h, NULL, FALSE);
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(h, BtnProc, id);
        delete d;
        break;
    }
    return DefSubclassProc(h, m, w, l);
}

static void DrawBtn(const DRAWITEMSTRUCT* d) {
    BtnData* bd = NULL;
    GetWindowSubclass(d->hwndItem, BtnProc, d->CtlID, (DWORD_PTR*)&bd);
    bool dis = (d->itemState & ODS_DISABLED) != 0;
    bool pr = (d->itemState & ODS_SELECTED) != 0;
    bool hov = bd && bd->hover;
    BtnColors c = ColorsFor((int)d->CtlID);
    int w = d->rcItem.right - d->rcItem.left, h = d->rcItem.bottom - d->rcItem.top;

    COLORREF fill, txt, bord = RGB(180, 188, 196);
    bool border = c.border;
    if (dis) { fill = RGB(224, 224, 224); txt = RGB(140, 140, 140); bord = RGB(200, 200, 200); border = true; }
    else {
        fill = pr ? c.p : (hov ? c.h : c.n);
        txt = c.t;
    }

    HDC mdc = CreateCompatibleDC(d->hDC);
    HBITMAP bm = CreateCompatibleBitmap(d->hDC, w, h);
    HGDIOBJ old = SelectObject(mdc, bm);
    RECT r0 = { 0, 0, w, h };
    FillRect(mdc, &r0, GetSysColorBrush(COLOR_WINDOW));
    {
        Gdiplus::Graphics g(mdc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
        Gdiplus::RectF rf(0.5f, 0.5f, (float)w - 1.0f, (float)h - 1.0f);
        Gdiplus::GraphicsPath gp;
        RoundPath(gp, rf, 6.0f);
        Gdiplus::SolidBrush br(GC(fill));
        g.FillPath(&br, &gp);
        if (border) {
            Gdiplus::Pen pen(GC(bord), 1.0f);
            g.DrawPath(&pen, &gp);
        }
        wchar_t text[128] = L"";
        GetWindowTextW(d->hwndItem, text, 128);
        Gdiplus::FontFamily ff(L"Microsoft JhengHei UI");
        Gdiplus::Font font(&ff, 11.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
        Gdiplus::StringFormat sf;
        sf.SetAlignment(Gdiplus::StringAlignmentCenter);
        sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        Gdiplus::SolidBrush tb(GC(txt));
        Gdiplus::RectF tr(0, 0, (float)w, (float)h);
        g.DrawString(text, -1, &font, tr, &sf, &tb);
    }
    BitBlt(d->hDC, d->rcItem.left, d->rcItem.top, w, h, mdc, 0, 0, SRCCOPY);
    SelectObject(mdc, old);
    DeleteObject(bm);
    DeleteDC(mdc);
}

// ---------- UI ----------
static void DrawTab(const DRAWITEMSTRUCT* d) {
    bool sel = (d->itemState & ODS_SELECTED) != 0;
    int i = (int)d->itemID;
    COLORREF main = i == 0 ? RGB(0, 102, 204) : RGB(16, 124, 65);
    COLORREF tint = i == 0 ? RGB(214, 232, 250) : RGB(214, 240, 224);
    Gdiplus::Graphics g(d->hDC);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
    Gdiplus::RectF rc((float)d->rcItem.left + 1, (float)d->rcItem.top + 1,
                      (float)(d->rcItem.right - d->rcItem.left) - 3, (float)(d->rcItem.bottom - d->rcItem.top) - 1);
    Gdiplus::SolidBrush bg(GC(sel ? main : tint));
    g.FillRectangle(&bg, rc);
    wchar_t t[64] = {};
    TCITEMW ti = {};
    ti.mask = TCIF_TEXT; ti.pszText = t; ti.cchTextMax = 64;
    TabCtrl_GetItem(d->hwndItem, i, &ti);
    Gdiplus::FontFamily ff(L"Microsoft JhengHei UI");
    Gdiplus::Font f(&ff, 14.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::StringFormat sf(Gdiplus::StringFormatFlagsNoWrap);
    sf.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    Gdiplus::SolidBrush tb(sel ? Gdiplus::Color(255, 255, 255, 255) : GC(main));
    g.DrawString(t, -1, &f, rc, &sf, &tb);
}

static HWND MakeButton(const wchar_t* text, int id) {
    HWND h = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                             0, 0, 10, 10, g_hwnd, (HMENU)(INT_PTR)id, g_inst, NULL);
    SetWindowSubclass(h, BtnProc, (UINT_PTR)id, (DWORD_PTR) new BtnData());
    return h;
}

static HWND BtnById(int id) {
    for (int i = 0; i < 9; i++)
        if (g_btnIds[i] == id) return g_btn[i];
    return NULL;
}

static void AddColumn(HWND lv, int idx, const wchar_t* t, int w) {
    LVCOLUMNW c = {};
    c.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
    c.pszText = (LPWSTR)t;
    c.cx = w;
    c.iSubItem = idx;
    SendMessageW(lv, LVM_INSERTCOLUMNW, idx, (LPARAM)&c);
}

static HWND MakeListView(int id) {
    HWND lv = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                              WS_CHILD | WS_TABSTOP | WS_CLIPSIBLINGS | LVS_REPORT | LVS_SHOWSELALWAYS,
                              0, 0, 10, 10, g_hwnd, (HMENU)(INT_PTR)id, g_inst, NULL);
    ListView_SetExtendedListViewStyle(lv, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    return lv;
}

static int LvAdd(HWND lv, const std::vector<ws>& cols) {
    LVITEMW it = {};
    it.mask = LVIF_TEXT;
    it.iItem = ListView_GetItemCount(lv);
    it.pszText = (LPWSTR)cols[0].c_str();
    int r = (int)SendMessageW(lv, LVM_INSERTITEMW, 0, (LPARAM)&it);
    for (size_t c = 1; c < cols.size(); c++) ListView_SetItemText(lv, r, (int)c, (LPWSTR)cols[c].c_str());
    return r;
}

static void Layout() {
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    int W = rc.right, H = rc.bottom;
    const int M = 10, logH = 150, btnH = 34, pathH = 26, hintH = 22;
    int logY = H - M - logH;
    int btnY = logY - 8 - btnH;
    int pathY = btnY - 8 - pathH;
    int hintY = pathY - 4 - hintH;
    int tabY = 58;
    int tabH = max(100, hintY - 4 - tabY);

    int tx = 10 + g_logoW + 12;
    MoveWindow(g_title, tx, 8, max(50, W - tx - M), 40, TRUE);
    MoveWindow(g_tab, M, tabY, W - 2 * M, tabH, TRUE);
    RECT r = { 0, 0, W - 2 * M, tabH };
    TabCtrl_AdjustRect(g_tab, FALSE, &r);
    OffsetRect(&r, M, tabY);
    SetWindowPos(g_lvB, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE);
    SetWindowPos(g_lvR, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE);

    MoveWindow(g_hint, M, hintY, W - 2 * M, hintH, TRUE);
    MoveWindow(g_pathLbl, M, pathY, 90, pathH, TRUE);
    MoveWindow(g_path, M + 95, pathY, max(100, W - 2 * M - 95 - 116), pathH, TRUE);
    MoveWindow(BtnById(IDC_BTN_BROWSE), W - M - 110, pathY, 110, pathH, TRUE);

    int x = M;
    MoveWindow(BtnById(IDC_BTN_SELALL), x, btnY, 90, btnH, TRUE); x += 98;
    MoveWindow(BtnById(IDC_BTN_DESEL), x, btnY, 110, btnH, TRUE); x += 118;
    MoveWindow(BtnById(IDC_BTN_REFRESH), x, btnY, 100, btnH, TRUE); x += 118;
    MoveWindow(BtnById(IDC_BTN_BACKUP), x, btnY, 130, btnH, TRUE);
    MoveWindow(BtnById(IDC_BTN_RESTORE), x, btnY, 130, btnH, TRUE);
    MoveWindow(BtnById(IDC_BTN_BRMIMP), x + 142, btnY, 170, btnH, TRUE);
    MoveWindow(BtnById(IDC_BTN_SAVE), W - M - 100 - 8 - 100, btnY, 100, btnH, TRUE);
    MoveWindow(g_chkBrm, x + 142, btnY, max(100, W - M - 100 - 8 - 100 - 8 - (x + 142)), btnH, TRUE);
    MoveWindow(BtnById(IDC_BTN_CLEAR), W - M - 100, btnY, 100, btnH, TRUE);
    MoveWindow(g_log, M, logY, W - 2 * M, logH, TRUE);
    InvalidateRect(g_hwnd, NULL, FALSE);
}

static void SwitchTab(int t) {
    if (g_curTab == 0) g_dirB = GetText(g_path); else g_dirR = GetText(g_path);
    g_curTab = t;
    SetWindowTextW(g_path, t == 0 ? g_dirB.c_str() : g_dirR.c_str());
    SetWindowTextW(g_pathLbl, t == 0 ? L"備份目錄：" : L"還原目錄：");
    ShowWindow(g_lvB, t == 0 ? SW_SHOW : SW_HIDE);
    ShowWindow(g_lvR, t == 1 ? SW_SHOW : SW_HIDE);
    ShowWindow(BtnById(IDC_BTN_BACKUP), t == 0 ? SW_SHOW : SW_HIDE);
    ShowWindow(BtnById(IDC_BTN_RESTORE), t == 1 ? SW_SHOW : SW_HIDE);
    ShowWindow(BtnById(IDC_BTN_BRMIMP), t == 1 ? SW_SHOW : SW_HIDE);
    ShowWindow(g_chkBrm, t == 0 ? SW_SHOW : SW_HIDE);
    SetWindowTextW(g_hint, t == 0
        ? L"提示：虛擬印表機（FinePrint、pdfFactory、Power PDF、Right PDF、Microsoft Print to PDF、OneNote、XPS）預設不勾選，需用原廠安裝程式重新安裝。"
        : L"提示：還原需系統管理員權限；虛擬印表機會略過，請用原廠安裝程式重新安裝。");
}

static void SetBusy(bool b) {
    g_busy = b;
    for (int i = 0; i < 9; i++) EnableWindow(g_btn[i], !b);
    EnableWindow(g_chkBrm, !b);
}

static void RefreshPrinters() {
    ListView_DeleteAllItems(g_lvB);
    g_printers.clear();
    DWORD need = 0, cnt = 0;
    const DWORD flags = PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS;
    EnumPrintersW(flags, NULL, 2, NULL, 0, &need, &cnt);
    if (need) {
        std::vector<BYTE> buf(need);
        if (EnumPrintersW(flags, NULL, 2, buf.data(), need, &need, &cnt)) {
            PRINTER_INFO_2W* p = (PRINTER_INFO_2W*)buf.data();
            for (DWORD i = 0; i < cnt; i++) {
                PrinterInfo pi;
                pi.name = S(p[i].pPrinterName);
                pi.driver = S(p[i].pDriverName);
                pi.port = S(p[i].pPortName);
                pi.attrs = p[i].Attributes;
                bool shared = (pi.attrs & PRINTER_ATTRIBUTE_SHARED) != 0;
                pi.shareName = (shared && p[i].pShareName && *p[i].pShareName) ? p[i].pShareName : L"";
                pi.kind = Classify(pi.name, pi.driver, pi.attrs);
                g_printers.push_back(pi);
            }
        } else {
            AppendLog(Fmt(L"[失敗] EnumPrinters 失敗 (錯誤碼 %lu)", GetLastError()));
        }
    }
    for (size_t i = 0; i < g_printers.size(); i++) {
        const PrinterInfo& p = g_printers[i];
        ws port = p.kind == K_NET ? p.name : p.port;
        int idx = LvAdd(g_lvB, { p.name, p.driver, port, KindText(p.kind), p.shareName.empty() ? ws(L"未共用") : p.shareName });
        ListView_SetCheckState(g_lvB, idx, p.kind != K_VIRT);
    }
    AppendLog(Fmt(L"已重新整理印表機清單，共 %d 台", (int)g_printers.size()));
    {
        RECT lr = {}; GetWindowRect(g_lvB, &lr);
        AppendLog(Fmt(L"[診斷] lv=%p 項目=%d 可見=%d 大小=%dx%d", (void*)g_lvB, ListView_GetItemCount(g_lvB),
                      (int)IsWindowVisible(g_lvB), (int)(lr.right - lr.left), (int)(lr.bottom - lr.top)));
    }
}

static void ScanRestore() {
    ListView_DeleteAllItems(g_lvR);
    g_restore.clear();
    ws root = Trim(GetText(g_path));
    if (root.empty() || !PathIsDirectoryW(root.c_str())) {
        AppendLog(L"[提示] 請先選擇有效的還原目錄");
        return;
    }
    while (root.size() > 3 && root.back() == L'\\') root.pop_back();
    std::vector<ws> dirs;
    dirs.push_back(root);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((root + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && wcscmp(fd.cFileName, L".") != 0 && wcscmp(fd.cFileName, L"..") != 0)
                dirs.push_back(root + L"\\" + fd.cFileName);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    // zip backups: extract to temp, then scan the extracted folders
    {
        wchar_t tmp[MAX_PATH];
        GetTempPathW(MAX_PATH, tmp);
        ws tbase = ws(tmp) + L"PrinterDriverBackup_extract\\";
        WIN32_FIND_DATAW fz;
        HANDLE hz = FindFirstFileW((root + L"\\*.zip").c_str(), &fz);
        if (hz != INVALID_HANDLE_VALUE) {
            do {
                ws zip = root + L"\\" + fz.cFileName;
                wchar_t bn[MAX_PATH];
                wcsncpy_s(bn, fz.cFileName, _TRUNCATE);
                PathRemoveExtensionW(bn);
                ws dest = tbase + bn;
                SHCreateDirectoryExW(NULL, dest.c_str(), NULL);
                AppendLog(Fmt(L"解壓縮 %s ...", fz.cFileName));
                if (!ZipUnpack(zip, dest)) {
                    AppendLog(Fmt(L"[失敗] 解壓縮 %s 失敗", fz.cFileName));
                    continue;
                }
                dirs.push_back(dest);
                WIN32_FIND_DATAW fs;
                HANDLE hs = FindFirstFileW((dest + L"\\*").c_str(), &fs);
                if (hs != INVALID_HANDLE_VALUE) {
                    do {
                        if ((fs.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && wcscmp(fs.cFileName, L".") != 0 && wcscmp(fs.cFileName, L"..") != 0)
                            dirs.push_back(dest + L"\\" + fs.cFileName);
                    } while (FindNextFileW(hs, &fs));
                    FindClose(hs);
                }
            } while (FindNextFileW(hz, &fz));
            FindClose(hz);
        }
    }
    for (auto& d : dirs) {
        RestoreItem it;
        it.dir = d;
        std::map<ws, ws> kv;
        ws xml = d + L"\\PrinterDriverBackup.xml";
        if (!PathFileExistsW(xml.c_str())) xml = d + L"\\printer_meta.xml";   // earlier name
        ws ini = d + L"\\printer_meta.ini";
        if (PathFileExistsW(xml.c_str())) {
            if (!LoadMetaXml(xml, kv, it)) continue;   // also skips the app settings xml
        } else if (PathFileExistsW(ini.c_str())) {   // older backups
            static const wchar_t* keys[] = { L"PrinterName", L"Type", L"DriverName", L"PortName", L"IPAddress", L"UncPath", L"InfFile",
                                             L"IsShared", L"ShareName", L"Location", L"Comment", L"SecuritySDDL", L"BackupTime",
                                             L"Attributes", L"Priority", L"DefaultPriority", L"StartTime", L"UntilTime", L"SepFile",
                                             L"PrintProcessor", L"Datatype", L"Parameters" };
            for (auto k : keys) kv[k] = IniGet(ini, k);
            it.portReg = IniSection(ini, L"Port");
        } else {
            continue;
        }
        auto G = [&](const wchar_t* k) { auto f = kv.find(k); return f == kv.end() ? ws() : f->second; };
        it.name = G(L"PrinterName");
        if (it.name.empty()) continue;
        it.kind = TokenToKind(G(L"Type"));
        it.driver = G(L"DriverName");
        it.port = G(L"PortName");
        it.ip = G(L"IPAddress");
        it.unc = G(L"UncPath");
        it.inf = G(L"InfFile");
        it.shared = G(L"IsShared") == L"1";
        it.shareName = G(L"ShareName");
        it.location = G(L"Location");
        it.comment = G(L"Comment");
        it.sddl = G(L"SecuritySDDL");
        it.time = G(L"BackupTime");
        it.attrs = G(L"Attributes");
        it.priority = G(L"Priority");
        it.defPriority = G(L"DefaultPriority");
        it.startTime = G(L"StartTime");
        it.untilTime = G(L"UntilTime");
        it.sepFile = G(L"SepFile");
        it.procName = G(L"PrintProcessor");
        it.datatype = G(L"Datatype");
        it.params = G(L"Parameters");
        g_restore.push_back(it);
    }
    for (size_t i = 0; i < g_restore.size(); i++) {
        const RestoreItem& r = g_restore[i];
        ws port = r.kind == K_NET ? r.unc : (r.ip.empty() ? r.port : r.port + L" (" + r.ip + L")");
        ws share = r.shared ? (r.shareName.empty() ? ws(L"共用") : r.shareName) : ws(L"未共用");
        int idx = LvAdd(g_lvR, { r.name, r.driver, port, KindText(r.kind), share, r.time });
        ListView_SetCheckState(g_lvR, idx, r.kind != K_VIRT);
    }
    AppendLog(Fmt(L"掃描完成，找到 %d 筆備份", (int)g_restore.size()));
}

static bool PickFolder(HWND owner, ws& out, const wchar_t* title) {
    BROWSEINFOW bi = {};
    bi.hwndOwner = owner;
    bi.lpszTitle = title;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_EDITBOX;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return false;
    wchar_t p[MAX_PATH];
    BOOL ok = SHGetPathFromIDListW(pidl, p);
    CoTaskMemFree(pidl);
    if (ok) out = p;
    return ok != FALSE;
}

static void CheckAll(bool v) {
    HWND lv = g_curTab == 0 ? g_lvB : g_lvR;
    int n = ListView_GetItemCount(lv);
    for (int i = 0; i < n; i++) ListView_SetCheckState(lv, i, v);
}

static void StartJob(bool restore) {
    if (g_busy) return;
    ws root = Trim(GetText(g_path));
    if (root.empty()) {
        MessageBoxW(g_hwnd, restore ? L"請先選擇還原目錄。" : L"請先選擇備份目錄。", L"提示", MB_OK | MB_ICONINFORMATION);
        return;
    }
    while (root.size() > 3 && root.back() == L'\\') root.pop_back();
    Job* j = new Job();
    j->hwnd = g_hwnd;
    j->restore = restore;
    j->root = root;
    if (restore) {
        if (!PathIsDirectoryW(root.c_str())) {
            MessageBoxW(g_hwnd, L"還原目錄不存在。", L"提示", MB_OK | MB_ICONWARNING);
            delete j;
            return;
        }
        g_dirR = root;
        int n = ListView_GetItemCount(g_lvR);
        for (int i = 0; i < n && i < (int)g_restore.size(); i++)
            if (ListView_GetCheckState(g_lvR, i)) j->items.push_back(g_restore[i]);
    } else {
        int rc = SHCreateDirectoryExW(NULL, root.c_str(), NULL);
        if (rc != ERROR_SUCCESS && rc != ERROR_ALREADY_EXISTS && rc != ERROR_FILE_EXISTS) {
            MessageBoxW(g_hwnd, L"無法建立備份目錄。", L"錯誤", MB_OK | MB_ICONERROR);
            delete j;
            return;
        }
        g_dirB = root;
        int n = ListView_GetItemCount(g_lvB);
        for (int i = 0; i < n && i < (int)g_printers.size(); i++)
            if (ListView_GetCheckState(g_lvB, i)) j->printers.push_back(g_printers[i]);
        j->brm = SendMessageW(g_chkBrm, BM_GETCHECK, 0, 0) == BST_CHECKED;
    }
    if (j->items.empty() && j->printers.empty() && !j->brm) {
        MessageBoxW(g_hwnd, L"請至少勾選一個項目。", L"提示", MB_OK | MB_ICONINFORMATION);
        delete j;
        return;
    }
    SetBusy(true);
    AppendLog(restore ? L"=== 開始還原 ===" : L"=== 開始備份 ===");
    uintptr_t th = _beginthreadex(NULL, 0, WorkerProc, j, 0, NULL);
    if (!th) {
        AppendLog(L"[失敗] 無法建立工作執行緒");
        delete j;
        SetBusy(false);
        return;
    }
    CloseHandle((HANDLE)th);
}

static void StartBrmImport() {
    if (g_busy) return;
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = L"列印管理檔案 (*.printerExport)\0*.printerExport\0所有檔案 (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"選擇要匯入的 .printerExport 檔案";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    ws dir = Trim(GetText(g_path));
    if (!dir.empty() && PathIsDirectoryW(dir.c_str())) ofn.lpstrInitialDir = dir.c_str();
    if (!GetOpenFileNameW(&ofn)) return;
    if (MessageBoxW(g_hwnd, L"匯入會還原檔案中「所有」印表機、驅動程式與連接埠，並覆寫本機同名項目。\n是否繼續？",
                    L"確認匯入", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
    Job* j = new Job();
    j->hwnd = g_hwnd;
    j->restore = true;
    j->brmFile = file;
    SetBusy(true);
    AppendLog(L"=== 開始匯入列印管理檔案 ===");
    uintptr_t th = _beginthreadex(NULL, 0, WorkerProc, j, 0, NULL);
    if (!th) {
        AppendLog(L"[失敗] 無法建立工作執行緒");
        delete j;
        SetBusy(false);
        return;
    }
    CloseHandle((HANDLE)th);
}

static void LoadLogo() {
    HRSRC r = FindResourceW(g_inst, MAKEINTRESOURCEW(IDR_LOGO_PNG), RT_RCDATA);
    if (!r) return;
    HGLOBAL g = LoadResource(g_inst, r);
    void* d = g ? LockResource(g) : NULL;
    DWORD sz = SizeofResource(g_inst, r);
    if (!d || !sz) return;
    g_logoStream = SHCreateMemStream((const BYTE*)d, sz);
    if (!g_logoStream) return;
    Gdiplus::Image* img = Gdiplus::Image::FromStream(g_logoStream);
    if (!img || img->GetLastStatus() != Gdiplus::Ok || img->GetHeight() == 0) {
        delete img;
        return;
    }
    g_logo = img;
    g_logoW = (int)((double)img->GetWidth() * 40.0 / (double)img->GetHeight() + 0.5);
}

static BOOL CALLBACK SetFontProc(HWND h, LPARAM f) {
    SendMessageW(h, WM_SETFONT, (WPARAM)f, TRUE);
    return TRUE;
}

// ---------- app settings (PrinterDriverBackup.xml in DataDir) ----------
static ws SettingsPath() {
    return DataDir() + L"\\PrinterDriverBackup.xml";
}

static void SaveSettings() {
    ws cur = Trim(GetText(g_path));
    if (g_curTab == 0) g_dirB = cur; else g_dirR = cur;
    ws x = L"<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n<PrinterDriverBackupSettings Version=\"1\">\r\n";
    x += L"  <BackupDir>" + XmlEsc(g_dirB) + L"</BackupDir>\r\n";
    x += L"  <RestoreDir>" + XmlEsc(g_dirR) + L"</RestoreDir>\r\n";
    x += ws(L"  <ExportPrintBrm>") + (SendMessageW(g_chkBrm, BM_GETCHECK, 0, 0) == BST_CHECKED ? L"1" : L"0") + L"</ExportPrintBrm>\r\n";
    x += L"  <SelectedPrinters>\r\n";
    int n = ListView_GetItemCount(g_lvB);
    for (int i = 0; i < n && i < (int)g_printers.size(); i++) {
        if (!ListView_GetCheckState(g_lvB, i)) continue;
        const PrinterInfo& p = g_printers[i];
        PMeta m;
        CollectMeta(g_hwnd, p, m);
        std::vector<std::pair<ws, ws>> preg;
        if (p.kind != K_NET && !p.port.empty()) CollectPortRegistry(p.port, preg);
        x += PrinterXmlBlock(MetaKv(p, m), preg, m.devHex, m.drv);
    }
    x += L"  </SelectedPrinters>\r\n</PrinterDriverBackupSettings>\r\n";
    ws path = SettingsPath();
    if (WriteUtf8(path, x)) AppendLog(Fmt(L"設定已儲存：%s", path.c_str()));
    else AppendLog(Fmt(L"[失敗] 無法儲存設定 %s (錯誤碼 %lu)", path.c_str(), GetLastError()));
}

static void LoadSettings() {
    ws path = SettingsPath();
    IStream* stm = NULL;
    if (FAILED(SHCreateStreamOnFileW(path.c_str(), STGM_READ, &stm))) return;
    IXmlReader* rd = NULL;
    if (FAILED(CreateXmlReader(__uuidof(IXmlReader), (void**)&rd, NULL))) { stm->Release(); return; }
    rd->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit);
    rd->SetInput(stm);
    std::vector<ws> st;
    std::vector<ws> sel;
    ws text, rootName;
    bool haveSel = false;
    XmlNodeType nt;
    ws bdir, rdir, brm;
    auto finish = [&]() {
        if (st.size() == 2) {
            if (st[1] == L"BackupDir") bdir = text;
            else if (st[1] == L"RestoreDir") rdir = text;
            else if (st[1] == L"ExportPrintBrm") brm = Trim(text);
            else if (st[1] == L"SelectedPrinters") haveSel = true;
        } else if (st.size() == 3 && st[1] == L"SelectedPrinters" && st[2] == L"Printer") {
            if (!Trim(text).empty()) sel.push_back(Trim(text));   // simple format
        } else if (st.size() == 4 && st[1] == L"SelectedPrinters" && st[2] == L"Printer" && st[3] == L"PrinterName") {
            sel.push_back(text);
        }
    };
    HRESULT hr;
    while ((hr = rd->Read(&nt)) == S_OK) {
        if (nt == XmlNodeType_Element) {
            const wchar_t* ln = NULL;
            rd->GetLocalName(&ln, NULL);
            st.push_back(ln ? ln : L"");
            text.clear();
            if (st.size() == 1) rootName = st[0];
            if (rd->IsEmptyElement()) { finish(); st.pop_back(); text.clear(); }
        } else if (nt == XmlNodeType_Text || nt == XmlNodeType_CDATA) {
            const wchar_t* v = NULL;
            rd->GetValue(&v, NULL);
            if (v) text += v;
        } else if (nt == XmlNodeType_EndElement) {
            finish();
            if (!st.empty()) st.pop_back();
            text.clear();
        }
    }
    rd->Release();
    stm->Release();
    if (rootName != L"PrinterDriverBackupSettings") return;
    g_dirB = bdir;
    g_dirR = rdir;
    SetWindowTextW(g_path, g_curTab == 0 ? g_dirB.c_str() : g_dirR.c_str());
    SendMessageW(g_chkBrm, BM_SETCHECK, brm == L"1" ? BST_CHECKED : BST_UNCHECKED, 0);
    if (haveSel) {
        int n = ListView_GetItemCount(g_lvB);
        for (int i = 0; i < n && i < (int)g_printers.size(); i++)
            ListView_SetCheckState(g_lvB, i, std::find(sel.begin(), sel.end(), g_printers[i].name) != sel.end());
    }
    AppendLog(Fmt(L"已載入設定：%s", path.c_str()));
}

static void OnCreate(HWND hw) {
    g_hwnd = hw;
    HDC dc = GetDC(NULL);
    int dpi = GetDeviceCaps(dc, LOGPIXELSY);
    ReleaseDC(NULL, dc);
    g_font = CreateFontW(-MulDiv(10, dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft JhengHei UI");
    g_fontTitle = CreateFontW(-MulDiv(18, dpi, 72), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft JhengHei UI");

    LoadLogo();
    g_title = CreateWindowExW(0, L"STATIC", L"備份還原印表機驅動程式", WS_CHILD | WS_VISIBLE | SS_LEFTNOWORDWRAP | SS_CENTERIMAGE,
                              0, 0, 10, 10, hw, (HMENU)(INT_PTR)IDC_TITLE, g_inst, NULL);
    g_tab = CreateWindowExW(0, WC_TABCONTROLW, L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_TABSTOP | TCS_OWNERDRAWFIXED,
                            0, 0, 10, 10, hw, (HMENU)(INT_PTR)IDC_TAB, g_inst, NULL);
    TCITEMW ti = {};
    ti.mask = TCIF_TEXT;
    ti.pszText = (LPWSTR)L"備份印表機";
    SendMessageW(g_tab, TCM_INSERTITEMW, 0, (LPARAM)&ti);
    ti.pszText = (LPWSTR)L"還原印表機";
    SendMessageW(g_tab, TCM_INSERTITEMW, 1, (LPARAM)&ti);

    g_lvB = MakeListView(IDC_LV_BACKUP);
    g_lvR = MakeListView(IDC_LV_RESTORE);
    AddColumn(g_lvB, 0, L"印表機名稱", 220);
    AddColumn(g_lvB, 1, L"驅動程式名稱", 220);
    AddColumn(g_lvB, 2, L"連接埠/UNC路徑", 190);
    AddColumn(g_lvB, 3, L"分類", 100);
    AddColumn(g_lvB, 4, L"共用狀態", 110);
    AddColumn(g_lvR, 0, L"印表機名稱", 200);
    AddColumn(g_lvR, 1, L"驅動程式名稱", 200);
    AddColumn(g_lvR, 2, L"連接埠/IP", 180);
    AddColumn(g_lvR, 3, L"類型", 100);
    AddColumn(g_lvR, 4, L"共用設定", 100);
    AddColumn(g_lvR, 5, L"備份時間", 150);

    g_hint = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFTNOWORDWRAP | SS_CENTERIMAGE,
                             0, 0, 10, 10, hw, (HMENU)(INT_PTR)IDC_HINT, g_inst, NULL);
    g_pathLbl = CreateWindowExW(0, L"STATIC", L"備份目錄：", WS_CHILD | WS_VISIBLE | SS_LEFTNOWORDWRAP | SS_CENTERIMAGE,
                                0, 0, 10, 10, hw, (HMENU)(INT_PTR)IDC_PATHLBL, g_inst, NULL);
    g_path = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                             0, 0, 10, 10, hw, (HMENU)(INT_PTR)IDC_PATH, g_inst, NULL);
    g_log = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                            WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
                            0, 0, 10, 10, hw, (HMENU)(INT_PTR)IDC_LOG, g_inst, NULL);
    SendMessageW(g_log, EM_SETLIMITTEXT, 0x7FFFFFFE, 0);

    g_btn[0] = MakeButton(L"全選", IDC_BTN_SELALL);
    g_btn[1] = MakeButton(L"取消全選", IDC_BTN_DESEL);
    g_btn[2] = MakeButton(L"重新整理", IDC_BTN_REFRESH);
    g_btn[3] = MakeButton(L"瀏覽目錄", IDC_BTN_BROWSE);
    g_btn[4] = MakeButton(L"開始備份", IDC_BTN_BACKUP);
    g_btn[5] = MakeButton(L"開始還原", IDC_BTN_RESTORE);
    g_btn[6] = MakeButton(L"清除紀錄", IDC_BTN_CLEAR);
    g_btn[7] = MakeButton(L"匯入 .printerExport", IDC_BTN_BRMIMP);
    g_btn[8] = MakeButton(L"儲存設定", IDC_BTN_SAVE);
    g_chkBrm = CreateWindowExW(0, L"BUTTON", L"同時匯出列印管理格式 (.printerExport，整台全部印表機)",
                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                               0, 0, 10, 10, hw, (HMENU)(INT_PTR)IDC_CHK_BRM, g_inst, NULL);

    EnumChildWindows(hw, SetFontProc, (LPARAM)g_font);
    TabCtrl_SetItemSize(g_tab, 140, 32);   // after WM_SETFONT, which resets item size
    SendMessageW(g_title, WM_SETFONT, (WPARAM)g_fontTitle, TRUE);

    HICON big = LoadIconW(g_inst, MAKEINTRESOURCEW(IDI_MAIN_ICON));
    HICON sm = (HICON)LoadImageW(g_inst, MAKEINTRESOURCEW(IDI_MAIN_ICON), IMAGE_ICON,
                                 GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    SendMessageW(hw, WM_SETICON, ICON_BIG, (LPARAM)big);
    SendMessageW(hw, WM_SETICON, ICON_SMALL, (LPARAM)sm);

    g_curTab = 0;
    SwitchTab(0);
    Layout();
    RefreshPrinters();
    LoadSettings();
}

static void OnCommand(int id) {
    if (g_busy) return;
    switch (id) {
    case IDC_BTN_SELALL: CheckAll(true); break;
    case IDC_BTN_DESEL: CheckAll(false); break;
    case IDC_BTN_REFRESH:
        if (g_curTab == 0) RefreshPrinters(); else ScanRestore();
        break;
    case IDC_BTN_BROWSE: {
        ws p;
        if (PickFolder(g_hwnd, p, g_curTab == 0 ? L"選擇備份目錄" : L"選擇還原目錄")) {
            SetWindowTextW(g_path, p.c_str());
            if (g_curTab == 1) ScanRestore();
        }
        break;
    }
    case IDC_BTN_BACKUP: StartJob(false); break;
    case IDC_BTN_RESTORE: StartJob(true); break;
    case IDC_BTN_BRMIMP: StartBrmImport(); break;
    case IDC_BTN_SAVE: SaveSettings(); break;
    case IDC_BTN_CLEAR: SetWindowTextW(g_log, L""); break;
    }
}

static LRESULT CALLBACK WndProc(HWND hw, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CREATE:
        OnCreate(hw);
        return 0;
    case WM_SIZE:
        if (g_tab && w != SIZE_MINIMIZED) Layout();
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO* mm = (MINMAXINFO*)l;
        mm->ptMinTrackSize.x = 900;
        mm->ptMinTrackSize.y = 640;
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hw, &ps);
        if (g_logo) {
            Gdiplus::Graphics g(dc);
            g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            g.DrawImage(g_logo, Gdiplus::Rect(10, 8, g_logoW, 40));
        }
        EndPaint(hw, &ps);
        return 0;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)w;
        SetBkColor(dc, GetSysColor(COLOR_WINDOW));
        SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    }
    case WM_DRAWITEM:
        if (((DRAWITEMSTRUCT*)l)->CtlType == ODT_TAB) {
            DrawTab((DRAWITEMSTRUCT*)l);
            return TRUE;
        }
        if (((DRAWITEMSTRUCT*)l)->CtlType == ODT_BUTTON) {
            DrawBtn((DRAWITEMSTRUCT*)l);
            return TRUE;
        }
        break;
    case WM_NOTIFY: {
        NMHDR* nm = (NMHDR*)l;
        if (nm->hwndFrom == g_tab && nm->code == TCN_SELCHANGE) SwitchTab(TabCtrl_GetCurSel(g_tab));
        break;
    }
    case WM_COMMAND:
        if (HIWORD(w) == BN_CLICKED) OnCommand(LOWORD(w));
        return 0;
    case WM_APP_LOG: {
        ws* s = (ws*)l;
        AppendLog(*s);
        delete s;
        return 0;
    }
    case WM_APP_DONE:
        SetBusy(false);
        if (w == 0) RefreshPrinters(); else ScanRestore();
        MessageBoxW(hw, Fmt(L"%s完成：成功 %d / %d", w ? L"還原" : L"備份", (int)LOWORD(l), (int)HIWORD(l)).c_str(),
                    L"完成", MB_OK | MB_ICONINFORMATION);
        return 0;
    case WM_CLOSE:
        if (g_busy) {
            MessageBoxW(hw, L"作業進行中，請等待完成後再關閉。", L"提示", MB_OK | MB_ICONWARNING);
            return 0;
        }
        DestroyWindow(hw);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hw, m, w, l);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int nShow) {
    g_inst = hInst;
    OleInitialize(NULL);
    INITCOMMONCONTROLSEX ic = { sizeof(ic), ICC_TAB_CLASSES | ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&ic);
    Gdiplus::GdiplusStartupInput gsi;
    ULONG_PTR token = 0;
    Gdiplus::GdiplusStartup(&token, &gsi, NULL);

    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_MAIN_ICON));
    wc.hIconSm = wc.hIcon;
    wc.lpszClassName = L"PrinterDriverBackupWnd";
    RegisterClassExW(&wc);

    HWND hw = CreateWindowExW(0, wc.lpszClassName, L"備份還原印表機驅動程式", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                              CW_USEDEFAULT, CW_USEDEFAULT, 1000, 740, NULL, NULL, hInst, NULL);
    if (!hw) return 1;
    ShowWindow(hw, nShow);
    UpdateWindow(hw);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    delete g_logo;
    if (g_logoStream) g_logoStream->Release();
    Gdiplus::GdiplusShutdown(token);
    OleUninitialize();
    return (int)msg.wParam;
}
