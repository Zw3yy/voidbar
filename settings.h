// janela unica de configuracoes, desenhada com o tema da barra. incluido por voidbar.cpp.
static const wchar_t* RUN = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static int g_tab;
static int g_setDpi = 96; // dpi do monitor desta janela; g_dpi segue a barra sob o mouse
struct Item { RECT r; const wchar_t* text; int act; bool on, toggle; };

static bool AutoStart() { return !RegGetValueW(HKEY_CURRENT_USER, RUN, L"VoidBar", RRF_RT_REG_SZ, nullptr, nullptr, nullptr); }
static void SetAutoStart(bool on) {
    if (!on) { RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN, L"VoidBar"); return; }
    wchar_t exe[MAX_PATH + 2] = L"\"";
    GetModuleFileNameW(nullptr, exe + 1, MAX_PATH);
    lstrcatW(exe, L"\"");
    RegSetKeyValueW(HKEY_CURRENT_USER, RUN, L"VoidBar", REG_SZ, exe, (lstrlenW(exe) + 1) * sizeof(wchar_t));
}

// a mesma lista serve para desenhar e para saber onde foi o clique
static std::vector<Item> Items() {
    std::vector<Item> v;
    int y = 54;
    auto add = [&](int x, int w, const wchar_t* text, int act, bool on, bool toggle) {
        v.push_back({{S(x), S(y), S(x + w), S(y + 28)}, text, act, on, toggle});
    };
    auto sw = [&](const wchar_t* text, int act, bool on) { add(16, 368, text, act, on, true); y += 34; };
    auto choice = [&](const wchar_t* label, std::initializer_list<const wchar_t*> names, int first, int sel) {
        add(16, 100, label, 0, false, false);
        int i = 0, w = 264 / (int)names.size();
        for (auto n : names) { add(120 + i * w, w - 4, n, first + i, i == sel, false); i++; }
        y += 34;
    };
    const wchar_t* tabs[] = {T(S_TAB_LOOK), T(S_WIDGETS), T(S_TAB_GENERAL), T(S_TAB_HELP)};
    for (int i = 0; i < 4; i++) v.push_back({{S(8 + i * 97), S(8), S(101 + i * 97), S(40)}, tabs[i], 1 + i, g_tab == i, false});
    if (g_tab == 0) {
        sw(T(S_LABELS), 10, g_labels);
        sw(T(S_ANIM), 11, g_anim);
        sw(T(S_GLASS), 12, g_glass);
        sw(T(S_GLASS_DESK), 13, g_deskOnly);
        choice(T(S_POSITION), {T(S_TOP), T(S_BOTTOM)}, 20, g_bottom);
        choice(T(S_SIZE), {T(S_SMALL), T(S_MEDIUM), T(S_LARGE)}, 30, g_size < 100 ? 0 : g_size > 100 ? 2 : 1);
        choice(T(S_BLUR), {T(S_NONE), T(S_SOFT), T(S_STRONG)}, 40, g_blur);
        choice(T(S_OPACITY), {T(S_LOW), T(S_MID), T(S_HIGH)}, 50, g_opacity);
        choice(T(S_COLOR), {T(S_PICK), T(S_DEFAULT)}, 60, -1);
    } else if (g_tab == 1) {
        for (int i = 0; i < WIDGETS; i++) sw(T(g_widgets[i].name), 100 + i, g_widgets[i].on);
    } else if (g_tab == 2) {
        sw(T(S_AUTOSTART), 14, AutoStart());
        sw(T(S_PER_MONITOR), 15, g_perMonitor);
        sw(T(S_LYR_ONLINE), 16, g_lyrOnline);
        // idioma: uma linha para o rotulo e outra para as opcoes (os nomes nao cabem ao lado)
        add(16, 368, T(S_LANGUAGE), 0, false, false); y += 34;
        for (int i = 0, n = LANG_COUNT + 1, w = 368 / n; i < n; i++)
            add(16 + i * w, w - 4, i ? g_langNames[i - 1] : T(S_LANG_AUTO), 70 + i, g_langChoice == i, false);
        y += 34;
    } else {
        for (int s = S_HELP_0; s <= S_HELP_7; s++) { add(16, 368, T((StringId)s), 0, false, false); y += 32; }
        add(284, 100, T(S_GOT_IT), IDCANCEL + 500, true, false);
    }
    return v;
}

static void Apply(HWND h, int a) {
    if (a >= 1 && a <= 4) { g_tab = a - 1; return; }
    if (a == 10) g_labels = !g_labels;
    else if (a == 11) { g_anim = !g_anim; if (!g_anim) KillTimer(g_bar, T_ANIM); }
    else if (a == 12) { g_glass = !g_glass; SyncGlassTimer(); }
    else if (a == 13) { g_deskOnly = !g_deskOnly; SyncGlassTimer(); }
    else if (a == 14) SetAutoStart(!AutoStart());
    else if (a == 15) { // janelas por monitor: refaz a lista para recalcular o monitor de cada janela
        g_perMonitor = !g_perMonitor;
        Save(L"JanelasPorMonitor", g_perMonitor);
        if (g_on) { HidePreview(); Refresh(); }
    }
    else if (a == 16) {
        g_lyrOnline = !g_lyrOnline;
        Save(L"LetrasOnline", g_lyrOnline);
        if (g_lyrWnd) InvalidateRect(g_lyrWnd, nullptr, FALSE);
    }
    else if (a == 20 || a == 21) g_bottom = a == 21;
    else if (a >= 30 && a <= 32) { g_size = a == 30 ? 85 : a == 31 ? 100 : 135; MakeFonts(); }
    else if (a >= 40 && a <= 42) g_blur = a - 40;
    else if (a >= 50 && a <= 52) g_opacity = a - 50;
    else if (a == 60) {
        static COLORREF custom[16];
        CHOOSECOLORW cc = {};
        cc.lStructSize = sizeof cc; cc.hwndOwner = h; cc.rgbResult = g_color;
        cc.lpCustColors = custom; cc.Flags = CC_RGBINIT | CC_FULLOPEN;
        if (ChooseColorW(&cc)) g_color = cc.rgbResult;
    } else if (a == 61) g_color = DEFAULT_COLOR;
    else if (a >= 70 && a <= 70 + LANG_COUNT) { // idioma: textos novos em tudo que esta aberto
        SetLanguage(a - 70);
        Save(L"Idioma", g_langChoice);
        SetWindowTextW(h, T(S_SETTINGS_TITLE));
        Tray(NIM_MODIFY);
    }
    else if (a >= 100 && a < 100 + WIDGETS) {
        Widget& w = g_widgets[a - 100];
        w.on = !w.on;
        Save(w.key, w.on);
        if (g_on) StartWidgets();
    }
    Save(L"Rotulos", g_labels); Save(L"Cor", g_color); Save(L"Rodape", g_bottom);
    Save(L"Animacoes", g_anim); Save(L"Tamanho", g_size);
    Save(L"Vidro", g_glass); Save(L"VidroDesktop", g_deskOnly); Save(L"Desfoque", g_blur); Save(L"Opacidade", g_opacity);
    if (g_on && (a == 20 || a == 21)) Reanchor();
    if (g_on && a >= 30 && a <= 32) for (HWND b : g_bars) Position(b);
    Animate();
}

static void TitleTheme(HWND h) {
    BOOL dark = !IsLight();
    DwmSetWindowAttribute(h, 20, &dark, sizeof dark);
}

static LRESULT CALLBACK SettingsProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_DESTROY) g_settings = nullptr;
    if (m == WM_COMMAND && LOWORD(w) == IDCANCEL) { DestroyWindow(h); return 0; } // esc
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_DPICHANGED) { // arrastada para um monitor com outra escala
        g_setDpi = HIWORD(w);
        const RECT* r = (const RECT*)l;
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    if (m == WM_LBUTTONUP) {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        std::vector<Item> items;
        { DpiScope dpi(g_setDpi); items = Items(); } // apply fica fora: ele mexe nas barras, no dpi delas
        for (auto& i : items)
            if (i.act && PtInRect(&i.r, p)) {
                if (i.act == IDCANCEL + 500) { DestroyWindow(h); return 0; }
                Apply(h, i.act);
                TitleTheme(h);
                InvalidateRect(h, nullptr, FALSE);
                break;
            }
        return 0;
    }
    if (m != WM_PAINT) return DefWindowProcW(h, m, w, l);
    DpiScope dpi(g_setDpi);
    PAINTSTRUCT ps;
    HDC screen = BeginPaint(h, &ps);
    RECT c; GetClientRect(h, &c);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, c.right, c.bottom);
    HGDIOBJ oldBmp = SelectObject(dc, bmp), oldFont = SelectObject(dc, g_font);
    SetBkMode(dc, TRANSPARENT);
    const COLORREF fore = IsLight() ? RGB(20, 22, 28) : RGB(236, 239, 244), blue = RGB(40, 120, 220);
    Box(dc, c, g_color);
    for (auto& i : Items()) {
        RECT r = i.r;
        SetTextColor(dc, fore);
        if (i.toggle) {
            Text(dc, i.text, r, DT_LEFT);
            RECT t = {r.right - S(40), r.top + S(4), r.right, r.bottom - S(4)};
            Round(dc, t, i.on ? blue : Tint(60), S(10));
            int x = i.on ? t.right - S(18) : t.left + S(2);
            Round(dc, {x, t.top + S(2), x + S(16), t.bottom - S(2)}, RGB(255, 255, 255), S(8));
        } else if (i.act) {
            Round(dc, r, i.on ? blue : Tint(30), S(6));
            if (i.on) SetTextColor(dc, RGB(255, 255, 255));
            Text(dc, i.text, r, DT_CENTER);
        } else Text(dc, i.text, r, DT_LEFT);
    }
    BitBlt(screen, 0, 0, c.right, c.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldBmp); SelectObject(dc, oldFont);
    DeleteObject(bmp); DeleteDC(dc);
    EndPaint(h, &ps);
    return 0;
}

static void OpenSettings(int tab) {
    g_tab = tab;
    if (g_settings) { InvalidateRect(g_settings, nullptr, FALSE); SetForegroundWindow(g_settings); return; }
    g_setDpi = DpiOf(nullptr); // abre no centro do monitor principal
    DpiScope dpi(g_setDpi);
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    RECT r = {0, 0, S(400), S(370)};
    AdjustWindowRect(&r, style, FALSE);
    int w = r.right - r.left, h = r.bottom - r.top;
    g_settings = CreateWindowExW(0, L"VoidBarConfig", T(S_SETTINGS_TITLE), style,
        (GetSystemMetrics(SM_CXSCREEN) - w) / 2, (GetSystemMetrics(SM_CYSCREEN) - h) / 2, w, h,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    TitleTheme(g_settings);
    ShowWindow(g_settings, SW_SHOW);
    SetForegroundWindow(g_settings);
}
