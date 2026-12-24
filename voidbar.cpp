// voidbar - barra de tarefas leve em c++ / win32 puro
// alvo windows 10: sem isto alguns mingw escondem apis como idesktopwallpaper
#undef _WIN32_WINNT
#undef WINVER
#undef NTDDI_VERSION
#define _WIN32_WINNT 0x0A00
#define WINVER 0x0A00
#define NTDDI_VERSION 0x0A000000
#include <winsock2.h> // antes de windows.h: usado pelo widget de rede
#include <ws2tcpip.h>
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <commdlg.h>
#include <commctrl.h>
#include <shlobj.h>
#include <propsys.h>
#include <vector>
#include <string>
#include <map>
#include <tlhelp32.h>
#include <psapi.h>
#include <algorithm>
#include <cmath>
#include <memory>

enum { WM_APPBAR = WM_APP + 1, WM_TRAY, T_REFRESH = 1, T_CLOCK, ID_TOGGLE = 100, ID_EXIT, ID_SETTINGS, ID_TASKMGR,
       ID_LABELS = 200, ID_COLOR, ID_DEFAULT, ID_TOP, ID_BOTTOM };

struct Task { HWND hwnd; INT_PTR id; std::wstring title; HICON icon; RECT rc; std::wstring key; std::vector<HWND> group;
              std::vector<HMONITOR> mons; // monitor de cada janela do grupo (so com mais de um monitor)
              std::wstring app; }; // id do app da store ou web; key e este id ou, nos outros, o caminho do .exe
static bool Has(const Task& t, HWND h) { return std::find(t.group.begin(), t.group.end(), h) != t.group.end(); }
struct Pin { std::wstring lnk, exe, name; HICON icon; std::wstring app; };
// identifica o botao de um fixado; igual a key das janelas do mesmo programa
static const std::wstring& PinKey(const Pin& p) { return !p.app.empty() ? p.app : !p.exe.empty() ? p.exe : p.lnk; }
enum { T_PREVIEW = 3, T_ENTER, T_TRAY, T_ANIM, T_REBUILD = 50, T_RESTART, T_FIXMAX = 60 };
enum { ID_ANIM = 210, ID_SMALL, ID_MEDIUM, ID_LARGE };
static std::wstring AppIdOf(HWND h, const std::wstring& exe);
static std::vector<Pin> g_pins;
static HWND g_preview, g_cal;
static std::wstring g_previewTitle;
static HWND g_host, g_trayWin; // bandeja (tray.h)
static HWND NativeTray();
static void StartTrayHost(), StopTrayHost(), RaiseTrayHost();
static void HidePreview();
static void Launch(const std::wstring& target, const std::wstring& args = L"");

static HWND g_bar;
static bool Ours(HWND h) { DWORD pid = 0; GetWindowThreadProcessId(h, &pid); return pid == GetCurrentProcessId(); }
static std::vector<Task> g_tasks;
// selo de cada janela (ex.: mencoes do discord), enviado pelo itaskbarlist3::setoverlayicon dos programas
static std::map<HWND, HICON> g_overlay;
// mensagens que o itaskbarlist manda para a janela em "taskbandhwnd" (wparam: janela do programa)
enum { WM_TBL_PROGRESS = WM_USER + 64, WM_TBL_PROGSTATE = WM_USER + 65, WM_TBL_OVERLAY = WM_USER + 79 };
// progresso de cada janela (setprogressvalue / setprogressstate): downloads, copias etc.
struct Progress { int value = -1, state = 0; }; // value: 0 a 100, -1 = nao informado; state: tbpflag
static std::map<HWND, Progress> g_progress;
// janelas pedindo atencao, com o titulo que tinham ao piscar (ver onshell)
static std::map<HWND, std::wstring> g_flash;
static std::vector<HWND> g_bars; // uma barra por monitor; g_bars[0] == g_bar
static HWND g_active, g_painting;
static std::vector<std::wstring> g_order;
static bool g_dragging;
static int g_startX;
static std::wstring g_lastTarget;
static void Redraw() { for (HWND h : g_bars) InvalidateRect(h, nullptr, FALSE); }
static bool g_anim = true;
static int g_size = 100; // 85, 100 ou 135 (%)
static HFONT g_barFont;
static std::map<INT_PTR, int> g_lvHover, g_lvActive; // progresso das animacoes, 0 a 100
static void Animate() {
    Redraw();
    if (g_anim) SetTimer(g_bar, T_ANIM, 15, nullptr);
}
// agenda a atualizacao da lista de janelas. cada aviso adia um pouco, para juntar varios numa so,
// mas com limite: um programa que troca o titulo sem parar adiava a atualizacao para sempre.
static ULONGLONG g_refreshSince; // quando o primeiro aviso pendente chegou (0: nenhum)
static void QueueRefresh(UINT ms) {
    ULONGLONG now = GetTickCount64();
    if (!g_refreshSince) g_refreshSince = now;
    else if (now - g_refreshSince >= 300) return; // ja esperou demais: deixa o timer atual vencer
    SetTimer(g_bar, T_REFRESH, ms, nullptr);
}
static void CancelRefresh() { KillTimer(g_bar, T_REFRESH); g_refreshSince = 0; }
static int Level(std::map<INT_PTR, int>& m, INT_PTR id, bool on) { return g_anim ? m[id] : on ? 100 : 0; }
static bool g_on = false;
static UINT g_shellMsg, g_taskbarMsg;
static HWINEVENTHOOK g_hook;
static HFONT g_font, g_iconFont;
enum { HIT_START = 1, HIT_PEEK, HIT_CLOCK, HIT_TRAY, HIT_MORE }; // fixados fechados: 100+ // botoes de janela usam o proprio hwnd como id
static INT_PTR g_hover, g_down;
static int g_dpi = 96;
static const COLORREF DEFAULT_COLOR = RGB(30, 34, 42);
static COLORREF g_color = DEFAULT_COLOR;
static bool g_labels = true, g_bottom = false;
static bool g_perMonitor = true; // cada barra so com as janelas do seu monitor (desligado: todas em todas, como o windows)
static HWND g_settings;

static int S(int v) { return MulDiv(v, g_dpi, 96); }
static int B(int v);
#include "lang.h"

// ---------- dpi por monitor ----------
// g_dpi e o do monitor da barra em uso (g_active); paint e position trocam por um momento para o
// da barra que estao tratando. cada dpi tem as suas fontes, criadas na primeira vez que aparece.
static int g_sysDpi = 96;
struct DpiFonts { HFONT bar, icon, ui; };
static std::map<int, DpiFonts> g_fontSet;
static HMONITOR BarMonitor(HWND bar) {
    HMONITOR m = bar ? (HMONITOR)GetWindowLongPtrW(bar, GWLP_USERDATA) : nullptr;
    return m ? m : MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
}
static int DpiOf(HWND bar) {
    typedef HRESULT (WINAPI *GetDpi)(HMONITOR, int, UINT*, UINT*);
    static GetDpi get = (GetDpi)(void*)GetProcAddress(LoadLibraryW(L"shcore.dll"), "GetDpiForMonitor");
    UINT x = 0, y = 0;
    return get && SUCCEEDED(get(BarMonitor(bar), 0, &x, &y)) && x ? (int)x : g_sysDpi;
}
static int B(int v);
static void UseDpi(int dpi) {
    g_dpi = dpi;
    DpiFonts& f = g_fontSet[dpi];
    if (!f.bar) {
        f.bar = CreateFontW(-B(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        f.icon = CreateFontW(-B(15), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe MDL2 Assets");
        f.ui = CreateFontW(-S(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    }
    g_barFont = f.bar; g_iconFont = f.icon; g_font = f.ui;
}
struct DpiScope { // troca o dpi ate o fim do bloco (nao usar em volta de algo que processe mensagens)
    int old;
    explicit DpiScope(int dpi) : old(g_dpi) { if (dpi != g_dpi) UseDpi(dpi); }
    ~DpiScope() { if (old != g_dpi) UseDpi(old); }
};
static void SetActive(HWND bar) { // barra sob o mouse: popups e medidas seguem o dpi dela
    g_active = bar;
    int dpi = DpiOf(bar);
    if (dpi != g_dpi) UseDpi(dpi);
}
// monitor de uma janela; minimizada, o da posicao em que ela volta
static HMONITOR WinMonitor(HWND w) {
    WINDOWPLACEMENT p = {sizeof p};
    if (IsIconic(w) && GetWindowPlacement(w, &p)) return MonitorFromRect(&p.rcNormalPosition, MONITOR_DEFAULTTONEAREST);
    return MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST);
}
// janelas do botao que estao no monitor desta barra (com um monitor so: todas)
static std::vector<HWND> Here(const Task& t, HWND bar) {
    if (!g_perMonitor || g_bars.size() <= 1 || !t.hwnd || t.mons.size() != t.group.size()) return t.group;
    HMONITOR m = BarMonitor(bar);
    std::vector<HWND> list;
    for (size_t i = 0; i < t.group.size(); i++) if (t.mons[i] == m) list.push_back(t.group[i]);
    return list;
}

// ---------- lista de janelas ----------
static bool IsTaskWindow(HWND h) {
    if (h == g_bar || !IsWindowVisible(h) || !GetWindowTextLengthW(h)) return false;
    LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    if (!(ex & WS_EX_APPWINDOW) && ((ex & WS_EX_TOOLWINDOW) || GetWindow(h, GW_OWNER))) return false;
    int cloaked = 0; // janelas ocultas (uwp suspensa, outra area de trabalho virtual)
    DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
    return !cloaked;
}

static HICON IconOf(HWND h, bool* real = nullptr) {
    DWORD_PTR r = 0;
    if (!IsHungAppWindow(h)) SendMessageTimeoutW(h, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG, 50, &r);
    if (!r) r = GetClassLongPtrW(h, GCLP_HICON);
    if (!r) r = GetClassLongPtrW(h, GCLP_HICONSM);
    if (real) *real = r != 0;
    return r ? (HICON)r : LoadIconW(nullptr, IDI_APPLICATION);
}

// cache por janela: caminho do .exe, id do app e icone. sem isto cada atualizacao abria um
// processo e mandava wm_geticon para todas as janelas, e o id de apps uwp (chamada com entre
// processos que pode travar) era consultado varias vezes por janela.
struct WinInfo { DWORD pid; std::wstring exe, app; bool appDone; ULONGLONG appSince; HICON icon; bool iconReal; ULONGLONG iconTick; };
static std::map<HWND, WinInfo> g_winCache;
static std::wstring QueryAppId(HWND h, const std::wstring& exe);

static WinInfo& InfoOf(HWND h) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    auto it = g_winCache.find(h);
    if (it != g_winCache.end() && it->second.pid == pid) return it->second;
    WinInfo w = {};
    w.pid = pid;
    DWORD size = MAX_PATH;
    wchar_t path[MAX_PATH] = L"";
    if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        QueryFullProcessImageNameW(p, 0, path, &size);
        CloseHandle(p);
    }
    w.exe = path;
    return g_winCache[h] = w;
}
static HICON CachedIcon(HWND h) {
    WinInfo& w = InfoOf(h);
    ULONGLONG now = GetTickCount64();
    if (!w.icon || !w.iconReal || now - w.iconTick > 5000) {
        w.icon = IconOf(h, &w.iconReal);
        w.iconTick = now;
    }
    return w.icon;
}
static std::wstring AppIdOf(HWND h, const std::wstring& exe) {
    if (!h) return L"";
    WinInfo& w = InfoOf(h);
    if (!w.appDone) {
        if (IsHungAppWindow(h)) return L""; // janela travada: a consulta poderia bloquear a barra inteira
        ULONGLONG now = GetTickCount64();
        if (!w.appSince) w.appSince = now;
        w.app = QueryAppId(h, exe);
        // o programa pode informar o id pouco depois de abrir a janela: insiste por alguns segundos
        w.appDone = !w.app.empty() || now - w.appSince > 5000;
    }
    return w.app;
}

static BOOL CALLBACK Collect(HWND h, LPARAM p) {
    if (IsTaskWindow(h)) ((std::vector<HWND>*)p)->push_back(h);
    return TRUE;
}

// ---------- id dos apps (appusermodelid) ----------
// propriedades que o programa poe na janela ou no atalho: 2 comando, 3 icone, 4 nome, 5 id
static PROPERTYKEY AppProp(DWORD pid) { return {{0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}}, pid}; }
static std::wstring StoreText(IPropertyStore* store, DWORD pid) {
    std::wstring s;
    PROPVARIANT v; PropVariantInit(&v);
    if (SUCCEEDED(store->GetValue(AppProp(pid), &v)) && v.vt == VT_LPWSTR && v.pwszVal) s = v.pwszVal;
    PropVariantClear(&v);
    return s;
}
static std::wstring WindowText(HWND h, DWORD pid) {
    std::wstring s;
    IPropertyStore* store = nullptr;
    if (SUCCEEDED(SHGetPropertyStoreForWindow(h, __uuidof(IPropertyStore), (void**)&store))) { s = StoreText(store, pid); store->Release(); }
    return s;
}
// app web instalado pelo chrome, edge, brave etc.: "Brave._crx_abcdef"
static bool IsWebApp(const std::wstring& id) { return id.find(L"._crx_") != std::wstring::npos; }
// so estes ids viram botao proprio: web e store ("familia!app"). os outros (ex.: "Brave", do
// navegador comum) continuam agrupados pelo .exe, como os fixados que ja existem.
static bool OwnButton(const std::wstring& id) { return IsWebApp(id) || id.find(L'!') != std::wstring::npos; }

static void PinDir(wchar_t* dir) {
    ExpandEnvironmentStringsW(L"%APPDATA%\\VoidBar\\", dir, MAX_PATH);
    if (!CreateDirectoryW(dir, nullptr)) return; // ja existe
    wchar_t old[MAX_PATH];
    ExpandEnvironmentStringsW(L"%APPDATA%\\Microsoft\\Internet Explorer\\Quick Launch\\User Pinned\\TaskBar\\", old, MAX_PATH);
    WIN32_FIND_DATAW f;
    HANDLE find = FindFirstFileW((std::wstring(old) + L"*.lnk").c_str(), &f);
    if (find == INVALID_HANDLE_VALUE) return;
    do CopyFileW((std::wstring(old) + f.cFileName).c_str(), (std::wstring(dir) + f.cFileName).c_str(), TRUE);
    while (FindNextFileW(find, &f));
    FindClose(find);
}

// atalhos fixados (apps da microsoft store nao criam atalho nesta pasta)
static void LoadPins() {
    for (auto& p : g_pins) DestroyIcon(p.icon);
    g_pins.clear();
    wchar_t dir[MAX_PATH];
    PinDir(dir);
    WIN32_FIND_DATAW f;
    HANDLE find = FindFirstFileW((std::wstring(dir) + L"*.lnk").c_str(), &f);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring lnk = std::wstring(dir) + f.cFileName, name = f.cFileName;
        name.resize(name.size() - 4);
        wchar_t exe[MAX_PATH] = L"";
        std::wstring app;
        IShellLinkW* link;
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&link))) {
            IPersistFile* file;
            if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, (void**)&file))) {
                IPropertyStore* store;
                if (SUCCEEDED(file->Load(lnk.c_str(), STGM_READ))) {
                    link->GetPath(exe, MAX_PATH, nullptr, 0);
                    if (SUCCEEDED(link->QueryInterface(__uuidof(IPropertyStore), (void**)&store))) { app = StoreText(store, 5); store->Release(); }
                    if (!OwnButton(app)) app.clear();
                }
                file->Release();
            }
            link->Release();
        }
        if (!*exe && app.empty() && name.find(L"Explor") != std::wstring::npos)
            ExpandEnvironmentStringsW(L"%WINDIR%\\explorer.exe", exe, MAX_PATH);
        SHFILEINFOW info = {};
        SHGetFileInfoW(lnk.c_str(), 0, &info, sizeof info, SHGFI_ICON | SHGFI_LARGEICON);
        g_pins.push_back({lnk, exe, name, info.hIcon, app});
    } while (FindNextFileW(find, &f));
    FindClose(find);
}

static std::wstring ExeOf(HWND h) { return InfoOf(h).exe; }

static size_t Rank(const std::wstring& key) {
    size_t i = 0;
    while (i < g_order.size() && lstrcmpiW(g_order[i].c_str(), key.c_str())) i++;
    return i;
}
static void SortTasks() { // janelas do mesmo programa ficam juntas
    for (auto& t : g_tasks) if (Rank(t.key) == g_order.size()) g_order.push_back(t.key);
    std::stable_sort(g_tasks.begin(), g_tasks.end(),
                     [](const Task& a, const Task& b) { return Rank(a.key) < Rank(b.key); });
}
static void SaveOrder() {
    std::wstring all;
    for (auto& k : g_order) all += k + L"|";
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\VoidBar", L"Ordem", REG_SZ, all.c_str(),
                    (DWORD)((all.size() + 1) * sizeof(wchar_t)));
}
static void LoadOrder() {
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\VoidBar", L"Ordem", RRF_RT_REG_SZ, nullptr, nullptr, &size)) return;
    std::wstring all(size / sizeof(wchar_t), 0);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\VoidBar", L"Ordem", RRF_RT_REG_SZ, nullptr, &all[0], &size)) return;
    for (size_t a = 0, b; (b = all.find(L'|', a)) != std::wstring::npos; a = b + 1)
        g_order.push_back(all.substr(a, b - a));
}

static void AddWindow(HWND h) {
    wchar_t title[200] = L"";
    GetWindowTextW(h, title, 200);
    std::wstring exe = ExeOf(h), app = AppIdOf(h, exe);
    g_tasks.push_back({h, (INT_PTR)h, title, CachedIcon(h), {}, app.empty() ? exe : app, {}, {}, app});
}

static void Refresh() {
    std::vector<HWND> now, order;
    EnumWindows(Collect, (LPARAM)&now);
    for (auto& t : g_tasks)
        if (std::find(now.begin(), now.end(), t.hwnd) != now.end()) order.push_back(t.hwnd);
    for (HWND h : now)
        if (std::find(order.begin(), order.end(), h) == order.end()) order.push_back(h);
    for (auto it = g_overlay.begin(); it != g_overlay.end();) // selos de janelas que fecharam (as de outra area de trabalho virtual ficam)
        if (!IsWindow(it->first)) { DestroyIcon(it->second); it = g_overlay.erase(it); }
        else ++it;
    for (auto it = g_progress.begin(); it != g_progress.end();) it = IsWindow(it->first) ? std::next(it) : g_progress.erase(it);
    const HWND front = GetForegroundWindow(); // a janela em uso nao precisa mais chamar atencao
    for (auto it = g_flash.begin(); it != g_flash.end();) it = IsWindow(it->first) && it->first != front ? std::next(it) : g_flash.erase(it);
    for (auto it = g_winCache.begin(); it != g_winCache.end();) // esquece janelas que fecharam
        it = std::find(now.begin(), now.end(), it->first) == now.end() ? g_winCache.erase(it) : std::next(it);
    std::vector<std::wstring> names; // key de cada janela
    for (HWND h : order) { std::wstring exe = ExeOf(h), app = AppIdOf(h, exe); names.push_back(app.empty() ? exe : app); }
    g_tasks.clear();
    for (size_t i = 0; i < g_pins.size(); i++) { // fixados primeiro, abertos ou nao
        bool open = false;
        for (size_t j = 0; j < order.size(); j++)
            if (order[j] && !names[j].empty() && !lstrcmpiW(names[j].c_str(), PinKey(g_pins[i]).c_str())) {
                AddWindow(order[j]);
                order[j] = nullptr;
                open = true;
            }
        if (!open) g_tasks.push_back({nullptr, (INT_PTR)(100 + i), g_pins[i].name, g_pins[i].icon, {},
                                   PinKey(g_pins[i]), {}, {}, g_pins[i].app});
    }
    for (HWND h : order) if (h) AddWindow(h);
    SortTasks();
    // um botao por programa. apps da store e web dividem o .exe com outros: a key deles e o id
    std::vector<Task> merged;
    for (auto& t : g_tasks) {
        Task* same = nullptr;
        if (t.hwnd) for (auto& m : merged) if (m.hwnd && !lstrcmpiW(m.key.c_str(), t.key.c_str())) same = &m;
        if (same) { same->group.push_back(t.hwnd); continue; }
        merged.push_back(t);
        if (t.hwnd) merged.back().group = {t.hwnd};
    }
    g_tasks.swap(merged);
    if (g_perMonitor && g_bars.size() > 1) // cada barra mostra so as janelas do seu monitor
        for (auto& t : g_tasks) for (HWND h : t.group) t.mons.push_back(WinMonitor(h));
    // esquece o estado de animacao de botoes que sumiram (os ids sao hwnds: a lista so crescia)
    for (auto* m : {&g_lvHover, &g_lvActive})
        for (auto it = m->begin(); it != m->end();) {
            bool keep = it->first < 100;
            for (auto& t : g_tasks) if (t.id == it->first) { keep = true; break; }
            it = keep ? std::next(it) : m->erase(it);
        }
    Animate();
}

// ---------- desenho ----------
static void Box(HDC dc, RECT r, COLORREF c) {
    SetDCBrushColor(dc, c);
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
}
static void Text(HDC dc, const wchar_t* s, RECT r, UINT align) {
    DrawTextW(dc, s, -1, &r, align | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
}

// cores derivadas da cor escolhida, legiveis em fundo claro ou escuro
static bool IsLight() {
    return (GetRValue(g_color) * 299 + GetGValue(g_color) * 587 + GetBValue(g_color) * 114) / 1000 > 140;
}
static COLORREF Offset(COLORREF c, int d) {
    auto f = [d](int v) { return std::max(0, std::min(255, v + d)); };
    return RGB(f(GetRValue(c)), f(GetGValue(c)), f(GetBValue(c)));
}
static COLORREF Tint(int d) { return Offset(g_color, IsLight() ? -d : d); }
static COLORREF Mix(COLORREF a, COLORREF b, int p) { // p% de b sobre a
    auto f = [p](int x, int y) { return x + (y - x) * p / 100; };
    return RGB(f(GetRValue(a), GetRValue(b)), f(GetGValue(a), GetGValue(b)), f(GetBValue(a), GetBValue(b)));
}
static const COLORREF ATTENTION = RGB(240, 140, 30);

// realce com o cursor em cima e enquanto pressionado
static COLORREF Shade(INT_PTR id, COLORREF c) {
    if (g_painting != g_active) return c;
    int d = 0;
    if (g_dragging && g_down == id) d = IsLight() ? -42 : -14;
    else if (g_down) { if (g_down == id && g_hover == id) d = IsLight() ? -42 : -14; }
    else d = (IsLight() ? -24 : 26) * Level(g_lvHover, id, g_hover == id) / 100;
    return Offset(c, d);
}

// bitmap da barra durante o paint: permite mexer nos pixels dos cantos direto na memoria
// (getpixel/setpixelv por pixel eram o trecho mais caro do desenho)
static HDC g_dibDc;
static DWORD* g_dibPx;
static int g_dibW, g_dibH;

// cobertura (0..256) de cada pixel do canto para um dado raio; calculada uma vez por raio
static const std::vector<int>& CornerMask(int rad) {
    static std::map<int, std::vector<int>> cache;
    std::vector<int>& m = cache[rad];
    if (m.empty()) {
        m.resize((size_t)rad * rad);
        for (int y = 0; y < rad; y++)
            for (int x = 0; x < rad; x++) {
                double a = std::min(1.0, rad - std::hypot(rad - x - .5, rad - y - .5) + .5);
                m[(size_t)y * rad + x] = a <= 0 ? 0 : (int)(a * 256);
            }
    }
    return m;
}

// retangulo arredondado com bordas suaves (so os cantos sao calculados pixel a pixel)
static void Round(HDC dc, RECT r, COLORREF c, int rad) {
    int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 0 || h <= 0 || c == g_color) return; // igual ao fundo: nada a desenhar
    rad = std::min(rad, std::min(w, h) / 2);
    Box(dc, {r.left + rad, r.top, r.right - rad, r.bottom}, c);
    if (rad <= 0) return;
    Box(dc, {r.left, r.top + rad, r.left + rad, r.bottom - rad}, c);
    Box(dc, {r.right - rad, r.top + rad, r.right, r.bottom - rad}, c);
    const std::vector<int>& mask = CornerMask(rad);
    const bool direct = dc == g_dibDc && g_dibPx;
    if (direct) GdiFlush(); // o que o gdi ja desenhou precisa estar na memoria antes de lermos
    const int cr = GetRValue(c), cg = GetGValue(c), cb = GetBValue(c);
    for (int y = 0; y < rad; y++)
        for (int x = 0; x < rad; x++) {
            int a = mask[(size_t)y * rad + x];
            if (a <= 0) continue;
            const POINT pts[] = {{r.left + x, r.top + y}, {r.right - 1 - x, r.top + y},
                                 {r.left + x, r.bottom - 1 - y}, {r.right - 1 - x, r.bottom - 1 - y}};
            for (POINT p : pts) {
                if (direct) {
                    if (p.x < 0 || p.y < 0 || p.x >= g_dibW || p.y >= g_dibH) continue;
                    DWORD& px = g_dibPx[(size_t)p.y * g_dibW + p.x];
                    int ob = px & 255, og = (px >> 8) & 255, orr = (px >> 16) & 255;
                    px = (DWORD)(orr + (cr - orr) * a / 256) << 16 | (DWORD)(og + (cg - og) * a / 256) << 8 |
                         (DWORD)(ob + (cb - ob) * a / 256);
                } else {
                    COLORREF o = GetPixel(dc, p.x, p.y);
                    if (o == CLR_INVALID) continue;
                    SetPixelV(dc, p.x, p.y, RGB(GetRValue(o) + (cr - (int)GetRValue(o)) * a / 256,
                                               GetGValue(o) + (cg - (int)GetGValue(o)) * a / 256,
                                               GetBValue(o) + (cb - (int)GetBValue(o)) * a / 256));
                }
            }
        }
}

#include "widgets.h"

// botoes que nao cabem antes dos widgets vao para o menu do botao "mais" (g_morerc)
static RECT g_moreRc;
static std::vector<INT_PTR> g_moreIds;
static void Layout(HWND bar, int right, int H) {
    int x = B(46), pinned = 0, open = 0, limit = right - B(104) - WidgetsWidth();
    g_moreRc = {}; g_moreIds.clear();
    std::vector<Task*> shown;
    for (auto& t : g_tasks) {
        t.rc = {}; // fora desta barra: retangulo vazio, nao desenha nem recebe clique
        if (t.hwnd && Here(t, bar).empty()) continue;
        shown.push_back(&t);
        (t.hwnd ? open : pinned)++;
    }
    int w = open ? std::min(B(g_labels ? 190 : 40), (limit - x - pinned * B(40)) / open) : 0;
    bool overflow = open ? w < B(36) : x + pinned * B(40) > limit;
    if (overflow) { w = B(40); limit -= B(34); } // so icones, e espaco para o botao "mais"
    for (Task* t : shown) {
        int iw = t->hwnd ? w : B(40);
        if (overflow && (!g_moreIds.empty() || x + iw > limit)) { g_moreIds.push_back(t->id); continue; }
        t->rc = {x, B(3), x + iw - B(3), H - B(3)};
        x += iw;
    }
    if (!g_moreIds.empty()) g_moreRc = {x, B(3), x + B(31), H - B(3)};
}

static HWINEVENTHOOK g_winHook, g_winHook2, g_winHook3;
#include "glass.h"

// superficie de desenho de cada barra, guardada entre pinturas. antes um dc e um bitmap do
// tamanho da barra eram criados e destruidos a cada pintura (ate 66 por segundo nas animacoes).
struct Surface { HDC dc; HBITMAP bmp; HGDIOBJ old; DWORD* px; int w, h; };
static std::map<HWND, Surface> g_surf;
static void FreeSurface(HWND h) {
    auto it = g_surf.find(h);
    if (it == g_surf.end()) return;
    SelectObject(it->second.dc, it->second.old);
    DeleteObject(it->second.bmp); DeleteDC(it->second.dc);
    g_surf.erase(it);
}
static Surface* SurfaceFor(HWND h, HDC screen, int w, int hh) {
    auto it = g_surf.find(h);
    if (it != g_surf.end() && it->second.w == w && it->second.h == hh) return &it->second;
    FreeSurface(h);
    BITMAPINFO info = {{sizeof(BITMAPINFOHEADER), w, -hh, 1, 32, BI_RGB}};
    Surface s = {CreateCompatibleDC(screen), nullptr, nullptr, nullptr, w, hh};
    s.bmp = CreateDIBSection(screen, &info, DIB_RGB_COLORS, (void**)&s.px, nullptr, 0);
    if (!s.dc || !s.bmp) { if (s.bmp) DeleteObject(s.bmp); if (s.dc) DeleteDC(s.dc); return nullptr; }
    s.old = SelectObject(s.dc, s.bmp);
    return &(g_surf[h] = s);
}

static bool Flashing(const std::vector<HWND>& wins) {
    for (HWND w : wins) if (g_flash.count(w)) return true;
    return false;
}
// preenche o fundo do botao com o progresso. com varias janelas vale a mais urgente: erro,
// pausado, normal e por ultimo o indeterminado (botao inteiro em tom fraco, sem timer de animacao)
static void DrawProgress(HDC dc, RECT r, const std::vector<HWND>& wins) {
    auto rank = [](int s) { return s & TBPF_ERROR ? 4 : s & TBPF_PAUSED ? 3 : s & TBPF_NORMAL ? 2 : 1; };
    const Progress* p = nullptr;
    for (HWND w : wins) {
        auto it = g_progress.find(w);
        if (it != g_progress.end() && (!p || rank(it->second.state) > rank(p->state))) p = &it->second;
    }
    if (!p) return;
    int kind = rank(p->state), percent = p->value;
    if (kind == 1 || (percent < 0 && kind > 2)) percent = 100; // erro ou pausa sem valor: botao inteiro
    if (percent <= 0) return;
    COLORREF c = kind == 4 ? RGB(220, 60, 60) : kind == 3 ? RGB(220, 180, 40) : RGB(30, 180, 80);
    r.right = r.left + std::max(B(4), (int)(r.right - r.left) * percent / 100);
    Round(dc, r, Mix(g_color, c, kind == 1 ? 25 : 50), B(6));
}

// hora e data no formato regional do windows. a data sai sem o ano, que nao cabe na barra: do
// formato curto (ex.: "M/d/yyyy", "yyyy-MM-dd") fica so a parte do dia e do mes.
static int g_clockMinute = -1; // minuto ja formatado; -1 refaz (hora ou formato regional mudou)
static std::wstring g_clockTime, g_clockDate;
static std::wstring DayMonthFormat(std::wstring f) {
    size_t first = f.find_first_of(L"dM"), last = f.find_last_of(L"dM"), year = f.find(L'y');
    if (first == std::wstring::npos || year == std::wstring::npos) return f;
    if (year > last) return f.substr(0, last + 1);
    if (year < first) return f.substr(first);
    return f;
}
static void UpdateClock() {
    SYSTEMTIME st; GetLocalTime(&st);
    int minute = ((st.wMonth * 32 + st.wDay) * 24 + st.wHour) * 60 + st.wMinute;
    if (minute == g_clockMinute) return;
    g_clockMinute = minute;
    wchar_t s[80] = L"", f[80] = L"";
    if (!GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &st, nullptr, s, 80)) wsprintfW(s, L"%02d:%02d", st.wHour, st.wMinute);
    g_clockTime = s;
    GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SSHORTDATE, f, 80);
    std::wstring format = DayMonthFormat(f);
    if (format.empty() || !GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &st, format.c_str(), s, 80, nullptr)) wsprintfW(s, L"%02d/%02d", st.wDay, st.wMonth);
    g_clockDate = s;
}

static void PaintBar(HWND h);
static void Paint(HWND h) { // desenha no dpi do monitor desta barra e volta ao da barra em uso
    int dpi = g_dpi, own = DpiOf(h);
    if (own != dpi) UseDpi(own);
    PaintBar(h);
    if (own != dpi) UseDpi(dpi);
}
static void PaintBar(HWND h) {
    g_painting = h;
    PAINTSTRUCT ps;
    HDC screen = BeginPaint(h, &ps);
    RECT c; GetClientRect(h, &c);
    Surface* surf = c.right > 0 && c.bottom > 0 ? SurfaceFor(h, screen, c.right, c.bottom) : nullptr;
    if (!surf) { EndPaint(h, &ps); return; }
    HDC dc = surf->dc;
    DWORD* pixels = surf->px;
    HGDIOBJ oldFont = SelectObject(dc, g_barFont);
    g_dibDc = dc; g_dibPx = pixels; g_dibW = c.right; g_dibH = c.bottom;
    SetBkMode(dc, TRANSPARENT);
    const COLORREF fore = IsLight() ? RGB(20, 22, 28) : RGB(236, 239, 244);
    SetTextColor(dc, fore);
    Box(dc, c, g_color);
    g_glassNow = GlassOn(h);
    const std::vector<DWORD>* back = g_glassNow && pixels ? &BackdropFor(h, c.right, c.bottom) : nullptr;
    if (back && back->size() == (size_t)c.right * c.bottom) {
        GdiFlush();
        std::copy(back->begin(), back->end(), pixels);
    } else Box(dc, g_bottom ? RECT{0, 0, c.right, 1} : RECT{0, c.bottom - 1, c.right, c.bottom}, Tint(30));
    g_back[h].on = g_glassNow;

    const COLORREF bg = g_color;
    int H = c.bottom, right = c.right;
    Round(dc, {B(2), B(3), B(42), H - B(3)}, Shade(HIT_START, bg), B(6));
    Round(dc, {right - B(10), 0, right, H}, Shade(HIT_PEEK, bg), 0);
    Box(dc, {right - B(10), B(6), right - B(10) + 1, H - B(6)}, Tint(60));
    Round(dc, {right - B(70), B(3), right - B(12), H - B(3)}, Shade(HIT_CLOCK, bg), B(6));
    Round(dc, {right - B(100), B(3), right - B(72), H - B(3)}, Shade(HIT_TRAY, bg), B(6));
    UpdateClock();
    Text(dc, g_clockTime.c_str(), {right - B(70), B(2), right - B(12), H / 2 + B(1)}, DT_CENTER);
    SetTextColor(dc, Tint(150));
    Text(dc, g_clockDate.c_str(), {right - B(70), H / 2 - B(1), right - B(12), H - B(2)}, DT_CENTER);
    SetTextColor(dc, fore);
    SelectObject(dc, g_iconFont);
    Text(dc, L"\uE71D", {0, 0, B(44), H}, DT_CENTER);
    Text(dc, L"\uE70E", {right - B(100), 0, right - B(72), H}, DT_CENTER);
    SelectObject(dc, g_barFont);

    DrawWidgets(dc, right, H);
    Layout(h, right, H);
    HWND fg = GetForegroundWindow();
    bool activeMore = false, flashMore = false;
    for (auto& t : g_tasks) if (Has(t, fg) && std::count(g_moreIds.begin(), g_moreIds.end(), t.id)) activeMore = true;
    for (auto& t : g_tasks) if (t.hwnd && std::count(g_moreIds.begin(), g_moreIds.end(), t.id) && Flashing(Here(t, h))) flashMore = true;
    if (g_moreRc.right) { // botao "mais": em destaque se a janela ativa (ou uma pedindo atencao) esta no menu
        Round(dc, g_moreRc, Shade(HIT_MORE, flashMore ? Mix(g_color, ATTENTION, 60) : Tint(activeMore ? 40 : 16)), B(6));
        SelectObject(dc, g_iconFont);
        Text(dc, L"\uE712", g_moreRc, DT_CENTER);
        SelectObject(dc, g_barFont);
    }
    for (auto& t : g_tasks) {
        if (t.rc.right <= t.rc.left) continue; // em outro monitor ou no menu "mais"
        std::vector<HWND> here = t.hwnd ? Here(t, h) : std::vector<HWND>();
        size_t count = here.size();
        int x = t.rc.left, iw = t.rc.right - x + B(3);
        bool active = Has(t, fg), label = g_labels && t.hwnd && iw > B(50);
        Round(dc, t.rc, Shade(t.id, !t.hwnd ? bg : Flashing(here) ? Mix(g_color, ATTENTION, 60) : Tint(active ? 40 : 16)), B(6));
        DrawProgress(dc, t.rc, here);
        if (t.hwnd) { // traco: so programas abertos; longo e azul no ativo
            int lv = Level(g_lvActive, t.id, active), mid = (t.rc.left + t.rc.right) / 2;
            int half = B(5) + std::max(0, (int)(t.rc.right - t.rc.left) / 2 - B(9)) * lv / 100;
            COLORREF line = active ? RGB(64, 156, 255) : Tint(110);
            bool many = count > 1;
            Round(dc, {mid - half, H - B(7), mid + half - (many ? B(5) : 0), H - B(4)}, line, B(2));
            if (many) { // segundo traco e "folha" atras: ha mais de uma janela
                Round(dc, {mid + half - B(3), H - B(7), mid + half + B(1), H - B(4)}, line, B(2));
                Box(dc, {t.rc.right - B(3), t.rc.top + B(4), t.rc.right - B(2), t.rc.bottom - B(4)}, Tint(90));
            }
        }
        int ix = label ? x + B(7) : x + (iw - B(21)) / 2, iy = (H - B(18)) / 2 - B(2);
        DrawIconEx(dc, ix, iy, t.icon, B(18), B(18), 0, nullptr, DI_NORMAL);
        for (HWND w : here) { // selo no canto do icone, como na barra do windows
            auto badge = g_overlay.find(w);
            if (badge == g_overlay.end()) continue;
            DrawIconEx(dc, ix + B(9), iy + B(9), badge->second, B(12), B(12), 0, nullptr, DI_NORMAL);
            break;
        }
        std::wstring name = count > 1 ? L"(" + std::to_wstring(count) + L") " + t.title : t.title;
        if (label) Text(dc, name.c_str(), {x + B(30), 0, t.rc.right - B(4), H}, DT_LEFT);
    }
    BitBlt(screen, 0, 0, c.right, c.bottom, dc, 0, 0, SRCCOPY);
    g_dibDc = nullptr; g_dibPx = nullptr;
    SelectObject(dc, oldFont);
    EndPaint(h, &ps);
}

// ---------- barra do windows ----------
static const wchar_t* KEY = L"Software\\VoidBar";
static HWINEVENTHOOK g_trayHook;

static void ShowNative(int cmd) {
    for (auto name : {L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd"})
        for (HWND h = nullptr; (h = FindWindowExW(nullptr, h, name, nullptr));) if (!Ours(h)) ShowWindow(h, cmd);
}
static void SetState(LPARAM state) {
    APPBARDATA a = {}; a.cbSize = sizeof a;
    a.hWnd = NativeTray(); a.lParam = state;
    SHAppBarMessage(ABM_SETSTATE, &a);
}
// o estado original fica no registro, para sobreviver a travamentos
static bool Saved(DWORD* state) {
    DWORD size = sizeof *state;
    return !RegGetValueW(HKEY_CURRENT_USER, KEY, L"Estado", RRF_RT_REG_DWORD, nullptr, state, &size);
}
static void HideNative() {
    DWORD state;
    if (!Saved(&state)) {
        APPBARDATA a = {}; a.cbSize = sizeof a;
        state = (DWORD)SHAppBarMessage(ABM_GETSTATE, &a);
        RegSetKeyValueW(HKEY_CURRENT_USER, KEY, L"Estado", REG_DWORD, &state, sizeof state);
    }
    SetState(ABS_AUTOHIDE); // libera o espaco que a barra ocupava
    ShowNative(SW_HIDE);
}
// a barra do windows, mesmo escondida, reserva espaco se sair do modo "ocultar automaticamente"
// (ex.: o voidbar abriu antes dela no login). conferido sempre que o espaco das barras muda.
static void KeepNativeAutohide() {
    APPBARDATA a = {}; a.cbSize = sizeof a;
    if (!(SHAppBarMessage(ABM_GETSTATE, &a) & ABS_AUTOHIDE)) SetState(ABS_AUTOHIDE);
}
static void RestoreNative() {
    DWORD state;
    if (!Saved(&state)) return;
    ShowNative(SW_SHOWNA);
    SetState(state);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, KEY, L"Estado");
}
// o windows as vezes reexibe a barra (ex.: ao abrir o iniciar)
static void CALLBACK OnTrayShow(HWINEVENTHOOK, DWORD, HWND h, LONG obj, LONG, DWORD, DWORD) {
    if (!g_on || Ours(h) || obj != OBJID_WINDOW) return;
    wchar_t c[32] = L"";
    GetClassNameW(h, c, 32);
    if (!lstrcmpW(c, L"Shell_TrayWnd") || !lstrcmpW(c, L"Shell_SecondaryTrayWnd")) { ShowWindow(h, SW_HIDE); RaiseTrayHost(); }
}
// segundo processo, parado, que devolve a barra se o principal for encerrado a forca
static void StartWatchdog() {
    wchar_t exe[MAX_PATH], line[MAX_PATH + 40];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    wsprintfW(line, L"\"%s\" --vigia %lu", exe, GetCurrentProcessId());
    STARTUPINFOW si = {}; si.cb = sizeof si;
    PROCESS_INFORMATION pi;
    if (CreateProcessW(exe, line, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    }
}

static void ShowMenu() {
    POINT p; GetCursorPos(&p);
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, ID_TOGGLE, g_on ? T(S_PAUSE) : T(S_RESUME));
    AppendMenuW(menu, MF_STRING, ID_WIDGETS, T(S_WIDGETS));
    AppendMenuW(menu, MF_STRING, ID_SETTINGS, T(S_SETTINGS));
    AppendMenuW(menu, MF_STRING, ID_TASKMGR, T(S_TASKMGR));
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_EXIT, T(S_EXIT));
    SetForegroundWindow(g_bar);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, p.x, p.y, 0, g_bar, nullptr);
    DestroyMenu(menu);
}

// ---------- appbar, bandeja e liga/desliga ----------
static APPBARDATA Abd(HWND h) {
    APPBARDATA a = {};
    a.cbSize = sizeof a; a.hWnd = h; a.uCallbackMessage = WM_APPBAR; a.uEdge = g_bottom ? ABE_BOTTOM : ABE_TOP;
    return a;
}

// ultimo espaco pedido por cada barra. pedir o mesmo de novo pode fazer o windows
// reajustar a area de trabalho sem parar, atrapalhando o arraste dos icones.
static std::map<HWND, RECT> g_reserved;

static void Position(HWND h) {
    int dpi = g_dpi, own = DpiOf(h);
    if (own != dpi) UseDpi(own); // altura da barra no dpi do monitor dela
    struct Back { int d; ~Back() { if (d != g_dpi) UseDpi(d); } } back{dpi};
    APPBARDATA a = Abd(h);
    HMONITOR mon = (HMONITOR)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!mon) mon = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi = {}; mi.cbSize = sizeof mi;
    GetMonitorInfoW(mon, &mi);
    a.rc = mi.rcMonitor;
    SHAppBarMessage(ABM_QUERYPOS, &a);
    if (g_bottom) a.rc.top = a.rc.bottom - B(36);
    else a.rc.bottom = a.rc.top + B(36);
    auto last = g_reserved.find(h);
    if (last != g_reserved.end() && EqualRect(&last->second, &a.rc)) return; // nada mudou
    g_reserved[h] = a.rc;
    SHAppBarMessage(ABM_SETPOS, &a);
    SetWindowPos(h, HWND_TOPMOST, a.rc.left, a.rc.top, a.rc.right - a.rc.left,
                 a.rc.bottom - a.rc.top, SWP_NOACTIVATE);
    SetTimer(g_bar, T_FIXMAX, 400, nullptr); // espaco reservado mudou: confere as janelas maximizadas
}

// o windows nem sempre reajusta as janelas que ja estavam maximizadas quando a area de trabalho
// muda (ex.: barra trocada de rodape para topo): o navegador ficava com as guias sob a barra.
// aqui cada janela maximizada que nao bate com a area de trabalho do seu monitor e encaixada
// de novo, mantendo a borda que o windows poe para fora da tela. so roda quando a reserva muda.
static BOOL CALLBACK FixMaximized(HWND h, LPARAM) {
    if (!IsWindowVisible(h) || !IsZoomed(h) || Ours(h)) return TRUE;
    MONITORINFO mi = {}; mi.cbSize = sizeof mi;
    if (!GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi)) return TRUE;
    RECT r, w = mi.rcWork;
    GetWindowRect(h, &r);
    int border = ((r.right - r.left) - (w.right - w.left)) / 2; // borda invisivel de cada lado
    if (border < 0 || border > S(40)) return TRUE;
    if (abs(r.top + border - w.top) <= 1 && abs(r.bottom - border - w.bottom) <= 1) return TRUE; // ja encaixada
    SetWindowPos(h, nullptr, w.left - border, w.top - border, w.right - w.left + 2 * border, w.bottom - w.top + 2 * border,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
    return TRUE;
}

static void Tray(DWORD op) {
    NOTIFYICONDATAW d = {};
    d.cbSize = sizeof d; d.hWnd = g_bar; d.uID = 1;
    d.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    d.uCallbackMessage = WM_TRAY;
    static HICON own = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON,
                                         GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    d.hIcon = g_on && own ? own : LoadIconW(nullptr, g_on ? IDI_APPLICATION : IDI_WARNING);
    lstrcpynW(d.szTip, g_on ? T(S_TIP_ON) : T(S_TIP_OFF), 128);
    Shell_NotifyIconW(op, &d);
}

// maximizar uma janela nao gera aviso, entao o modo "transparente so na area de trabalho"
// precisa conferir periodicamente. os outros modos nao precisam: o timer so roda neste.
enum { T_GLASS = 30 };
static void SyncGlassTimer() {
    if (g_on && g_glass && g_deskOnly) SetTimer(g_bar, T_GLASS, 400, nullptr);
    else KillTimer(g_bar, T_GLASS);
}

static void ArmClock() { // acorda so na virada do minuto
    SYSTEMTIME st; GetLocalTime(&st);
    SetTimer(g_bar, T_CLOCK, (60 - st.wSecond) * 1000 - st.wMilliseconds + 20, nullptr);
}

static void CALLBACK OnCloak(HWINEVENTHOOK, DWORD, HWND, LONG obj, LONG, DWORD, DWORD) {
    if (obj == OBJID_WINDOW) QueueRefresh(150);
}

static BOOL CALLBACK AddBar(HMONITOR mon, HDC, LPRECT, LPARAM) {
    MONITORINFO mi = {}; mi.cbSize = sizeof mi;
    GetMonitorInfoW(mon, &mi);
    if (mi.dwFlags & MONITORINFOF_PRIMARY) return TRUE;
    HWND h = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"VoidBar", L"",
                             WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)mon);
    g_bars.push_back(h);
    APPBARDATA a = Abd(h);
    SHAppBarMessage(ABM_NEW, &a);
    Position(h);
    ShowWindow(h, SW_SHOWNOACTIVATE);
    return TRUE;
}

// topo/rodape trocado: registra as barras de novo. so mudar a borda no abm_setpos podia deixar o
// espaco reservado na borda antiga, cortando as janelas maximizadas.
static void Reanchor() {
    for (HWND b : g_bars) { APPBARDATA a = Abd(b); SHAppBarMessage(ABM_REMOVE, &a); }
    g_reserved.clear();
    g_back.clear();
    HidePreview();
    KeepNativeAutohide();
    for (HWND b : g_bars) { APPBARDATA a = Abd(b); SHAppBarMessage(ABM_NEW, &a); Position(b); }
    Redraw();
}
// monitor ligado/desligado ou resolucao alterada: so refaz as barras. antes, tudo era
// desligado e religado (devolvendo e escondendo a barra do windows e recarregando os icones).
static void RebuildBars() {
    while (g_bars.size() > 1) {
        APPBARDATA other = Abd(g_bars.back());
        SHAppBarMessage(ABM_REMOVE, &other);
        DestroyWindow(g_bars.back());
        g_bars.pop_back();
    }
    // a barra sob o mouse pode ter sido uma das destruidas
    g_hover = g_down = 0; g_dragging = false;
    g_spotHover = -1; g_spotBar = nullptr;
    SetActive(g_bar);
    g_reserved.clear();
    g_back.clear();
    HidePreview();
    Position(g_bar);
    EnumDisplayMonitors(nullptr, nullptr, AddBar, 0);
    Refresh(); // refaz em qual monitor cada janela esta
}

static void SetOn(bool on) {
    if (on == g_on) return;
    g_on = on;
    APPBARDATA a = Abd(g_bar);
    if (on) {
        HideNative();
        DWORD pid = 0;
        GetWindowThreadProcessId(NativeTray(), &pid);
        g_trayHook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, OnTrayShow,
                                     pid, 0, WINEVENT_OUTOFCONTEXT);
        SHAppBarMessage(ABM_NEW, &a);
        g_back.clear();
        g_wallSig.clear();
        SyncGlassTimer();
        // foco, fim de mover/redimensionar e minimizar: reavalia a lista e a transparencia.
        // (a faixa inteira foreground..minimizeend incluia menus, cliques e arrastes de qualquer
        // programa: cada um disparava uma atualizacao completa da lista de janelas.)
        g_winHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, OnCloak,
                                    0, 0, WINEVENT_OUTOFCONTEXT);
        g_winHook2 = SetWinEventHook(EVENT_SYSTEM_MOVESIZEEND, EVENT_SYSTEM_MOVESIZEEND, nullptr, OnCloak,
                                     0, 0, WINEVENT_OUTOFCONTEXT);
        g_winHook3 = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr, OnCloak,
                                     0, 0, WINEVENT_OUTOFCONTEXT);
        g_reserved.clear(); // registro novo: precisa reservar o espaco outra vez
        Position(g_bar);
        EnumDisplayMonitors(nullptr, nullptr, AddBar, 0);
        RegisterShellHookWindow(g_bar);
        g_hook = SetWinEventHook(0x8017 /*cloaked*/, 0x8018 /*uncloaked*/, nullptr, OnCloak,
                                 0, 0, WINEVENT_OUTOFCONTEXT);
        LoadPins();
        StartWidgets();
        Refresh();
        ArmClock();
        ShowWindow(g_bar, SW_SHOWNOACTIVATE);
        StartTrayHost(); // por ultimo: a barra do windows ja foi escondida
    } else { // pausada: sem timers, sem ganchos, espaco da tela devolvido
        StopTrayHost();
        ShowWindow(g_bar, SW_HIDE);
        StopWidgets();
        KillTimer(g_bar, T_CLOCK); CancelRefresh(); SyncGlassTimer();
        DeregisterShellHookWindow(g_bar);
        if (g_hook) UnhookWinEvent(g_hook);
        if (g_winHook) UnhookWinEvent(g_winHook);
        if (g_winHook2) UnhookWinEvent(g_winHook2);
        if (g_winHook3) UnhookWinEvent(g_winHook3);
        g_hook = g_winHook = g_winHook2 = g_winHook3 = nullptr;
        SHAppBarMessage(ABM_REMOVE, &a);
        SetTimer(g_bar, T_FIXMAX, 400, nullptr); // espaco devolvido: as maximizadas voltam a ocupar a tela toda
        while (g_bars.size() > 1) {
            APPBARDATA other = Abd(g_bars.back());
            SHAppBarMessage(ABM_REMOVE, &other);
            DestroyWindow(g_bars.back());
            g_bars.pop_back();
        }
        SetActive(g_bar);
        g_dragging = false;
        KillTimer(g_bar, T_ANIM);
        g_lvHover.clear(); g_lvActive.clear();
        if (g_trayHook) UnhookWinEvent(g_trayHook);
        g_trayHook = nullptr;
        RestoreNative();
        FreeSurface(g_bar); g_back.clear(); // pausada: devolve a memoria do desenho e do fundo
        g_tasks.clear();
        for (auto& o : g_overlay) DestroyIcon(o.second); // sem a barra ligada nao chegam avisos de selo
        g_overlay.clear();
        g_progress.clear(); g_flash.clear();
        g_hover = g_down = 0;
        HidePreview();
        if (g_cal) DestroyWindow(g_cal);
    }
    Tray(NIM_MODIFY);
}

static void Keys(WORD a, WORD b = 0) {
    INPUT in[4] = {};
    WORD k[4] = {a, b ? b : a, b, a};
    int n = b ? 4 : 2;
    for (int i = 0; i < n; i++) {
        in[i].type = INPUT_KEYBOARD; in[i].ki.wVk = k[i];
        if (i >= n / 2) in[i].ki.dwFlags = KEYEVENTF_KEYUP;
    }
    SendInput(n, in, sizeof(INPUT));
}

// ---------- previa e calendario ----------
static void Popup(HWND h, int center, int w, int height) {
    RECT bar; GetWindowRect(g_active, &bar);
    int x = std::max((int)bar.left, std::min(center - w / 2, (int)bar.right - w));
    int corner = 2; // cantos arredondados nos popups (windows 11)
    DwmSetWindowAttribute(h, 33, &corner, sizeof corner);
    SetWindowPos(h, HWND_TOPMOST, x, g_bottom ? bar.top - height : bar.bottom, w, height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
}
enum { T_LEAVE = 40 };
static std::vector<HTHUMBNAIL> g_thumbs;
static std::vector<HWND> g_prevWins;
static INT_PTR g_previewId;
static int g_prevCols = 1, g_cellHover = -1, g_closeHover = -1; // celula sob o cursor; celula cujo x esta sob o cursor

static void HidePreview() {
    KillTimer(g_bar, T_PREVIEW); KillTimer(g_bar, T_LEAVE);
    for (HTHUMBNAIL t : g_thumbs) DwmUnregisterThumbnail(t);
    g_thumbs.clear();
    ShowWindow(g_preview, SW_HIDE);
}
// uma miniatura por janela do grupo; programa fechado mostra so o nome.
// skip: janela que acabou de ser fechada pelo x (some da previa antes de o programa sair)
static void ShowPreview(INT_PTR id, HWND skip = nullptr) {
    if (!skip) HidePreview();
    else { // refaz no lugar, sem esconder (nao pisca)
        for (HTHUMBNAIL t : g_thumbs) DwmUnregisterThumbnail(t);
        g_thumbs.clear();
    }
    for (auto& t : g_tasks) {
        if (t.id != id) continue;
        RECT bar, c; GetWindowRect(g_active, &bar); GetClientRect(g_active, &c);
        Layout(g_active, c.right, c.bottom);
        g_previewId = id; g_cellHover = g_closeHover = -1; g_previewTitle = t.title;
        g_prevWins.clear();
        for (HWND h : Here(t, g_active)) if (IsWindow(h) && h != skip) g_prevWins.push_back(h);
        int n = (int)g_prevWins.size(), cw = S(200), ch = S(150);
        g_prevCols = std::max(1, std::min(n, (int)(bar.right - bar.left) / cw));
        int w = n ? g_prevCols * cw : S(260), h = n ? (n + g_prevCols - 1) / g_prevCols * ch : S(32);
        Popup(g_preview, bar.left + (t.rc.left + t.rc.right) / 2, w, h);
        InvalidateRect(g_preview, nullptr, TRUE);
        SetTimer(g_bar, T_LEAVE, 300, nullptr);
        for (int i = 0; i < n; i++) {
            HTHUMBNAIL thumb;
            if (FAILED(DwmRegisterThumbnail(g_preview, g_prevWins[i], &thumb))) continue;
            g_thumbs.push_back(thumb);
            SIZE s = {}; DwmQueryThumbnailSourceSize(thumb, &s);
            double k = std::min((cw - S(16)) / (double)std::max(1, (int)s.cx), (ch - S(40)) / (double)std::max(1, (int)s.cy));
            int tw = (int)(s.cx * k), th = (int)(s.cy * k);
            int x = i % g_prevCols * cw + (cw - tw) / 2, y = i / g_prevCols * ch + S(32);
            DWM_THUMBNAIL_PROPERTIES p = {};
            p.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE;
            p.fVisible = TRUE;
            p.rcDestination = {x, y, x + tw, y + th};
            DwmUpdateThumbnailProperties(thumb, &p);
        }
        return;
    }
}
// area do x de uma celula da previa (tambem e onde o clique fecha a janela)
static RECT CloseBox(int k) {
    const int cw = S(200), ch = S(150), left = k % g_prevCols * cw, top = k / g_prevCols * ch;
    return {left + cw - S(30), top + S(3), left + cw - S(4), top + S(29)};
}
static void InvalidateCell(HWND h, int k) { // so a faixa do titulo da celula: as miniaturas sao do dwm
    if (k < 0) return;
    const int cw = S(200), ch = S(150), left = k % g_prevCols * cw, top = k / g_prevCols * ch;
    RECT r = {left, top, left + cw, top + ch};
    InvalidateRect(h, &r, FALSE);
}
static void PreviewHover(HWND h, int cell, int close) {
    if (cell == g_cellHover && close == g_closeHover) return;
    InvalidateCell(h, g_cellHover); InvalidateCell(h, cell);
    g_cellHover = cell; g_closeHover = close;
}
static LRESULT CALLBACK PreviewProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    const int cw = S(200), ch = S(150), n = (int)g_prevWins.size();
    int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l), i = y / ch * g_prevCols + x / cw;
    if (i >= n) i = -1;
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (m == WM_MOUSEMOVE) {
        TRACKMOUSEEVENT track = {sizeof track, TME_LEAVE, h, 0};
        TrackMouseEvent(&track);
        bool overClose = i >= 0 && x % cw > cw - S(30) && y % ch < S(30); // mesma area do clique
        PreviewHover(h, i, overClose ? i : -1);
    }
    if (m == WM_MOUSELEAVE) { PreviewHover(h, -1, -1); return 0; }
    if ((m == WM_LBUTTONUP || m == WM_MBUTTONUP) && i >= 0) {
        HWND win = g_prevWins[i];
        bool close = m == WM_MBUTTONUP || (x % cw > cw - S(30) && y % ch < S(30));
        if (close) {
            PostMessageW(win, WM_SYSCOMMAND, SC_CLOSE, 0);
            // a previa continua aberta com as outras janelas do programa; some so se era a ultima
            if (n > 1) ShowPreview(g_previewId, win); else HidePreview();
        } else {
            HidePreview();
            if (IsIconic(win)) ShowWindowAsync(win, SW_RESTORE);
            SetForegroundWindow(win);
        }
        QueueRefresh(200);
        return 0;
    }
    if (m != WM_PAINT) return DefWindowProcW(h, m, w, l);
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT c; GetClientRect(h, &c);
    Box(dc, c, g_color);
    HGDIOBJ old = SelectObject(dc, g_font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, IsLight() ? RGB(20, 22, 28) : RGB(236, 239, 244));
    if (!n) Text(dc, g_previewTitle.c_str(), {S(8), 0, c.right - S(8), c.bottom}, DT_LEFT);
    for (int k = 0; k < n; k++) {
        int left = k % g_prevCols * cw, top = k / g_prevCols * ch;
        bool active = g_prevWins[k] == GetForegroundWindow();
        if (k == g_cellHover || active)
            Box(dc, {left + S(2), top + S(2), left + cw - S(2), top + ch - S(2)}, Tint(k == g_cellHover ? 36 : 20));
        wchar_t title[200] = L"";
        GetWindowTextW(g_prevWins[k], title, 200);
        Text(dc, title, {left + S(8), top, left + cw - S(30), top + S(30)}, DT_LEFT);
        if (k == g_closeHover) { // vermelho como o fechar do windows
            Round(dc, CloseBox(k), RGB(196, 43, 28), S(4));
            SetTextColor(dc, RGB(255, 255, 255));
        }
        Text(dc, L"\u00D7", {left + cw - S(30), top, left + cw - S(4), top + S(30)}, DT_CENTER);
        SetTextColor(dc, IsLight() ? RGB(20, 22, 28) : RGB(236, 239, 244));
    }
    SelectObject(dc, old);
    EndPaint(h, &ps);
    return 0;
}
static LRESULT CALLBACK CalProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_ACTIVATE && LOWORD(w) == WA_INACTIVE) PostMessageW(h, WM_CLOSE, 0, 0);
    if (m == WM_DESTROY) g_cal = nullptr;
    return DefWindowProcW(h, m, w, l);
}
static void ToggleCalendar() {
    if (g_cal) { DestroyWindow(g_cal); return; }
    g_cal = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"VoidBarCal", L"", WS_POPUP | WS_BORDER,
                            0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    HWND month = CreateWindowExW(0, MONTHCAL_CLASSW, L"", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0,
                                 g_cal, nullptr, nullptr, nullptr);
    RECT r = {}, bar;
    SendMessageW(month, MCM_GETMINREQRECT, 0, (LPARAM)&r);
    MoveWindow(month, 0, 0, r.right, r.bottom, TRUE);
    GetWindowRect(g_active, &bar);
    Popup(g_cal, bar.right, r.right + 2, r.bottom + 2);
    SetForegroundWindow(g_cal);
}
#include "tray.h"

static INT_PTR Hit(LPARAM l) {
    POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    RECT c; GetClientRect(g_active, &c);
    if (!PtInRect(&c, p)) return 0;
    if (p.x >= c.right - B(10)) return HIT_PEEK;
    if (p.x >= c.right - B(71)) return HIT_CLOCK;
    if (p.x >= c.right - B(101)) return HIT_TRAY;
    if (int id = WidgetHit(p.x, c.right)) return id;
    if (p.x < B(44)) return HIT_START;
    Layout(g_active, c.right, c.bottom);
    for (auto& t : g_tasks)
        if (p.x >= t.rc.left && p.x < t.rc.right) return t.id;
    if (p.x >= g_moreRc.left && p.x < g_moreRc.right) return HIT_MORE;
    return 0;
}

static bool Step(int& v, bool on) {
    if (v == (on ? 100 : 0)) return false;
    v = on ? std::min(100, v + 20) : std::max(0, v - 20);
    return true;
}
static void Tick() { // o timer para assim que tudo termina de se mover
    std::vector<INT_PTR> ids = {HIT_START, HIT_PEEK, HIT_CLOCK, HIT_TRAY, HIT_MORE};
    for (auto& t : g_tasks) ids.push_back(t.id);
    for (int i = 0; i < WIDGETS; i++) ids.push_back(HIT_WIDGET + i);
    bool moving = false;
    HWND fg = GetForegroundWindow();
    INT_PTR activeId = 0;
    for (auto& t : g_tasks) if (Has(t, fg)) activeId = t.id;
    for (INT_PTR id : ids) {
        moving |= Step(g_lvHover[id], id == g_hover);
        moving |= Step(g_lvActive[id], id == activeId);
    }
    Redraw();
    if (!moving) KillTimer(g_bar, T_ANIM);
}

// redesenha so quando o estado muda, para nao gastar cpu a toa
static void SetMouse(INT_PTR hover, INT_PTR down) {
    if (hover == g_hover && down == g_down) return;
    if (down) HidePreview();
    else if (hover != g_hover) {
        KillTimer(g_bar, T_PREVIEW); // o popup aberto continua ate o mouse sair dele
        if (hover >= 100) SetTimer(g_bar, T_PREVIEW, IsWindowVisible(g_preview) ? 150 : 400, nullptr);
    }
    g_hover = hover; g_down = down;
    Animate();
}

static std::wstring KeyOf(INT_PTR id) {
    for (auto& t : g_tasks) if (t.id == id) return t.key;
    return L"";
}
static void Drag(LPARAM l) {
    if (g_down < HIT_WIDGET) return;
    if (!g_dragging && abs(GET_X_LPARAM(l) - g_startX) < GetSystemMetrics(SM_CXDRAG)) return;
    g_dragging = true;
    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
    if (g_down < 100) {
        INT_PTR over = Hit(l);
        if (over >= HIT_WIDGET && over < 100) DragWidget((int)g_down - HIT_WIDGET, (int)over - HIT_WIDGET);
        return;
    }
    std::wstring from = KeyOf(g_down), to = KeyOf(Hit(l));
    if (to.empty()) return;
    if (!lstrcmpiW(from.c_str(), to.c_str())) { g_lastTarget.clear(); return; }
    if (to == g_lastTarget) return; // evita ficar trocando de um lado para o outro
    size_t i = Rank(from), j = Rank(to);
    if (i >= g_order.size() || j >= g_order.size()) return;
    std::wstring moved = g_order[i];
    g_order.erase(g_order.begin() + i);
    g_order.insert(g_order.begin() + j, moved);
    g_lastTarget = to;
    SortTasks();
    Redraw();
}

static void Focus(HWND w) {
    if (IsIconic(w)) ShowWindowAsync(w, SW_RESTORE);
    SetForegroundWindow(w);
}
// menu do botao "mais": janelas (e fixados) que nao couberam nesta barra
static void MoreMenu() {
    RECT c; GetClientRect(g_active, &c);
    Layout(g_active, c.right, c.bottom);
    std::vector<HWND> wins;
    std::vector<INT_PTR> pins;
    HMENU menu = CreatePopupMenu();
    for (INT_PTR id : g_moreIds)
        for (auto& t : g_tasks) {
            if (t.id != id) continue;
            if (!t.hwnd) { pins.push_back(id); AppendMenuW(menu, MF_STRING, 1000 + pins.size() - 1, t.title.c_str()); }
            else for (HWND w : Here(t, g_active)) {
                wchar_t title[120] = L"";
                GetWindowTextW(w, title, 120);
                wins.push_back(w);
                AppendMenuW(menu, MF_STRING | (w == GetForegroundWindow() ? MF_CHECKED : 0), wins.size(), title);
            }
        }
    POINT p; GetCursorPos(&p);
    SetForegroundWindow(g_bar);
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | (g_bottom ? TPM_BOTTOMALIGN : 0), p.x, p.y, 0, g_bar, nullptr);
    DestroyMenu(menu);
    if (cmd >= 1000 && cmd - 1000 < (int)pins.size()) Launch(g_pins[pins[cmd - 1000] - 100].lnk);
    else if (cmd >= 1 && cmd <= (int)wins.size()) Focus(wins[cmd - 1]);
}
static void Click(INT_PTR id) {
    if (id == HIT_START) Keys(VK_LWIN);
    else if (id == HIT_MORE) MoreMenu();
    else if (id == HIT_PEEK) Keys(VK_LWIN, 'D'); // mostra a area de trabalho
    else if (id == HIT_CLOCK) ToggleCalendar();
    else if (id == HIT_TRAY) OpenTray();
    else if (id >= HIT_WIDGET && id < 100) WidgetClick(g_active, (int)id - HIT_WIDGET, g_startX);
    else for (auto& t : g_tasks) {
        if (t.id != id) continue;
        auto here = Here(t, g_active);
        HWND one = here.empty() ? t.hwnd : here[0];
        if (here.size() > 1) ShowPreview(id); // escolhe a janela no popup
        else if (!t.hwnd) Launch(g_pins[id - 100].lnk);
        else if (one == GetForegroundWindow() && !IsIconic(one)) ShowWindowAsync(one, SW_MINIMIZE);
        else Focus(one);
        break;
    }
    QueueRefresh(150);
}

// id dos apps da store e web, que tem botao proprio; vazio nos outros programas
static std::wstring QueryAppId(HWND h, const std::wstring& exe) {
    std::wstring app = WindowText(h, 5);
    if (OwnButton(app) || exe.find(L"ApplicationFrameHost.exe") != std::wstring::npos) return app; // uwp: o id so esta na janela
    app.clear();
    typedef LONG (WINAPI *GetId)(HANDLE, UINT32*, PWSTR); // terminal, bloco de notas etc.
    static GetId get = (GetId)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetApplicationUserModelId");
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t buf[256]; UINT32 n = 256;
        if (get && !get(p, &n, buf)) app = buf;
        CloseHandle(p);
    }
    return app;
}

// shellexecute pode demorar (antivirus, unidade de rede, uac): roda em thread propria para a
// barra nao ficar parada esperando o programa abrir
struct LaunchJob { std::wstring target, args; };
static DWORD WINAPI LaunchThread(LPVOID p) {
    std::unique_ptr<LaunchJob> job((LaunchJob*)p);
    bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
    SHELLEXECUTEINFOW sei = {sizeof sei};
    sei.fMask = SEE_MASK_NOASYNC; // a thread nao pode terminar antes do lancamento acabar
    sei.lpFile = job->target.c_str();
    if (!job->args.empty()) sei.lpParameters = job->args.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) MessageBeep(MB_ICONWARNING);
    if (com) CoUninitialize();
    return 0;
}
static void Launch(const std::wstring& target, const std::wstring& args) {
    LaunchJob* job = new LaunchJob{target, args};
    if (HANDLE t = CreateThread(nullptr, 0, LaunchThread, job, 0, nullptr)) CloseHandle(t);
    else delete job;
}
// comando que o navegador informa para reabrir um app web, separado em programa e argumentos
static bool RelaunchOf(HWND h, std::wstring& exe, std::wstring& args) {
    std::wstring cmd = IsHungAppWindow(h) ? L"" : WindowText(h, 2);
    if (cmd.empty()) return false;
    bool quoted = cmd[0] == L'"';
    size_t end = cmd.find(quoted ? L'"' : L' ', 1);
    exe = cmd.substr(quoted, end == std::wstring::npos ? end : end - quoted);
    args = end == std::wstring::npos ? L"" : cmd.substr(end + 1);
    args.erase(0, args.find_first_not_of(L' '));
    return !exe.empty();
}

// botao do meio: abre outra janela do programa
static void NewWindow(INT_PTR id) {
    HidePreview();
    for (auto& t : g_tasks) {
        if (t.id != id) continue;
        // explorer: abrir o atalho/exe pode so focar a janela existente; win+e sempre abre outra
        if (!lstrcmpiW(t.key.substr(t.key.find_last_of(L'\\') + 1).c_str(), L"explorer.exe")) {
            Keys(VK_LWIN, 'E');
            QueueRefresh(500);
            break;
        }
        std::wstring target, args; // o atalho fixado preserva os argumentos
        for (auto& p : g_pins) if (!lstrcmpiW(PinKey(p).c_str(), t.key.c_str())) target = p.lnk;
        if (target.empty() && !t.app.empty() && !(IsWebApp(t.app) && RelaunchOf(t.hwnd, target, args)))
            target = L"shell:AppsFolder\\" + t.app;
        if (target.empty()) target = t.key;
        AllowSetForegroundWindow(ASFW_ANY); // a janela nova pode vir para a frente
        Launch(target, args);
        QueueRefresh(500);
        break;
    }
}

// cria o atalho na pasta dos fixados. apps da store apontam para o item deles no menu iniciar;
// apps web, para o comando, o icone e o nome que o navegador informa na janela.
static std::wstring JumpId(const Task& t, const std::wstring& lnk); // jumplist.h
static bool PinTask(const Task& t) {
    std::wstring name, exe = t.key, args, icon;
    PIDLIST_ABSOLUTE item = nullptr;
    if (t.app.empty()) {
        name = exe.substr(exe.find_last_of(L'\\') + 1);
        name = name.substr(0, name.find_last_of(L'.'));
    } else if (IsWebApp(t.app) && RelaunchOf(t.hwnd, exe, args)) {
        name = WindowText(t.hwnd, 4);
        icon = WindowText(t.hwnd, 3);
        if (name.empty() || name[0] == L'@') name = t.title; // "@arquivo,-n": texto guardado numa dll
    } else {
        if (FAILED(SHParseDisplayName((L"shell:AppsFolder\\" + t.app).c_str(), nullptr, &item, 0, nullptr))) return false;
        PWSTR shown = nullptr;
        if (SUCCEEDED(SHGetNameFromIDList(item, SIGDN_NORMALDISPLAY, &shown))) { name = shown; CoTaskMemFree(shown); }
    }
    for (wchar_t& c : name) if (c < 32 || wcschr(L"\\/:*?\"<>|", c)) c = L' ';
    if (name.size() > 80) name.resize(80);
    while (!name.empty() && (name.back() == L' ' || name.back() == L'.')) name.pop_back();
    if (name.empty()) name = L"App";
    wchar_t dir[MAX_PATH]; PinDir(dir);
    std::wstring path = dir + name + L".lnk";
    for (int n = 2; GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; n++) // outro programa com o mesmo nome
        path = dir + name + L" (" + std::to_wstring(n) + L").lnk";
    bool ok = false;
    IShellLinkW* link;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&link))) {
        if (item) link->SetIDList(item);
        else {
            link->SetPath(exe.c_str());
            if (!args.empty()) link->SetArguments(args.c_str());
            size_t comma = icon.rfind(L','); // "arquivo,indice"
            if (comma != std::wstring::npos) link->SetIconLocation(icon.substr(0, comma).c_str(), _wtoi(icon.c_str() + comma + 1));
            else if (!icon.empty()) link->SetIconLocation(icon.c_str(), 0);
        }
        // o id liga o atalho as janelas do app (ver loadpins) e, nos outros programas, a lista do menu
        // com ele fechado. um id com caminho e so o padrao do windows: nao precisa ser guardado.
        std::wstring id = JumpId(t, L"");
        if (id.find(L'\\') != std::wstring::npos) id.clear();
        IPropertyStore* store;
        if (!id.empty() && SUCCEEDED(link->QueryInterface(__uuidof(IPropertyStore), (void**)&store))) {
            PROPVARIANT v; PropVariantInit(&v);
            v.vt = VT_LPWSTR; v.pwszVal = (LPWSTR)id.c_str(); // setvalue copia; nao e para liberar
            if (SUCCEEDED(store->SetValue(AppProp(5), v))) store->Commit();
            store->Release();
        }
        IPersistFile* file;
        if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, (void**)&file))) {
            ok = SUCCEEDED(file->Save(path.c_str(), TRUE));
            file->Release();
        }
        link->Release();
    }
    if (item) CoTaskMemFree(item);
    return ok;
}

#include "jumplist.h"

// botao direito num programa
static void TaskMenu(INT_PTR id) {
    Task t = {};
    for (auto& x : g_tasks) if (x.id == id) t = x;
    if (t.key.empty()) return;
    std::wstring lnk;
    for (auto& p : g_pins) if (!lstrcmpiW(PinKey(p).c_str(), t.key.c_str())) lnk = p.lnk;
    // app da store que (ainda) nao informou o id: o .exe e so a moldura, nao adianta fixar
    bool frame = t.app.empty() && t.key.find(L"ApplicationFrameHost.exe") != std::wstring::npos;
    const std::vector<JumpItem> jump = JumpItems(JumpId(t, lnk));
    HMENU menu = CreatePopupMenu();
    AppendJumpItems(menu, jump);
    AppendMenuW(menu, MF_STRING, 1, T(S_NEW_WINDOW));
    AppendMenuW(menu, lnk.empty() && frame ? MF_GRAYED : MF_STRING, 2, lnk.empty() ? T(S_PIN) : T(S_UNPIN));
    if (t.hwnd) { AppendMenuW(menu, MF_SEPARATOR, 0, nullptr); AppendMenuW(menu, MF_STRING, 3, T(S_CLOSE)); }
    if (t.group.size() > 1) ModifyMenuW(menu, 3, MF_STRING, 3, T(S_CLOSE_ALL));
    POINT p; GetCursorPos(&p);
    SetForegroundWindow(g_bar);
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, g_bar, nullptr);
    DestroyMenu(menu);
    if (cmd >= JUMP_FIRST && cmd - JUMP_FIRST < (int)jump.size()) OpenJumpItem(jump[cmd - JUMP_FIRST], t);
    if (cmd == 1) NewWindow(id);
    if (cmd == 3) for (HWND w : t.group) PostMessageW(w, WM_SYSCOMMAND, SC_CLOSE, 0);
    if (cmd != 2) return;
    if (!lnk.empty()) DeleteFileW(lnk.c_str());
    else if (!PinTask(t)) MessageBeep(MB_ICONWARNING);
    LoadPins();
    Refresh();
}

// ---------- configuracoes ----------
static DWORD Load(const wchar_t* name, DWORD def) {
    DWORD v, size = sizeof v;
    return RegGetValueW(HKEY_CURRENT_USER, KEY, name, RRF_RT_REG_DWORD, nullptr, &v, &size) ? def : v;
}
static void Save(const wchar_t* name, DWORD v) {
    RegSetKeyValueW(HKEY_CURRENT_USER, KEY, name, REG_DWORD, &v, sizeof v);
}

static int B(int v) { return MulDiv(S(v), g_size, 100); }
static void MakeFonts() { // tamanho da barra mudou: refaz as fontes de todos os dpis em uso
    for (auto& f : g_fontSet) { DeleteObject(f.second.bar); DeleteObject(f.second.icon); DeleteObject(f.second.ui); }
    g_fontSet.clear();
    UseDpi(g_dpi);
}

#include "settings.h"

// avisos do shell. flashwindowex chega como "flash" a cada vez que acende e "redraw" a cada vez que
// apaga: o botao segue o ritmo do programa, sem timer, e fica aceso se a ultima foi "flash".
// "redraw" tambem e o aviso de titulo novo (ex.: "(1) conversa"), que nao deve apagar o destaque.
static void OnShell(WPARAM code, HWND w) {
    const WPARAM REDRAW = 6, FLASH = 0x8006, ACTIVATED = 4, RUDE_ACTIVATED = 0x8004;
    auto title = [w] { wchar_t s[200] = L""; GetWindowTextW(w, s, 200); return std::wstring(s); };
    if (code == FLASH) {
        if (w != GetForegroundWindow()) { g_flash[w] = title(); Redraw(); }
        return; // a lista de janelas nao mudou
    }
    auto it = g_flash.find(w);
    if (it != g_flash.end()) {
        std::wstring now = code == REDRAW ? title() : L"";
        if (code == REDRAW && now != it->second) it->second = now;
        else if (code == REDRAW || code == ACTIVATED || code == RUDE_ACTIVATED) { g_flash.erase(it); Redraw(); }
    }
    QueueRefresh(100);
}

static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == g_shellMsg && g_on) { OnShell(w, (HWND)l); return 0; }
    if (m == g_taskbarMsg && h == g_bar) { // o explorer reiniciou
        Tray(NIM_ADD);
        if (w == OWN_BROADCAST) return 0; // aviso enviado por nos mesmos
        if (g_on) SetTimer(h, T_RESTART, 600, nullptr); // da tempo ao explorer de terminar de subir
        return 0;
    }
    switch (m) {
    case WM_PAINT: Paint(h); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT track = {sizeof track, TME_LEAVE, h, 0};
        TrackMouseEvent(&track);
        if (h != g_active) { SetMouse(0, 0); SetActive(h); }
        SetMouse(Hit(l), g_down);
        SpotHover(h, GET_X_LPARAM(l));
        Drag(l);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (h == g_active) SetMouse(0, g_down);
        if (h == g_spotBar) SpotHover(h, -1);
        return 0;
    case WM_MBUTTONUP: {
        SetActive(h);
        INT_PTR id = Hit(l);
        if (id >= 100) NewWindow(id);
        return 0;
    }
    case WM_LBUTTONDOWN:
        if (g_trayWin && (h != g_active || Hit(l) != HIT_TRAY)) DestroyWindow(g_trayWin);
        SetActive(h); g_startX = GET_X_LPARAM(l); g_lastTarget.clear(); g_lastW = -1;
        SetCapture(h); SetMouse(Hit(l), Hit(l));
        return 0;
    case WM_LBUTTONUP: { // so vale se soltar sobre o mesmo botao
        INT_PTR down = g_down, up = Hit(l);
        bool dragged = g_dragging;
        ReleaseCapture();
        SetMouse(up, 0);
        if (dragged) { SaveOrder(); SaveWidgetOrder(); }
        else if (down && down == up) Click(down);
        return 0;
    }
    case WM_CAPTURECHANGED: g_dragging = false; SetMouse(g_hover, 0); Redraw(); return 0;
    case WM_TIMER:
        // a bandeja do explorer pode voltar para a frente da nossa (ex.: ao abrir o iniciar, que
        // tambem muda o foco): reafirma aqui e a cada minuto, em vez de a cada 400 ms
        if (w == T_REFRESH) { CancelRefresh(); RaiseTrayHost(); Refresh(); }
        else if (w == T_CLOCK) { RaiseTrayHost(); if (g_glass) WallpaperChanged(); Redraw(); ArmClock(); } // apresentacao de slides: so refaz o fundo se o papel de parede mudou
        else if (w == T_REBUILD) { KillTimer(h, T_REBUILD); if (g_on) RebuildBars(); }
        else if (w == T_FIXMAX) { KillTimer(h, T_FIXMAX); EnumWindows(FixMaximized, 0); }
        else if (w == T_RESTART) { KillTimer(h, T_RESTART); if (g_on) { SetOn(false); SetOn(true); } }
        else if (w == T_GLASS) { for (HWND b : g_bars) { auto it = g_back.find(b); if (it == g_back.end() || GlassOn(b) != it->second.on) InvalidateRect(b, nullptr, FALSE); } }
        else if (w == T_PREVIEW) { KillTimer(h, T_PREVIEW); ShowPreview(g_hover); }
        else if (w == T_LEAVE) {
            POINT p; GetCursorPos(&p);
            if (WindowFromPoint(p) != g_preview && g_hover != g_previewId) HidePreview();
        }
        else if (w == T_ANIM) Tick();
        else if (w == T_SAMPLE) Sample();
        return 0;
    case WM_SETTINGCHANGE: // papel de parede alterado (este aviso chega o tempo todo por outros motivos)
        if (g_on && g_glass && w == SPI_SETDESKWALLPAPER && WallpaperChanged()) Redraw();
        if (l && !lstrcmpiW((const wchar_t*)l, L"intl")) { g_clockMinute = -1; Redraw(); } // formato regional mudou
        return 0;
    case WM_BACKDROP: BackdropDone((BackdropJob*)l); return 0;
    case WM_POLLED: if (g_on) { SyncVolume(); Redraw(); if (g_panel) InvalidateRect(g_panel, nullptr, FALSE); LyricsPolled(); } return 0;
    case WM_POWERBROADCAST: // carga mudou, ou entrou/saiu da tomada
        if (h == g_bar && (w == PBT_POWERSETTINGCHANGE || w == PBT_APMPOWERSTATUSCHANGE || w == PBT_APMRESUMEAUTOMATIC) && ReadBattery() && g_on) {
            Redraw();
            if (g_panel) InvalidateRect(g_panel, nullptr, FALSE);
        }
        return TRUE;
    case WM_TIMECHANGE: g_clockMinute = -1; if (g_on) { Redraw(); ArmClock(); } return 0;
    case WM_DPICHANGED: // escala de um monitor mudou, ou a barra foi para um monitor com outra escala
        if (g_on) SetTimer(g_bar, T_REBUILD, 300, nullptr);
        return 0;
    case WM_DISPLAYCHANGE: // monitor ligado, desligado ou alterado (chega varias vezes seguidas)
        if (h == g_bar && g_on) SetTimer(h, T_REBUILD, 500, nullptr);
        return 0;
    case WM_TBL_PROGRESS: { // lparam: 0 a 65534
        if (!g_on || !IsWindow((HWND)w)) return 0;
        Progress& p = g_progress[(HWND)w];
        int value = (int)(std::max<LPARAM>(0, std::min<LPARAM>(65534, l)) * 100 / 65534);
        int state = p.state & (TBPF_NORMAL | TBPF_ERROR | TBPF_PAUSED) ? p.state : TBPF_NORMAL; // informar valor liga o modo normal
        if (value == p.value && state == p.state) return 0; // ha programas que avisam centenas de vezes por segundo
        p.value = value; p.state = state;
        Redraw();
        return 0;
    }
    case WM_TBL_PROGSTATE: // lparam: tbpflag (0 apaga)
        if (!g_on || !IsWindow((HWND)w)) return 0;
        if (l) g_progress[(HWND)w].state = (int)l; else g_progress.erase((HWND)w);
        Redraw();
        return 0;
    case WM_TBL_OVERLAY: { // wparam: janela; lparam: icone do selo (nulo apaga)
        auto it = g_overlay.find((HWND)w);
        if (it != g_overlay.end()) { DestroyIcon(it->second); g_overlay.erase(it); }
        if (l) if (HICON copy = CopyIcon((HICON)l)) g_overlay[(HWND)w] = copy; // o icone e do programa: guarda uma copia
        Redraw();
        return 0;
    }
    case WM_APPBAR:
        if (w == ABN_POSCHANGED) { if (h == g_bar && g_on) KeepNativeAutohide(); Position(h); }
        if (w == ABN_FULLSCREENAPP) // sai da frente de jogos e videos em tela cheia
            SetWindowPos(h, l ? HWND_BOTTOM : HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        return 0;
    case WM_HOTKEY: SetOn(!g_on); return 0;
    case WM_TRAY:
        if (l == WM_LBUTTONUP) SetOn(!g_on);
        if (l == WM_RBUTTONUP) ShowMenu();
        return 0;
    case WM_RBUTTONUP: {
        SetActive(h);
        HidePreview();
        INT_PTR id = Hit(l);
        if (id >= 100) TaskMenu(id); else ShowMenu();
        return 0;
    }
    case WM_MOUSEWHEEL: { // rolar sobre o widget de volume
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        ScreenToClient(h, &p);
        RECT c; GetClientRect(h, &c);
        static int acc; // touchpads mandam muitos avisos pequenos: soma ate dar pelo menos 1%
        if (WidgetHit(p.x, c.right) != HIT_WIDGET + W_VOL) { acc = 0; return 0; }
        int delta = GET_WHEEL_DELTA_WPARAM(w);
        if ((delta > 0) != (acc > 0)) acc = 0; // mudou de sentido
        acc += delta;
        const int unit = WHEEL_DELTA / 2; // um passo da roda = 2%
        if (int percent = acc / unit) { acc -= percent * unit; Volume(percent); Redraw(); }
        return 0;
    }
    case WM_ENDSESSION: if (w && h == g_bar) SetOn(false); return 0;
    case WM_COMMAND:
        if (LOWORD(w) == ID_TOGGLE) SetOn(!g_on);
        if (LOWORD(w) == ID_EXIT) DestroyWindow(h);
        if (LOWORD(w) == ID_SETTINGS) OpenSettings(0);
        if (LOWORD(w) == ID_TASKMGR) ShellExecuteW(nullptr, nullptr, L"taskmgr.exe", nullptr, nullptr, SW_SHOWNORMAL);
        if (LOWORD(w) == ID_WIDGETS) OpenSettings(1);
        return 0;
    case WM_DESTROY: FreeSurface(h); g_back.erase(h); if (h != g_bar) return 0; SetOn(false); Tray(NIM_DELETE); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// quem usava o barrawidgets nao perde nada: configuracoes, fixados e inicio automatico
// passam para o nome novo na primeira execucao.
static void MigrateOldName() {
    HKEY old;
    if (!RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\BarraWidgets", 0, KEY_READ, &old)) {
        HKEY neu; DWORD disp = 0;
        if (!RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\VoidBar", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &neu, &disp)) {
            if (disp == REG_CREATED_NEW_KEY) RegCopyTreeW(old, nullptr, neu);
            RegCloseKey(neu);
        }
        RegCloseKey(old);
        RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\BarraWidgets");
    }
    wchar_t from[MAX_PATH], to[MAX_PATH];
    ExpandEnvironmentStringsW(L"%APPDATA%\\BarraWidgets", from, MAX_PATH);
    ExpandEnvironmentStringsW(L"%APPDATA%\\VoidBar", to, MAX_PATH);
    if (GetFileAttributesW(from) != INVALID_FILE_ATTRIBUTES && GetFileAttributesW(to) == INVALID_FILE_ATTRIBUTES)
        MoveFileW(from, to);
    if (!RegGetValueW(HKEY_CURRENT_USER, RUN, L"BarraWidgets", RRF_RT_REG_SZ, nullptr, nullptr, nullptr)) {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN, L"BarraWidgets");
        SetAutoStart(true);
    }
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR cmd, int) {
    if (!wcsncmp(cmd, L"--vigia ", 8)) {
        HANDLE parent = OpenProcess(SYNCHRONIZE, FALSE, wcstoul(cmd + 8, nullptr, 10));
        if (parent) { WaitForSingleObject(parent, INFINITE); RestoreNative(); }
        return 0;
    }
    CreateMutexW(nullptr, TRUE, L"VoidBar_unica");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    if (HANDLE oldInstance = OpenMutexW(SYNCHRONIZE, FALSE, L"BarraWidgets_unica")) { // versao antiga ainda aberta
        CloseHandle(oldInstance);
        SetLanguage((int)Load(L"Idioma", 0));
        MessageBoxW(nullptr, T(S_OLD_RUNNING),
                    L"VoidBar", MB_ICONINFORMATION);
        return 0;
    }
    MigrateOldName();
    if (AutoStart()) SetAutoStart(true); // o .exe pode ter mudado de pasta: regrava o caminho atual
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc = {sizeof icc, ICC_DATE_CLASSES};
    InitCommonControlsEx(&icc);
    StartWatchdog();
    // dpi por monitor (v2) vem do manifesto; este e so o valor de reserva
    HDC dc = GetDC(nullptr); g_sysDpi = g_dpi = GetDeviceCaps(dc, LOGPIXELSY); ReleaseDC(nullptr, dc);
    g_dpi = DpiOf(nullptr); // monitor principal
    WNDCLASSW wc = {};
    wc.lpfnWndProc = Proc; wc.hInstance = inst; wc.lpszClassName = L"VoidBar";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1)); // voidbar.ico
    RegisterClassW(&wc);
    WNDCLASSW cfg = {};
    cfg.lpfnWndProc = SettingsProc; cfg.hInstance = inst; cfg.lpszClassName = L"VoidBarConfig";
    cfg.hCursor = wc.hCursor; cfg.hIcon = wc.hIcon; cfg.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    RegisterClassW(&cfg);
    g_labels = Load(L"Rotulos", 1) != 0;
    g_color = Load(L"Cor", DEFAULT_COLOR);
    g_bottom = Load(L"Rodape", 0) != 0;
    g_perMonitor = Load(L"JanelasPorMonitor", 1) != 0;
    g_lyrOnline = Load(L"LetrasOnline", 1) != 0;
    g_anim = Load(L"Animacoes", 1) != 0;
    g_size = Load(L"Tamanho", 100);
    g_glass = Load(L"Vidro", 0) != 0;
    g_deskOnly = Load(L"VidroDesktop", 0) != 0;
    g_blur = Load(L"Desfoque", 2) % 3;
    g_opacity = Load(L"Opacidade", 1) % 3;
    SetLanguage((int)Load(L"Idioma", 0));
    MakeFonts();
    g_shellMsg = RegisterWindowMessageW(L"SHELLHOOK");
    g_taskbarMsg = RegisterWindowMessageW(L"TaskbarCreated");
    g_bar = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, wc.lpszClassName,
                            L"VoidBar", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    cfg.lpfnWndProc = PreviewProc; cfg.lpszClassName = L"VoidBarPreview";
    RegisterClassW(&cfg);
    cfg.lpfnWndProc = CalProc; cfg.lpszClassName = L"VoidBarCal";
    RegisterClassW(&cfg);
    g_preview = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"VoidBarPreview", L"",
                                WS_POPUP | WS_BORDER, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    g_bars = {g_bar};
    g_active = g_bar;
    LoadOrder();
    InitWidgets();
    Tray(NIM_ADD);
    RegisterHotKey(g_bar, 1, MOD_CONTROL | MOD_ALT, 'B');
    SetOn(true);
    if (!Load(L"BoasVindas", 0)) { Save(L"BoasVindas", 1); OpenSettings(3); }
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (g_settings && IsDialogMessageW(g_settings, &msg)) continue;
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
    return 0;
}
