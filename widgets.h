// widgets da barra. incluido por voidbar.cpp.
static void Popup(HWND h, int center, int w, int height);
static DWORD Load(const wchar_t* name, DWORD def);
static void Save(const wchar_t* name, DWORD v);
static bool Shown(int i);

struct Widget { const wchar_t* label; StringId name; const wchar_t* key; bool popup, on; int value; std::vector<int> hist; };
static Widget g_widgets[] = {
    {L"CPU", S_W_CPU, L"WidgetCPU", true, true, 0, {}},
    {L"RAM", S_W_RAM, L"WidgetRAM", true, true, 0, {}},
    {L"Vol", S_W_VOL, L"WidgetVolume", false, true, 0, {}},
    {L"", S_W_SW, L"WidgetCronometro", false, true, 0, {}},
    {L"", S_W_TIMER, L"WidgetTimer", false, true, 0, {}},
    {L"", S_W_ALARM, L"WidgetAlarme", false, true, 0, {}},
    {L"", S_W_MEDIA, L"WidgetSpotify", false, true, 0, {}},
    {L"", S_W_BAT, L"WidgetBateria", false, true, 0, {}},
    {L"", S_W_NET, L"WidgetRede", false, true, 0, {}},
};
enum { W_CPU, W_RAM, W_VOL, W_SW, W_TIMER, W_ALARM, W_SPOT, W_BAT, W_NET, WIDGETS, HIT_WIDGET = 10, T_SAMPLE = 20, ID_WIDGETS = 120, ID_CHECK = 300 };

struct Usage { std::wstring name; double cpu; SIZE_T mem; };
static HWND g_flyout;
static int g_open = -1;
static std::vector<Usage> g_top;
static std::map<DWORD, ULONGLONG> g_prevTimes;
static ULONGLONG g_prevTick, g_prevIdle, g_prevTotal;
static bool g_measured;

// ---------- medicao ----------
static ULONGLONG U64(FILETIME f) { return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; }
#include "extras.h"

template <class F> static void ForEachProcess(F fn) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W e = {}; e.dwSize = sizeof e;
    for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e)) fn(e);
    CloseHandle(snap);
}

static void ScanTop() { // so roda com o popup aberto
    std::map<std::wstring, Usage> apps; // soma processos do mesmo programa
    std::map<DWORD, ULONGLONG> times;
    SYSTEM_INFO si; GetSystemInfo(&si);
    ULONGLONG now = GetTickCount64(), wall = (now - g_prevTick) * 10000 * si.dwNumberOfProcessors;
    g_measured = !g_prevTimes.empty();
    ForEachProcess([&](const PROCESSENTRY32W& e) {
        HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID);
        if (!p) return;
        Usage& u = apps[e.szExeFile];
        u.name = e.szExeFile;
        FILETIME created, exited, kernel, user;
        if (GetProcessTimes(p, &created, &exited, &kernel, &user)) {
            ULONGLONG t = U64(kernel) + U64(user);
            times[e.th32ProcessID] = t;
            auto old = g_prevTimes.find(e.th32ProcessID);
            if (old != g_prevTimes.end() && wall && t >= old->second) u.cpu += 100.0 * (t - old->second) / wall;
        }
        PROCESS_MEMORY_COUNTERS m = {};
        if (GetProcessMemoryInfo(p, &m, sizeof m)) u.mem += m.WorkingSetSize;
        CloseHandle(p);
    });
    g_prevTimes.swap(times);
    g_prevTick = now;
    g_top.clear();
    for (auto& a : apps) g_top.push_back(a.second);
    bool byCpu = g_open == W_CPU;
    std::sort(g_top.begin(), g_top.end(), [byCpu](const Usage& a, const Usage& b) {
        return byCpu ? a.cpu > b.cpu : a.mem > b.mem;
    });
    if (g_top.size() > 5) g_top.resize(5);
}

static void Sample() {
    FILETIME idle, kernel, user;
    GetSystemTimes(&idle, &kernel, &user);
    ULONGLONG i = U64(idle), total = U64(kernel) + U64(user), d = total - g_prevTotal;
    if (g_prevTotal && d) g_widgets[W_CPU].value = (int)(100 - 100 * (i - g_prevIdle) / d);
    g_prevIdle = i; g_prevTotal = total;
    MEMORYSTATUSEX mem = {}; mem.dwLength = sizeof mem;
    GlobalMemoryStatusEx(&mem);
    g_widgets[W_RAM].value = (int)mem.dwMemoryLoad;
    for (int i : {W_CPU, W_RAM}) { // historico so para os graficos dos popups
        auto& h = g_widgets[i].hist;
        h.push_back(g_widgets[i].value);
        if (h.size() > 60) h.erase(h.begin());
    }
    ExtraTick();
    if (g_widgets[W_NET].on) ReadNet();
    // redesenha a barra so se algo que aparece nela mudou (antes era sempre, a cada segundo)
    static std::vector<long long> last;
    std::vector<long long> now = {g_ring, g_alOn};
    if (Shown(W_CPU)) now.push_back(g_widgets[W_CPU].value);
    if (Shown(W_RAM)) now.push_back(g_widgets[W_RAM].value);
    if (Shown(W_SW)) now.push_back((long long)(Stopwatch() / 1000));
    if (Shown(W_TIMER)) now.push_back((long long)(TimerLeft() / 1000));
    static std::wstring lastNet;
    std::wstring net = Shown(W_NET) ? g_netDown + g_netUp : L"";
    if (now != last || net != lastNet) { last.swap(now); lastNet.swap(net); Redraw(); }
    if (g_flyout) { ScanTop(); InvalidateRect(g_flyout, nullptr, FALSE); }
}

static void ResetWidgets() {
    KillTimer(g_bar, T_SAMPLE);
    if (g_flyout) DestroyWindow(g_flyout);
    if (g_panel) DestroyWindow(g_panel);
    if (g_lyrWnd) DestroyWindow(g_lyrWnd);
    for (auto& w : g_widgets) w.hist.clear();
    g_prevTotal = 0;
    g_netTick = 0; // a primeira leitura depois de uma pausa so serve de base
}
static void StopWidgets() { ResetWidgets(); StopPoller(); }
static void StartWidgets() {
    ResetWidgets();
    SyncPoller(); // nao reinicia a thread se ela ja estiver rodando
    // volume e spotify vem do poller, a bateria por aviso do windows; o timer de 1 s so serve aos widgets abaixo
    for (int i : {W_CPU, W_RAM, W_SW, W_TIMER, W_ALARM, W_NET})
        if (g_widgets[i].on) { Sample(); SetTimer(g_bar, T_SAMPLE, 1000, nullptr); return; }
}

// ---------- na barra ----------
static int g_wOrder[WIDGETS] = {0, 1, 2, 3, 4, 5, 6, 7, 8}, g_lastW;
static bool Shown(int i) { return g_widgets[i].on && (i != W_SPOT || g_hasSession) && (i != W_BAT || g_hasBattery); }
static int WidthOf(int i) { return B(i == W_SPOT ? 240 : i == W_NET ? 92 : i == W_SW || i == W_TIMER ? 76 : 66); }
static int WidgetsWidth() {
    int n = 0;
    for (int i = 0; i < WIDGETS; i++) if (Shown(i)) n += WidthOf(i);
    return n;
}
static RECT WidgetRect(int index, int right, int H) {
    int x = right - B(101) - WidgetsWidth();
    for (int i : g_wOrder) { if (i == index) break; if (Shown(i)) x += WidthOf(i); }
    return {x, B(3), x + WidthOf(index) - B(3), H - B(3)};
}
static int WidgetHit(int x, int right) {
    for (int i = 0; i < WIDGETS; i++) {
        RECT r = WidgetRect(i, right, 0);
        if (Shown(i) && x >= r.left && x < r.left + WidthOf(i)) return HIT_WIDGET + i;
    }
    return 0;
}
// botoes anterior / tocar / proxima do spotify: k = 0, 1, 2 (mesmas areas do clique)
static int g_spotHover = -1;
static HWND g_spotBar; // barra (monitor) em que esta o cursor sobre um desses botoes
static RECT SpotButton(int k, RECT item, int H) {
    int left = item.right - B(78) + k * B(26);
    return {left + B(1), B(5), left + B(25), H - B(5)};
}
static void DrawWidgets(HDC dc, int right, int H) {
    for (int i = 0; i < WIDGETS; i++) {
        if (!Shown(i)) continue;
        Widget& w = g_widgets[i];
        RECT r = WidgetRect(i, right, H);
        Round(dc, r, g_ring == i ? RGB(190, 60, 60) : Shade(HIT_WIDGET + i, i == W_SPOT ? Tint(14) : g_color), B(6));
        if (i == W_NET) { // duas linhas, como o relogio: download e upload
            if (g_netDown.empty()) { Text(dc, T(S_NET_NONE), r, DT_CENTER); continue; }
            Text(dc, g_netDown.c_str(), {r.left + B(6), B(2), r.right - B(4), H / 2 + B(1)}, DT_LEFT);
            COLORREF fore = SetTextColor(dc, Tint(150));
            Text(dc, g_netUp.c_str(), {r.left + B(6), H / 2 - B(1), r.right - B(4), H - B(2)}, DT_LEFT);
            SetTextColor(dc, fore);
            continue;
        }
        std::wstring text = std::wstring(w.label) + L" " + std::to_wstring(w.value) + L"%";
        const wchar_t* glyph = nullptr;
        int percent = i <= W_VOL ? w.value : -1; // -1: sem barra de progresso
        if (i == W_VOL) {
            glyph = g_muted ? L"\uE74F" : L"\uE767";
            text = std::to_wstring(w.value) + L"%";
            if (g_muted) percent = 0;
        }
        if (i == W_SW) { glyph = L"\uE916"; text = Clock(Stopwatch()); }
        if (i == W_TIMER) { glyph = L"\uE823"; text = Clock(TimerLeft()); }
        if (i == W_ALARM) { glyph = L"\uEA8F"; text = g_alOn ? AlarmText() : L"--:--"; }
        wchar_t battery[2] = {BatteryGlyph(), 0};
        if (i == W_BAT) { glyph = battery; text = std::to_wstring(w.value) + L"%"; percent = w.value; }
        RECT label = {r.left, 0, r.right, H - B(4)};
        if (i == W_SPOT) {
            EnterCriticalSection(&g_spotLock);
            long long len = g_len, pos = g_pos;
            bool playing = g_playing;
            text = g_song;
            LeaveCriticalSection(&g_spotLock);
            percent = len > 0 ? (int)(100 * pos / len) : 0;
            label = {r.left + B(8), 0, r.right - B(82), H - B(4)};
            if (g_spotHover >= 0 && g_painting == g_spotBar) // mais escuro enquanto pressionado
                Round(dc, SpotButton(g_spotHover, r, H), Tint(g_down == HIT_WIDGET + W_SPOT ? 30 : 48), B(5));
            HGDIOBJ old = SelectObject(dc, g_iconFont);
            const wchar_t* icons[] = {L"\uE892", playing ? L"\uE769" : L"\uE768", L"\uE893"};
            for (int k = 0; k < 3; k++)
                Text(dc, icons[k], {r.right - B(78) + k * B(26), 0, r.right - B(52) + k * B(26), H}, DT_CENTER);
            SelectObject(dc, old);
            r.right -= B(80);
        }
        if (glyph) {
            HGDIOBJ old = SelectObject(dc, g_iconFont);
            Text(dc, glyph, {r.left + B(3), 0, r.left + B(22), H - B(2)}, DT_CENTER);
            SelectObject(dc, old);
            label.left = r.left + B(22);
        }
        Text(dc, text.c_str(), label, i == W_SPOT ? DT_LEFT : DT_CENTER);
        if (percent < 0) continue;
        RECT track = {r.left + B(8), H - B(8), r.right - B(8), H - B(5)};
        Round(dc, track, Tint(45), B(2));
        track.right = track.left + (track.right - track.left) * percent / 100;
        if (i == W_BAT) Round(dc, track, g_batteryAc ? RGB(30, 180, 80) : percent <= 20 ? RGB(232, 90, 90) : RGB(64, 156, 255), B(2));
        else Round(dc, track, i == W_SPOT ? RGB(30, 215, 96) : percent > 85 && i < W_VOL ? RGB(232, 90, 90)
                                                                          : RGB(64, 156, 255), B(2));
    }
}
static int SpotButtonAt(int x, int right) {
    if (x < 0 || !Shown(W_SPOT)) return -1;
    RECT item = WidgetRect(W_SPOT, right, 0);
    int k = x - (item.right - B(78));
    return k >= 0 && x < item.right ? std::min(2, k / B(26)) : -1;
}
// atualiza o realce do botao sob o cursor; redesenha so os dois botoes envolvidos.
// x < 0: o cursor saiu da barra.
static void SpotHover(HWND bar, int x) {
    RECT c; GetClientRect(bar, &c);
    int k = SpotButtonAt(x, c.right);
    if (k == g_spotHover && (k < 0 || bar == g_spotBar)) return;
    auto repaint = [](HWND b, int i) {
        if (!b || i < 0) return;
        RECT c; GetClientRect(b, &c);
        RECT r = SpotButton(i, WidgetRect(W_SPOT, c.right, c.bottom), c.bottom);
        InvalidateRect(b, &r, FALSE);
    };
    repaint(g_spotBar, g_spotHover);
    g_spotHover = k; g_spotBar = bar;
    repaint(bar, k);
}
static void DragWidget(int from, int to) { // indices dos widgets
    if (to == from) { g_lastW = -1; return; }
    if (to == g_lastW) return;
    int* end = g_wOrder + WIDGETS;
    int *a = std::find(g_wOrder, end, from), *b = std::find(g_wOrder, end, to);
    if (a < b) std::rotate(a, a + 1, b + 1); else std::rotate(b, a, a + 1);
    g_lastW = to;
    Redraw();
}
static void SaveWidgetOrder() {
    ULONGLONG v = 0; // 4 bits por widget
    for (int i = 0; i < WIDGETS; i++) v |= (ULONGLONG)g_wOrder[i] << (i * 4);
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\VoidBar", L"OrdemWidgets", REG_QWORD, &v, sizeof v);
}
// aceita a ordem salva por versoes com menos widgets (dword): os que faltam vao para o fim
static void LoadWidgetOrder() {
    ULONGLONG v = 0; DWORD size = sizeof v, seen = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\VoidBar", L"OrdemWidgets", RRF_RT_REG_DWORD | RRF_RT_REG_QWORD, nullptr, &v, &size)) return;
    int n = 0;
    auto add = [&](int i) { if (i < WIDGETS && !(seen & (1u << i))) { seen |= 1u << i; g_wOrder[n++] = i; } };
    for (DWORD i = 0; i < size * 2; i++) add((int)(v >> (i * 4)) & 15);
    for (int i = 0; i < WIDGETS; i++) add(i);
}
static void ToggleFlyout(HWND bar, int index);
static void WidgetClick(HWND bar, int index, int x) {
    if (g_ring == index) { g_ring = -1; Redraw(); return; }
    RECT r, c; GetWindowRect(bar, &r); GetClientRect(bar, &c);
    RECT item = WidgetRect(index, c.right, c.bottom);
    if (index == W_SPOT) {
        int k = x - (item.right - B(78));
        if (k >= 0) SpotifyCommand(k < B(26) ? 17 : k < B(52) ? 20 : 16);
        else ToggleLyrics(r.left + (item.left + item.right) / 2); // clique no nome: letra
    } else if (index >= W_VOL) TogglePanel(index, r.left + (item.left + item.right) / 2);
    else ToggleFlyout(bar, index);
}

// ---------- popup ----------
// (o botao "liberar memoria" saiu: emptyworkingset em todos os processos so empurrava a
// memoria deles para o arquivo de paginacao e deixava o sistema mais lento logo em seguida.)
static void PaintFlyout(HWND h) {
    PAINTSTRUCT ps;
    HDC screen = BeginPaint(h, &ps);
    RECT c; GetClientRect(h, &c);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, c.right, c.bottom);
    HGDIOBJ oldBmp = SelectObject(dc, bmp), oldFont = SelectObject(dc, g_font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, IsLight() ? RGB(20, 22, 28) : RGB(236, 239, 244));
    Box(dc, c, g_color);
    Widget& w = g_widgets[g_open];
    std::wstring title = std::wstring(w.label) + L": " + std::to_wstring(w.value) + L"%" + T(S_LAST_60);
    Text(dc, title.c_str(), {S(12), 0, S(268), S(34)}, DT_LEFT);

    RECT g = {S(12), S(36), S(268), S(108)};
    Round(dc, g, Tint(18), S(8));
    std::vector<POINT> pts;
    for (size_t i = 0; i < w.hist.size(); i++)
        pts.push_back({g.right - (LONG)((w.hist.size() - 1 - i) * (g.right - g.left) / 59),
                       g.bottom - 2 - (g.bottom - g.top - 4) * w.hist[i] / 100});
    HPEN pen = CreatePen(PS_SOLID, S(2), RGB(64, 156, 255));
    HGDIOBJ oldPen = SelectObject(dc, pen);
    if (pts.size() > 1) Polyline(dc, pts.data(), (int)pts.size());
    SelectObject(dc, oldPen);
    DeleteObject(pen);

    Text(dc, T(S_TOP_APPS), {S(12), S(114), S(268), S(138)}, DT_LEFT);
    int y = S(140);
    if (g_open == W_CPU && !g_measured) Text(dc, T(S_MEASURING), {S(12), y, S(268), y + S(22)}, DT_LEFT);
    else for (auto& u : g_top) {
        wchar_t value[24];
        if (g_open == W_CPU) wsprintfW(value, L"%d%%", (int)(u.cpu + 0.5));
        else wsprintfW(value, L"%d MB", (int)(u.mem >> 20));
        Text(dc, u.name.c_str(), {S(12), y, S(190), y + S(22)}, DT_LEFT);
        Text(dc, value, {S(190), y, S(268), y + S(22)}, DT_RIGHT);
        y += S(22);
    }
    BitBlt(screen, 0, 0, c.right, c.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldBmp); SelectObject(dc, oldFont);
    DeleteObject(bmp); DeleteDC(dc);
    EndPaint(h, &ps);
}

static LRESULT CALLBACK FlyProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_ACTIVATE: if (LOWORD(w) == WA_INACTIVE) PostMessageW(h, WM_CLOSE, 0, 0); break;
    case WM_DESTROY: g_flyout = nullptr; break;
    case WM_PAINT: PaintFlyout(h); return 0;
    case WM_ERASEBKGND: return 1;
    }
    return DefWindowProcW(h, m, w, l);
}

static void ToggleFlyout(HWND bar, int index) {
    bool same = g_flyout && g_open == index;
    if (g_flyout) DestroyWindow(g_flyout);
    if (same || !g_widgets[index].popup) return;
    g_open = index;
    g_prevTimes.clear();
    ScanTop();
    g_flyout = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"VoidBarFly", L"", WS_POPUP | WS_BORDER,
                               0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    RECT r, c; GetWindowRect(bar, &r); GetClientRect(bar, &c);
    RECT item = WidgetRect(index, c.right, c.bottom);
    Popup(g_flyout, r.left + (item.left + item.right) / 2, S(282), S(260));
    SetForegroundWindow(g_flyout);
}

static void InitWidgets() {
    InitializeCriticalSection(&g_spotLock);
    for (auto& w : g_widgets) w.on = Load(w.key, 1) != 0;
    g_alMin = Load(L"AlarmeMin", 420) % 1440;
    g_alOn = Load(L"AlarmeLigado", 0) != 0;
    g_tmLeft = g_tmSet = std::max(1ul, std::min(10080ul, Load(L"TimerMin", 5))) * 60000ull; // ate uma semana
    LoadWidgetOrder();
    InitBattery();
    WNDCLASSW wc = {};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpfnWndProc = FlyProc; wc.lpszClassName = L"VoidBarFly";
    RegisterClassW(&wc);
    wc.lpfnWndProc = PanelProc; wc.lpszClassName = L"VoidBarAcao";
    RegisterClassW(&wc);
}
