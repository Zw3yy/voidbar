// bandeja propria. uma janela "shell_traywnd" invisivel recebe os icones que os programas
// registram e repassa tudo ao explorer. incluido por voidbar.cpp.
struct IconData { // formato enviado pelo shell_notifyicon (identificadores sempre em 32 bits)
    DWORD cbSize, hWnd, uID, uFlags, uCallbackMessage, hIcon; WCHAR szTip[128];
    DWORD dwState, dwStateMask; WCHAR szInfo[256]; DWORD uVersion; WCHAR szInfoTitle[64];
    DWORD dwInfoFlags; GUID guidItem; DWORD hBalloonIcon;
};
struct TrayIcon { HWND hwnd; UINT id, callback, version; GUID guid; HICON icon; std::wstring tip; bool hidden; };
static std::vector<TrayIcon> g_icons;
static int g_iconHover = -1;
static DWORD g_iconPid; // programa do ultimo icone clicado no painel
static HWINEVENTHOOK g_trayFgHook;
static const WPARAM OWN_BROADCAST = 0xBA44A;

// os icones sao registrados pela thread do host (abaixo) e lidos pela da interface
static CRITICAL_SECTION g_iconLock;
static bool g_iconLockInit;
struct IconGuard {
    IconGuard() { if (!g_iconLockInit) { InitializeCriticalSection(&g_iconLock); g_iconLockInit = true; } EnterCriticalSection(&g_iconLock); }
    ~IconGuard() { LeaveCriticalSection(&g_iconLock); }
};

static HWND NativeTray() { // a barra do explorer, nunca a nossa (de nenhuma thread deste processo)
    DWORD me = GetCurrentProcessId();
    for (HWND h = nullptr; (h = FindWindowExW(nullptr, h, L"Shell_TrayWnd", nullptr));) {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid != me) return h;
    }
    return nullptr;
}
static HWND Handle(DWORD v) { return (HWND)(LONG_PTR)(LONG)v; }

static void Store(DWORD op, const IconData& d) {
    IconGuard lock;
    HWND owner = Handle(d.hWnd);
    size_t i = 0;
    for (; i < g_icons.size(); i++) {
        TrayIcon& t = g_icons[i];
        if ((d.uFlags & NIF_GUID) ? IsEqualGUID(t.guid, d.guidItem) : t.hwnd == owner && t.id == d.uID) break;
    }
    bool found = i < g_icons.size();
    if (op == NIM_DELETE) {
        if (found) { DestroyIcon(g_icons[i].icon); g_icons.erase(g_icons.begin() + i); }
    } else if (op == NIM_SETVERSION) {
        if (found) g_icons[i].version = d.uVersion;
    } else if (op == NIM_ADD || op == NIM_MODIFY) {
        if (!found) {
            if (op == NIM_MODIFY && !(d.uFlags & NIF_MESSAGE)) return;
            g_icons.push_back({owner, d.uID, 0, 0, {}, nullptr, L"", false});
        }
        TrayIcon& t = g_icons[i];
        t.hwnd = owner; t.id = d.uID;
        if (d.uFlags & NIF_GUID) t.guid = d.guidItem;
        if (d.uFlags & NIF_MESSAGE) t.callback = d.uCallbackMessage;
        if (d.uFlags & NIF_ICON) { // copia propria: o programa pode destruir o original
            DestroyIcon(t.icon);
            t.icon = CopyIcon((HICON)Handle(d.hIcon));
        }
        if (d.uFlags & NIF_TIP) t.tip.assign(d.szTip, wcsnlen(d.szTip, 128));
        if ((d.uFlags & NIF_STATE) && (d.dwStateMask & NIS_HIDDEN)) t.hidden = (d.dwState & NIS_HIDDEN) != 0;
    }
    if (g_trayWin) PostMessageW(g_trayWin, WM_APP, 0, 0); // pede o redesenho a thread da interface
}

// mensagens de appbar (shappbarmessage) chegam aqui porque a nossa shell_traywnd fica no topo.
// abm_querypos, abm_setpos e abm_gettaskbarpos levam os dados numa memoria compartilhada criada
// para o processo de destino (nos): repassada como veio, o explorer nao consegue abrir e a reserva
// de espaco falhava (janelas cortadas pela barra, ate pelas nossas proprias). aqui a memoria e
// recriada para o explorer, a mensagem e repassada e a resposta dele e copiada de volta.
#pragma pack(push, 8)
struct AbData32 { DWORD cbSize, hWnd, uCallbackMessage, uEdge; RECT rc; INT64 lParam; }; // mesmo formato em 32 e 64 bits
struct AbMessage { AbData32 abd; DWORD dwMessage, pad1; INT64 hSharedMemory; DWORD dwSourceProcessId, pad2; };
#pragma pack(pop)
static_assert(sizeof(AbData32) == 40 && sizeof(AbMessage) == 64, "formato do shappbarmessage");
typedef HANDLE (WINAPI *AllocSharedFn)(const void*, DWORD, DWORD);
typedef void* (WINAPI *LockSharedFn)(HANDLE, DWORD);
typedef BOOL (WINAPI *UnlockSharedFn)(void*);
typedef BOOL (WINAPI *FreeSharedFn)(HANDLE, DWORD);
static bool ForwardAppBar(const AbMessage& in, WPARAM w, LRESULT& result) {
    static HMODULE m = LoadLibraryW(L"shlwapi.dll");
    static AllocSharedFn alloc = (AllocSharedFn)(void*)GetProcAddress(m, (LPCSTR)7);   // shallocshared
    static LockSharedFn lock = (LockSharedFn)(void*)GetProcAddress(m, (LPCSTR)8);      // shlockshared
    static UnlockSharedFn unlock = (UnlockSharedFn)(void*)GetProcAddress(m, (LPCSTR)9); // shunlockshared
    static FreeSharedFn release = (FreeSharedFn)(void*)GetProcAddress(m, (LPCSTR)10);  // shfreeshared
    HWND native = NativeTray();
    DWORD explorer = 0;
    if (!alloc || !lock || !unlock || !release || !native || !GetWindowThreadProcessId(native, &explorer)) return false;
    void* old = lock((HANDLE)(INT_PTR)in.hSharedMemory, in.dwSourceProcessId);
    if (!old) return false;
    HANDLE shared = alloc(nullptr, sizeof(AbData32), explorer);
    void* data = shared ? lock(shared, explorer) : nullptr;
    if (!data) { if (shared) release(shared, explorer); unlock(old); return false; }
    memcpy(data, old, sizeof(AbData32));
    unlock(data);
    AbMessage out = in;
    out.hSharedMemory = (INT64)(INT_PTR)shared;
    out.dwSourceProcessId = explorer;
    COPYDATASTRUCT cd = {0, sizeof out, &out};
    DWORD_PTR r = 0;
    SendMessageTimeoutW(native, WM_COPYDATA, w, (LPARAM)&cd, SMTO_ABORTIFHUNG, 3000, &r);
    if ((data = lock(shared, explorer))) { memcpy(old, data, sizeof(AbData32)); unlock(data); } // retangulo ajustado pelo explorer
    unlock(old);
    release(shared, explorer);
    result = (LRESULT)r;
    return true;
}

static LRESULT CALLBACK HostProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_COPYDATA) {
        COPYDATASTRUCT* c = (COPYDATASTRUCT*)l;
        if (c && c->dwData == 0 && c->cbData == sizeof(AbMessage)) {
            const AbMessage* msg = (const AbMessage*)c->lpData;
            LRESULT result = 0;
            if ((msg->dwMessage == ABM_QUERYPOS || msg->dwMessage == ABM_SETPOS || msg->dwMessage == ABM_GETTASKBARPOS) &&
                ForwardAppBar(*msg, w, result)) return result;
        }
        if (c && c->dwData == 1 && c->cbData >= 8 + offsetof(IconData, szTip)) {
            const DWORD* head = (const DWORD*)c->lpData; // assinatura, operacao, dados
            IconData d = {};
            memcpy(&d, head + 2, std::min((size_t)c->cbData - 8, sizeof d));
            Store(head[1], d);
        }
    }
    if (m == WM_COPYDATA || m == WM_ACTIVATEAPP || m == WM_COMMAND || (m >= WM_USER && m < 0xC000)) {
        DWORD_PTR result = 0; // o explorer continua recebendo tudo (inclusive reserva de espaco)
        // esta thread so atende a bandeja, entao esperar o explorer nao congela a barra. mesmo
        // assim o limite e curto: quem registrou o icone fica esperando por nos.
        if (HWND native = NativeTray()) SendMessageTimeoutW(native, m, w, l, SMTO_ABORTIFHUNG, 500, &result);
        return (LRESULT)result;
    }
    return DefWindowProcW(h, m, w, l);
}

static void RaiseTrayHost() { // os programas falam com a "shell_traywnd" mais ao topo
    if (g_host && FindWindowW(L"Shell_TrayWnd", nullptr) != g_host)
        SetWindowPos(g_host, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
}

// ---------- painel ----------
static std::vector<int> Visible() {
    IconGuard lock;
    for (size_t i = g_icons.size(); i--;)
        if (!IsWindow(g_icons[i].hwnd)) { DestroyIcon(g_icons[i].icon); g_icons.erase(g_icons.begin() + i); }
    std::vector<int> list;
    for (size_t i = 0; i < g_icons.size(); i++)
        if (!g_icons[i].hidden && g_icons[i].icon) list.push_back((int)i);
    return list;
}
static void Notify(const TrayIcon& t, UINT msg) {
    if (!t.callback) return;
    POINT p; GetCursorPos(&p);
    bool v4 = t.version > 3;
    PostMessageW(t.hwnd, t.callback, v4 ? MAKEWPARAM(p.x, p.y) : t.id, v4 ? MAKELPARAM(msg, t.id) : msg);
}

static LRESULT CALLBACK TrayPanelProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    const int cell = B(32), cols = 6;
    if (m == WM_APP) { InvalidateRect(h, nullptr, FALSE); return 0; }
    // a thread do host pode alterar a lista enquanto desenhamos ou tratamos o clique
    std::unique_ptr<IconGuard> lock;
    if (m == WM_PAINT || (m >= WM_MOUSEFIRST && m <= WM_MOUSELAST)) lock.reset(new IconGuard);
    std::vector<int> list = Visible();
    int x = GET_X_LPARAM(l) / cell, y = GET_Y_LPARAM(l) / cell;
    int at = x < cols && y * cols + x < (int)list.size() ? y * cols + x : -1;
    // clicar num icone deixa o programa dele em primeiro plano (menu ou janela): o painel fica
    // aberto. fecha quando outra janela vai para o primeiro plano, como a area de trabalho.
    if (m == WM_ACTIVATE && LOWORD(w) == WA_INACTIVE) PostMessageW(h, WM_APP + 1, 0, 0);
    if (m == WM_APP + 1) {
        HWND fg = GetForegroundWindow();
        DWORD pid = 0; GetWindowThreadProcessId(fg, &pid);
        wchar_t cls[16] = L""; GetClassNameW(fg, cls, 16);
        bool desktop = !lstrcmpW(cls, L"Progman") || !lstrcmpW(cls, L"WorkerW");
        if (fg != h && (!g_iconPid || pid != g_iconPid || desktop)) DestroyWindow(h);
        return 0;
    }
    if (m == WM_DESTROY) {
        g_trayWin = nullptr; g_iconPid = 0;
        if (g_trayFgHook) { UnhookWinEvent(g_trayFgHook); g_trayFgHook = nullptr; }
    }
    if (m == WM_MOUSEMOVE && at != g_iconHover) { g_iconHover = at; InvalidateRect(h, nullptr, FALSE); }
    if (m >= WM_LBUTTONDOWN && m <= WM_MBUTTONDBLCLK && at >= 0) {
        TrayIcon t = g_icons[list[at]];
        DWORD pid = 0; GetWindowThreadProcessId(t.hwnd, &pid);
        AllowSetForegroundWindow(pid); // deixa o programa abrir o menu ou a janela
        g_iconPid = pid;
        Notify(t, m);
        if (t.version >= 3 && m == WM_LBUTTONUP) Notify(t, NIN_SELECT);
        if (t.version >= 3 && m == WM_RBUTTONUP) Notify(t, WM_CONTEXTMENU);
        return 0;
    }
    if (m != WM_PAINT) return DefWindowProcW(h, m, w, l);
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT c; GetClientRect(h, &c);
    Box(dc, c, g_color);
    for (int i = 0; i < (int)list.size(); i++) {
        RECT r = {i % cols * cell, i / cols * cell, (i % cols + 1) * cell, (i / cols + 1) * cell};
        if (i == g_iconHover) Box(dc, r, Tint(34));
        DrawIconEx(dc, r.left + B(7), r.top + B(7), g_icons[list[i]].icon, B(18), B(18), 0, nullptr, DI_NORMAL);
    }
    HGDIOBJ old = SelectObject(dc, g_barFont);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, IsLight() ? RGB(20, 22, 28) : RGB(236, 239, 244));
    const wchar_t* tip = g_iconHover >= 0 && g_iconHover < (int)list.size() ? g_icons[list[g_iconHover]].tip.c_str()
                         : list.empty() ? T(S_NO_ICONS) : L"";
    Text(dc, tip, {B(6), c.bottom - B(24), c.right - B(6), c.bottom}, DT_LEFT);
    SelectObject(dc, old);
    EndPaint(h, &ps);
    return 0;
}

// com o painel aberto e ja inativo, a troca de primeiro plano e o unico sinal de clique fora dele
static void CALLBACK OnTrayForeground(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    if (g_trayWin) PostMessageW(g_trayWin, WM_APP + 1, 0, 0);
}
static void OpenTray() { // o botao so cria ou destroi o painel
    if (g_trayWin) { DestroyWindow(g_trayWin); return; }
    g_iconHover = -1;
    int rows = std::max(1, ((int)Visible().size() + 5) / 6);
    g_trayWin = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"VoidBarBandeja", L"", WS_POPUP | WS_BORDER,
                                0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    RECT bar; GetWindowRect(g_active, &bar);
    Popup(g_trayWin, bar.right - B(86), 6 * B(32) + 2, rows * B(32) + B(24) + 2);
    SetForegroundWindow(g_trayWin);
    // so existe enquanto o painel esta aberto
    g_trayFgHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, OnTrayForeground,
                                   0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
}

// a janela "shell_traywnd" falsa vive numa thread so dela. antes ficava na thread da interface:
// qualquer pausa da barra (calcular fundo, consultar audio...) deixava parados todos os programas
// que registram icones, e o proprio explorer, que esperavam a resposta.
static HANDLE g_hostThread, g_hostReady;
enum { WM_HOSTQUIT = WM_APP + 9 };

static DWORD WINAPI HostThread(LPVOID) {
    HINSTANCE inst = GetModuleHandleW(nullptr);
    HWND host = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"Shell_TrayWnd", L"", WS_POPUP,
                                0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    if (host) ChangeWindowMessageFilterEx(host, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
    // o itaskbarlist dos programas (selos, progresso) procura a shell_traywnd do topo e manda as
    // mensagens para a janela nesta propriedade: a barra principal
    if (host) SetProp(host, L"TaskbandHWND", g_bar);
    g_host = host;
    SetEvent(g_hostReady);
    MSG msg;
    while (host && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_HOSTQUIT && msg.hwnd == nullptr) break;
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
    if (host) { RemoveProp(host, L"TaskbandHWND"); DestroyWindow(host); }
    return 0;
}

static void StartTrayHost() {
    static bool registered;
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!registered) {
        WNDCLASSW wc = {};
        wc.hInstance = inst; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpfnWndProc = HostProc; wc.lpszClassName = L"Shell_TrayWnd";
        RegisterClassW(&wc);
        wc.style = CS_DBLCLKS; wc.lpfnWndProc = TrayPanelProc; wc.lpszClassName = L"VoidBarBandeja";
        RegisterClassW(&wc);
        registered = true;
    }
    if (g_hostThread) return;
    if (!g_iconLockInit) { InitializeCriticalSection(&g_iconLock); g_iconLockInit = true; }
    g_hostReady = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    DWORD tid = 0;
    g_hostThread = CreateThread(nullptr, 0, HostThread, nullptr, 0, &tid);
    if (!g_hostThread) { CloseHandle(g_hostReady); g_hostReady = nullptr; return; }
    WaitForSingleObject(g_hostReady, 3000);
    CloseHandle(g_hostReady); g_hostReady = nullptr;
    RaiseTrayHost();
    // mesmo aviso de "explorer reiniciou": os programas registram os icones de novo
    SendNotifyMessageW(HWND_BROADCAST, g_taskbarMsg, OWN_BROADCAST, 0);
}
static void StopTrayHost() {
    if (g_trayWin) DestroyWindow(g_trayWin);
    if (g_hostThread) {
        DWORD tid = GetThreadId(g_hostThread);
        PostThreadMessageW(tid, WM_HOSTQUIT, 0, 0);
        if (WaitForSingleObject(g_hostThread, 3000) == WAIT_TIMEOUT) TerminateThread(g_hostThread, 0);
        CloseHandle(g_hostThread);
        g_hostThread = nullptr;
    }
    g_host = nullptr;
    IconGuard lock; // icones antigos nao valem para a proxima sessao: os programas registram de novo
    for (auto& t : g_icons) DestroyIcon(t.icon);
    g_icons.clear();
}
