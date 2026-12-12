// transparencia e desfoque: a barra desenha o trecho do papel de parede que esta atras dela.
#include <gdiplus.h>

static bool g_glass, g_deskOnly, g_glassNow;
static int g_blur = 2, g_opacity = 1;
enum { WM_BACKDROP = WM_APP + 3 };
// gen: versao do papel de parede com que o fundo foi feito; pending: ja ha um calculo em andamento
struct Backdrop { std::vector<DWORD> px; RECT rc; COLORREF color; int blur, opacity; bool on, pending; int w, h; unsigned gen; };
static std::map<HWND, Backdrop> g_back;
static unsigned g_wallGen = 1;
static std::wstring g_wallSig;

static bool GlassOn(HWND h) {
    if (!g_glass) return false;
    if (g_deskOnly) // opaca so com janela maximizada neste monitor
        for (auto& t : g_tasks) for (HWND w : t.group)
            if (!IsIconic(w) && IsZoomed(w) &&
                MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST) == MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST))
                return false;
    return true;
}

// desenha em g o papel de parede do monitor mon (coordenadas de tela)
static void Wallpaper(Gdiplus::Graphics& g, RECT mon) {
    IDesktopWallpaper* desk = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(DesktopWallpaper), nullptr, CLSCTX_ALL, __uuidof(IDesktopWallpaper), (void**)&desk))) return;
    g.SetInterpolationMode(Gdiplus::InterpolationModeBilinear); // o resultado e desfocado de qualquer jeito
    COLORREF solid = 0;
    desk->GetBackgroundColor(&solid);
    g.Clear(Gdiplus::Color(255, GetRValue(solid), GetGValue(solid), GetBValue(solid)));
    DESKTOP_WALLPAPER_POSITION mode = DWPOS_FILL;
    desk->GetPosition(&mode);
    UINT count = 0;
    desk->GetMonitorDevicePathCount(&count);
    for (UINT i = 0; i < count; i++) {
        LPWSTR id = nullptr, file = nullptr;
        RECT r;
        if (FAILED(desk->GetMonitorDevicePathAt(i, &id))) continue;
        if (SUCCEEDED(desk->GetMonitorRECT(id, &r)) && EqualRect(&r, &mon) && SUCCEEDED(desk->GetWallpaper(id, &file))) {
            Gdiplus::Image img(file, FALSE); // sem gerenciamento de cor embutido: bem mais rapido
            int iw = img.GetWidth(), ih = img.GetHeight();
            if (mode == DWPOS_SPAN)
                r = {GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                     GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN),
                     GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
            int mw = r.right - r.left, mh = r.bottom - r.top;
            if (iw && ih) {
                double kx = (double)mw / iw, ky = (double)mh / ih;
                double k = mode == DWPOS_FIT ? std::min(kx, ky) : std::max(kx, ky);
                int w = (int)(iw * k + .5), h = (int)(ih * k + .5);
                if (mode == DWPOS_CENTER || mode == DWPOS_TILE) { w = iw; h = ih; }
                if (mode == DWPOS_STRETCH) { w = mw; h = mh; }
                int x = r.left + (mw - w) / 2, y = r.top + (mh - h) / (mode == DWPOS_FILL ? 3 : 2);
                if (mode == DWPOS_TILE) {
                    for (y = r.top; y < r.bottom; y += h)
                        for (x = r.left; x < r.right; x += w)
                            g.DrawImage(&img, Gdiplus::Rect(x, y, w, h), 0, 0, iw, ih, Gdiplus::UnitPixel);
                } else g.DrawImage(&img, Gdiplus::Rect(x, y, w, h), 0, 0, iw, ih, Gdiplus::UnitPixel);
            }
            CoTaskMemFree(file);
        }
        CoTaskMemFree(id);
    }
    desk->Release();
}

// media movel ao longo de linhas (ou colunas); tres passadas dao um desfoque suave
static void BlurPass(std::vector<DWORD>& px, int lines, int len, int lineStep, int step, int r) {
    std::vector<DWORD> src(len);
    for (int l = 0; l < lines; l++) {
        DWORD* p = px.data() + (size_t)l * lineStep;
        for (int i = 0; i < len; i++) src[i] = p[(size_t)i * step];
        int sum[3] = {};
        auto add = [&](int i, int sign) {
            DWORD v = src[std::max(0, std::min(len - 1, i))];
            for (int c = 0; c < 3; c++) sum[c] += sign * (int)((v >> (c * 8)) & 255);
        };
        for (int i = -r; i <= r; i++) add(i, 1);
        for (int i = 0; i < len; i++) {
            DWORD v = 0;
            for (int c = 0; c < 3; c++) v |= (DWORD)(sum[c] / (2 * r + 1)) << (c * 8);
            p[(size_t)i * step] = v;
            add(i + r + 1, 1); add(i - r, -1);
        }
    }
}

// assinatura do papel de parede (arquivo, data de modificacao, modo, cor). ler isto custa
// milissegundos; decodificar a imagem custa centenas. so refazemos o fundo se a assinatura mudar.
static std::wstring WallpaperSignature() {
    IDesktopWallpaper* desk = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(DesktopWallpaper), nullptr, CLSCTX_ALL, __uuidof(IDesktopWallpaper), (void**)&desk))) return L"";
    std::wstring sig;
    COLORREF solid = 0;
    DESKTOP_WALLPAPER_POSITION mode = DWPOS_FILL;
    desk->GetBackgroundColor(&solid);
    desk->GetPosition(&mode);
    sig = std::to_wstring(solid) + L"|" + std::to_wstring((int)mode);
    UINT count = 0;
    desk->GetMonitorDevicePathCount(&count);
    for (UINT i = 0; i < count; i++) {
        LPWSTR id = nullptr, file = nullptr;
        if (FAILED(desk->GetMonitorDevicePathAt(i, &id))) continue;
        if (SUCCEEDED(desk->GetWallpaper(id, &file)) && file) {
            WIN32_FILE_ATTRIBUTE_DATA d = {};
            GetFileAttributesExW(file, GetFileExInfoStandard, &d);
            sig += L"|" + std::wstring(file) + L"@" + std::to_wstring(((ULONGLONG)d.ftLastWriteTime.dwHighDateTime << 32) | d.ftLastWriteTime.dwLowDateTime);
            CoTaskMemFree(file);
        }
        CoTaskMemFree(id);
    }
    desk->Release();
    return sig;
}
// true (e invalida os fundos prontos) apenas se o papel de parede realmente mudou
static bool WallpaperChanged() {
    std::wstring now = WallpaperSignature();
    if (now.empty() || now == g_wallSig) return false;
    g_wallSig = now;
    g_wallGen++;
    return true;
}

// tudo o que o calculo do fundo precisa, copiado para nao depender do estado da interface
struct BackdropJob {
    HWND h; RECT bar, mon; COLORREF color; int blur, opacity, width, height, r, alpha; unsigned gen;
    std::vector<DWORD> out;
};

static void BuildBackdrop(BackdropJob& j) {
    int r = j.r, w = j.width + 2 * r, hh = j.height + 2 * r;
    std::vector<DWORD> px((size_t)w * hh);
    {
        Gdiplus::Bitmap bmp(w, hh, w * 4, PixelFormat32bppRGB, (BYTE*)px.data());
        Gdiplus::Graphics g(&bmp);
        g.TranslateTransform((Gdiplus::REAL)(r - j.bar.left), (Gdiplus::REAL)(r - j.bar.top));
        Wallpaper(g, j.mon);
    }
    for (int pass = 0; r && pass < 3; pass++) {
        BlurPass(px, hh, w, w, 1, r);
        BlurPass(px, w, hh, 1, w, r);
    }
    int a = j.alpha, tint[] = {GetBValue(j.color), GetGValue(j.color), GetRValue(j.color)};
    j.out.assign((size_t)j.width * j.height, 0);
    for (int y = 0; y < j.height; y++)
        for (int x = 0; x < j.width; x++) {
            DWORD v = px[(size_t)(y + r) * w + x + r], out = 0;
            for (int c = 0; c < 3; c++)
                out |= (DWORD)((((v >> (c * 8)) & 255) * (255 - a) + tint[c] * a) / 255) << (c * 8);
            j.out[(size_t)y * j.width + x] = out;
        }
}

// roda fora da thread da interface: decodificar o papel de parede travava a barra (e, por
// tabela, os programas que falam com a bandeja)
static DWORD WINAPI BackdropThread(LPVOID p) {
    BackdropJob* j = (BackdropJob*)p;
    bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    BuildBackdrop(*j);
    if (com) CoUninitialize();
    if (!PostMessageW(j->h, WM_BACKDROP, 0, (LPARAM)j)) delete j;
    return 0;
}

// devolve o ultimo fundo pronto (pode estar vazio ou antigo) e, se ele nao vale mais,
// calcula o novo em segundo plano; quando termina, a barra e redesenhada.
static const std::vector<DWORD>& BackdropFor(HWND h, int width, int height) {
    static ULONG_PTR token;
    if (!token) { Gdiplus::GdiplusStartupInput in; Gdiplus::GdiplusStartup(&token, &in, nullptr); }
    if (g_wallSig.empty()) g_wallSig = WallpaperSignature();
    RECT bar; GetWindowRect(h, &bar);
    Backdrop& b = g_back[h];
    bool fresh = b.px.size() == (size_t)width * height && b.w == width && b.h == height && EqualRect(&b.rc, &bar) &&
                 b.color == g_color && b.blur == g_blur && b.opacity == g_opacity && b.gen == g_wallGen;
    if (fresh || b.pending) return b.px;
    const int radius[] = {0, 5, 14}, alphas[] = {40, 110, 180};
    MONITORINFO mi = {}; mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
    BackdropJob* j = new BackdropJob{h, bar, mi.rcMonitor, g_color, g_blur, g_opacity, width, height,
                                     S(radius[g_blur]), alphas[g_opacity], g_wallGen, {}};
    if (HANDLE t = CreateThread(nullptr, 0, BackdropThread, j, 0, nullptr)) { CloseHandle(t); b.pending = true; }
    else delete j;
    return b.px;
}
// chamado pela janela quando o calculo termina
static void BackdropDone(BackdropJob* j) {
    auto it = g_back.find(j->h);
    if (g_on && it != g_back.end()) {
        Backdrop& b = it->second;
        b.px = std::move(j->out);
        b.rc = j->bar; b.color = j->color; b.blur = j->blur; b.opacity = j->opacity;
        b.w = j->width; b.h = j->height; b.gen = j->gen; b.pending = false;
        InvalidateRect(j->h, nullptr, FALSE);
    }
    delete j;
}
