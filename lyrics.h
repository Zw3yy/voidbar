// letra da musica que esta tocando (spotify, youtube etc.). incluido no fim de extras.h.
// fonte: lrclib (lrclib.net), servico gratuito e aberto de letras sincronizadas.
// so busca quando o popup da letra esta aberto, uma vez por faixa, e guarda o resultado na
// memoria. a winhttp so e carregada na primeira busca; nada roda com o popup fechado.
#include <winhttp.h>
#include <climits>
#include <cmath>
#include "version.h"

enum { WM_LYRICS = WM_APP + 6 };
enum { LYR_FETCHING, LYR_SYNCED, LYR_PLAIN, LYR_INSTRUMENTAL, LYR_NOTFOUND, LYR_ERROR, LYR_OFF };
struct Lyrics {
    int state = LYR_FETCHING;
    std::vector<std::pair<int, std::wstring>> lines; // (ms, texto); ms = -1 na letra sem tempo
};
struct LyricsJob { std::wstring title, artist, album; int seconds; std::shared_ptr<Lyrics> out; };

static bool g_lyrOnline = true;         // configuracoes > geral: buscar letras no lrclib
static HWND g_lyrWnd;
static volatile HWND g_lyrNotify;        // lido pela thread da busca
static CRITICAL_SECTION g_lyrLock;      // protege o conteudo de cada lyrics
static std::map<std::wstring, std::shared_ptr<Lyrics>> g_lyrCache; // so a thread da interface
static volatile LONG g_lyrBusy;
static int g_lyrScroll, g_lyrMax, g_lyrCenter; // g_lyrmax: rolagem maxima da letra sem tempo
static std::wstring g_lyrKey;           // faixa mostrada no popup

// ---------- rede (winhttp carregada sob demanda) ----------
static std::string HttpGet(const std::wstring& path, DWORD& status) {
    static HMODULE m = LoadLibraryW(L"winhttp.dll");
    std::string body;
    status = 0;
    if (!m) return body;
#define LYR_FN(n) auto n##_ = (decltype(&n))(void*)GetProcAddress(m, #n)
    LYR_FN(WinHttpOpen); LYR_FN(WinHttpConnect); LYR_FN(WinHttpOpenRequest); LYR_FN(WinHttpSendRequest);
    LYR_FN(WinHttpReceiveResponse); LYR_FN(WinHttpQueryHeaders); LYR_FN(WinHttpReadData);
    LYR_FN(WinHttpCloseHandle); LYR_FN(WinHttpSetTimeouts);
#undef LYR_FN
    if (!WinHttpOpen_ || !WinHttpCloseHandle_) return body;
    const wchar_t* agent = L"VoidBar/" VOIDBAR_VERSION L" (barra de tarefas para Windows)"; // o lrclib pede um nome de cliente
    HINTERNET s = WinHttpOpen_(agent, 4 /* winhttp_access_type_automatic_proxy (8.1+) */, nullptr, nullptr, 0);
    if (!s) s = WinHttpOpen_(agent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0);
    if (!s) return body;
    WinHttpSetTimeouts_(s, 5000, 5000, 8000, 8000);
    HINTERNET c = WinHttpConnect_(s, L"lrclib.net", INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET r = c ? WinHttpOpenRequest_(c, L"GET", path.c_str(), nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE) : nullptr;
    if (r && WinHttpSendRequest_(r, nullptr, 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse_(r, nullptr)) {
        DWORD size = sizeof status;
        WinHttpQueryHeaders_(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &size, nullptr);
        char buf[8192]; DWORD got = 0;
        while (body.size() < (2u << 20) && WinHttpReadData_(r, buf, sizeof buf, &got) && got) body.append(buf, got);
    }
    if (r) WinHttpCloseHandle_(r);
    if (c) WinHttpCloseHandle_(c);
    WinHttpCloseHandle_(s);
    return body;
}
static std::wstring UrlArg(const std::wstring& s) { // utf-8 + %xx
    int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string u(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), &u[0], n, nullptr, nullptr);
    std::wstring out;
    for (unsigned char ch : u) {
        if (isalnum(ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~') out += (wchar_t)ch;
        else { wchar_t h[4]; wsprintfW(h, L"%%%02X", ch); out += h; }
    }
    return out;
}

// ---------- json minimo: so o que o lrclib devolve ----------
static void PutUtf8(std::string& o, unsigned cp) {
    if (cp < 0x80) o += (char)cp;
    else if (cp < 0x800) { o += (char)(0xC0 | cp >> 6); o += (char)(0x80 | (cp & 63)); }
    else if (cp < 0x10000) { o += (char)(0xE0 | cp >> 12); o += (char)(0x80 | (cp >> 6 & 63)); o += (char)(0x80 | (cp & 63)); }
    else { o += (char)(0xF0 | cp >> 18); o += (char)(0x80 | (cp >> 12 & 63)); o += (char)(0x80 | (cp >> 6 & 63)); o += (char)(0x80 | (cp & 63)); }
}
// primeiro campo "name" com valor texto (ignora os que sao null); false se nao houver
static bool JsonText(const std::string& j, const char* name, std::wstring& out) {
    std::string key = std::string("\"") + name + "\"";
    for (size_t at = j.find(key); at != std::string::npos; at = j.find(key, at + 1)) {
        size_t i = at + key.size();
        while (i < j.size() && (j[i] == ' ' || j[i] == ':')) i++;
        if (i >= j.size() || j[i] != '"') continue;
        std::string u;
        for (i++; i < j.size() && j[i] != '"'; i++) {
            if (j[i] != '\\') { u += j[i]; continue; }
            if (++i >= j.size()) break;
            char e = j[i];
            if (e == 'n') u += '\n'; else if (e == 't') u += '\t'; else if (e == 'r') {}
            else if (e == 'b' || e == 'f') {}
            else if (e == 'u' && i + 4 < j.size()) {
                unsigned cp = strtoul(j.substr(i + 1, 4).c_str(), nullptr, 16); i += 4;
                if (cp >= 0xD800 && cp < 0xDC00 && i + 6 < j.size() && j[i + 1] == '\\' && j[i + 2] == 'u') {
                    unsigned lo = strtoul(j.substr(i + 3, 4).c_str(), nullptr, 16);
                    if (lo >= 0xDC00 && lo < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); i += 6; }
                }
                PutUtf8(u, cp);
            } else u += e; // \" \\ \/
        }
        int n = MultiByteToWideChar(CP_UTF8, 0, u.c_str(), (int)u.size(), nullptr, 0);
        out.assign(n, 0);
        MultiByteToWideChar(CP_UTF8, 0, u.c_str(), (int)u.size(), &out[0], n);
        return true;
    }
    return false;
}

// ---------- lrc: "[mm:ss.xx] texto", as vezes varios tempos na mesma linha ----------
static void ParseLrc(const std::wstring& lrc, std::vector<std::pair<int, std::wstring>>& out) {
    size_t p = 0;
    while (p <= lrc.size()) {
        size_t e = lrc.find(L'\n', p);
        if (e == std::wstring::npos) e = lrc.size();
        std::wstring line = lrc.substr(p, e - p);
        p = e + 1;
        std::vector<int> times;
        size_t i = 0;
        while (i < line.size() && line[i] == L'[') {
            size_t close = line.find(L']', i);
            if (close == std::wstring::npos) break;
            int mm = 0, ss = 0, frac = 0, digits = 0; wchar_t sep = 0;
            const wchar_t* t = line.c_str() + i + 1;
            if (swscanf(t, L"%d:%d%c%n", &mm, &ss, &sep, &digits) >= 2 && iswdigit(*t)) {
                int ms = (mm * 60 + ss) * 1000;
                if (sep == L'.' || sep == L':') {
                    const wchar_t* f = t + digits; int scale = 100;
                    for (; iswdigit(*f) && scale; f++, scale /= 10) frac += (*f - L'0') * scale;
                    ms += frac;
                }
                times.push_back(ms);
            }
            i = close + 1;
        }
        if (times.empty()) continue; // marcas como [ar:...] ou linha sem tempo
        std::wstring text = line.substr(i);
        while (!text.empty() && iswspace(text.back())) text.pop_back();
        while (!text.empty() && iswspace(text[0])) text.erase(0, 1);
        if (text.empty()) text = L"♪"; // trecho instrumental
        for (int t : times) out.push_back({t, text});
    }
    std::stable_sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.first < b.first; });
}
// ---------- escolha entre os resultados ----------
// separa os objetos de uma resposta: a lista de /api/search ou o objeto unico de /api/get
static std::vector<std::string> JsonObjects(const std::string& j) {
    std::vector<std::string> v;
    int depth = 0; size_t start = 0; bool text = false;
    for (size_t i = 0; i < j.size(); i++) {
        char c = j[i];
        if (text) { if (c == '\\') i++; else if (c == '"') text = false; }
        else if (c == '"') text = true;
        else if (c == '{') { if (!depth++) start = i; }
        else if (c == '}' && depth && !--depth) v.push_back(j.substr(start, i + 1 - start));
    }
    return v;
}
static double JsonNumber(const std::string& j, const char* name) { // -1 se faltar ou for null
    std::string key = std::string("\"") + name + "\"";
    size_t i = j.find(key);
    if (i == std::string::npos) return -1;
    for (i += key.size(); i < j.size() && (j[i] == ' ' || j[i] == ':'); i++) {}
    return i < j.size() && isdigit((unsigned char)j[i]) ? strtod(j.c_str() + i, nullptr) : -1;
}
// nota de um resultado: quanto menor, melhor. a duracao separa a gravacao certa das versoes ao
// vivo, remixes e covers, cuja letra sairia do tempo.
enum { RATE_PLAIN = 100, RATE_INSTRUMENTAL = 200, RATE_OTHER = 1000, RATE_NONE = INT_MAX };
static int Rate(const std::string& o, int seconds, bool strict) {
    std::wstring s;
    bool synced = JsonText(o, "syncedLyrics", s) && !s.empty(), plain = JsonText(o, "plainLyrics", s) && !s.empty();
    double length = JsonNumber(o, "duration");
    int diff = seconds <= 0 ? 0 : length < 0 ? 9999 : (int)std::min(9999.0, fabs(length - seconds));
    if (strict && (seconds <= 0 || diff > 5)) return RATE_NONE;
    if (diff <= 15) {
        if (synced) return diff;
        if (plain) return RATE_PLAIN + diff;
        if (o.find("\"instrumental\":true") != std::string::npos) return RATE_INSTRUMENTAL + diff;
    }
    return synced || plain ? RATE_OTHER + diff : RATE_NONE;
}
static Lyrics ReadLyrics(const std::string& o, int rate) {
    Lyrics r;
    std::wstring text;
    r.state = LYR_INSTRUMENTAL;
    if (rate >= RATE_INSTRUMENTAL && rate < RATE_OTHER) return r;
    if (JsonText(o, "syncedLyrics", text)) ParseLrc(text, r.lines);
    if (!r.lines.empty() && rate < RATE_OTHER) { r.state = LYR_SYNCED; return r; }
    r.state = LYR_PLAIN;
    if (JsonText(o, "plainLyrics", text) && !text.empty()) {
        r.lines.clear();
        size_t p = 0;
        while (p <= text.size()) {
            size_t e = text.find(L'\n', p);
            if (e == std::wstring::npos) e = text.size();
            std::wstring t = text.substr(p, e - p);
            if (!t.empty() && t.back() == L'\r') t.pop_back();
            r.lines.push_back({-1, t.empty() ? L" " : t});
            p = e + 1;
        }
    }
    for (auto& l : r.lines) l.first = -1; // tempos de outra versao: mostra so o texto
    if (r.lines.empty()) r.state = LYR_NOTFOUND;
    return r;
}

// ---------- busca ----------
static std::wstring Trim(std::wstring s) {
    while (!s.empty() && iswspace(s.back())) s.pop_back();
    while (!s.empty() && iswspace(s[0])) s.erase(0, 1);
    return s;
}
// "musica (clipe oficial) [4k]" -> "musica"
static std::wstring WithoutBrackets(const std::wstring& s) {
    std::wstring q;
    int depth = 0;
    for (wchar_t ch : s) {
        if (ch == L'(' || ch == L'[') depth++;
        else if ((ch == L')' || ch == L']') && depth) depth--;
        else if (!depth) q += ch;
    }
    q = Trim(q);
    return q.empty() ? s : q;
}
static DWORD WINAPI LyricsThread(LPVOID p) {
    std::unique_ptr<LyricsJob> job((LyricsJob*)p);
    std::string best;
    int rate = RATE_NONE;
    bool offline = false;
    // cada pedido guarda o melhor resultado ate agora; true quando nao vale a pena continuar
    auto ask = [&](const std::wstring& path, bool strict = false) {
        DWORD status = 0;
        std::string json = HttpGet(path, status);
        if (status != 200) { // 400 e 404: nada para este pedido, mas outro ainda pode achar
            offline = status != 400 && status != 404;
            return offline;
        }
        for (auto& o : JsonObjects(json))
            if (int r = Rate(o, job->seconds, strict); r < rate) { rate = r; best = o; }
        return rate < RATE_PLAIN;
    };
    auto named = [](const std::wstring& title, const std::wstring& artist) {
        return L"track_name=" + UrlArg(title) + L"&artist_name=" + UrlArg(artist);
    };
    auto search = [&] {
        std::wstring title = WithoutBrackets(job->title), artist = job->artist;
        if (size_t n = artist.size(); n > 8 && artist.compare(n - 8, 8, L" - Topic") == 0) artist.resize(n - 8); // canais do youtube
        if (!artist.empty()) { // o lrclib recusa pedidos sem artista
            std::wstring get = L"/api/get?" + named(job->title, artist);
            if (!job->album.empty()) get += L"&album_name=" + UrlArg(job->album);
            if (job->seconds > 0 && job->seconds <= 3600) get += L"&duration=" + std::to_wstring(job->seconds);
            if (ask(get) || (rate >= RATE_INSTRUMENTAL && rate < RATE_OTHER)) return;
            if (ask(L"/api/search?" + named(title, artist))) return;
        }
        // videos e arquivos sem etiquetas: o titulo costuma ser "artista - musica"
        size_t dash = title.find(L" - ");
        if (dash != std::wstring::npos) {
            if (ask(L"/api/search?" + named(Trim(title.substr(dash + 3)), Trim(title.substr(0, dash))))) return;
            ask(L"/api/search?q=" + UrlArg(title));
        } else if (artist.empty()) ask(L"/api/search?q=" + UrlArg(title), true); // so o nome: exige a mesma duracao
    };
    search();
    Lyrics r;
    if (rate != RATE_NONE) r = ReadLyrics(best, rate);
    else r.state = offline ? LYR_ERROR : LYR_NOTFOUND;
    EnterCriticalSection(&g_lyrLock);
    job->out->lines.swap(r.lines);
    job->out->state = r.state;
    LeaveCriticalSection(&g_lyrLock);
    InterlockedExchange(&g_lyrBusy, 0);
    if (HWND h = g_lyrNotify) PostMessageW(h, WM_LYRICS, 0, 0);
    return 0;
}

// ---------- faixa atual e busca ----------
static std::shared_ptr<Lyrics> CurrentLyrics() { // thread da interface
    EnterCriticalSection(&g_spotLock);
    std::wstring title = g_title, artist = g_artist, album = g_album;
    int seconds = (int)(g_len / 10000000);
    LeaveCriticalSection(&g_spotLock);
    if (title.empty()) return nullptr;
    std::wstring key = title + L'\x1f' + artist;
    if (key != g_lyrKey) { g_lyrKey = key; g_lyrScroll = 0; }
    auto& slot = g_lyrCache[key];
    if (slot) return slot; // inclusive com erro: so tenta de novo ao reabrir o popup (forgeterrors)
    // outra faixa ainda esta sendo buscada; esta vem quando ela terminar. o "buscando" provisorio
    // nao vai para o cache: guardado, parecia uma busca em andamento e a letra nunca era pedida
    if (g_lyrBusy) return std::make_shared<Lyrics>();
    if (g_lyrCache.size() > 40) g_lyrCache.clear();
    auto& s = g_lyrCache[key];
    s = std::make_shared<Lyrics>();
    InterlockedExchange(&g_lyrBusy, 1);
    LyricsJob* job = new LyricsJob{title, artist, album, seconds, s};
    HANDLE t = CreateThread(nullptr, 0, LyricsThread, job, 0, nullptr);
    if (t) CloseHandle(t);
    else { delete job; InterlockedExchange(&g_lyrBusy, 0); s->state = LYR_ERROR; }
    return s;
}

// ---------- popup ----------
static int LyricsNow() { // posicao atual em ms, contando o tempo desde a ultima leitura
    EnterCriticalSection(&g_spotLock);
    long long pos = g_pos / 10000, len = g_len / 10000;
    if (g_playing) pos += (long long)(GetTickCount64() - g_posTick);
    LeaveCriticalSection(&g_spotLock);
    return (int)std::max(0LL, len > 0 ? std::min(pos, len) : pos);
}
static void PaintLyrics(HWND h) {
    static HFONT bold;
    static int boldDpi;
    if (!bold || boldDpi != g_dpi) { // o popup pode abrir em monitores com escalas diferentes
        if (bold) DeleteObject(bold);
        bold = CreateFontW(-S(15), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        boldDpi = g_dpi;
    }
    PAINTSTRUCT ps; HDC screen = BeginPaint(h, &ps);
    RECT c; GetClientRect(h, &c);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, c.right, c.bottom);
    HGDIOBJ oldBmp = SelectObject(dc, bmp), oldFont = SelectObject(dc, g_font);
    SetBkMode(dc, TRANSPARENT);
    COLORREF fg = IsLight() ? RGB(20, 22, 28) : RGB(236, 239, 244);
    COLORREF dim = RGB((GetRValue(fg) + GetRValue(g_color)) / 2, (GetGValue(fg) + GetGValue(g_color)) / 2,
                       (GetBValue(fg) + GetBValue(g_color)) / 2);
    Box(dc, c, g_color);
    EnterCriticalSection(&g_spotLock);
    std::wstring song = g_song;
    bool playing = g_playing;
    LeaveCriticalSection(&g_spotLock);
    SetTextColor(dc, fg);
    Text(dc, song.c_str(), {S(12), 0, c.right - S(62), S(34)}, DT_LEFT);
    SetTextColor(dc, dim);
    Text(dc, L"LRCLIB", {c.right - S(62), 0, c.right - S(12), S(34)}, DT_RIGHT);
    Box(dc, {S(12), S(34), c.right - S(12), S(35)}, Tint(24));

    RECT body = {S(16), S(40), c.right - S(16), c.bottom - S(8)};
    auto lyr = g_lyrOnline ? CurrentLyrics() : nullptr;
    KillTimer(h, 1);
    EnterCriticalSection(&g_lyrLock);
    int state = !g_lyrOnline ? LYR_OFF : lyr ? lyr->state : LYR_NOTFOUND;
    const wchar_t* msg = state == LYR_FETCHING ? T(S_LYR_FETCHING) : state == LYR_INSTRUMENTAL ? T(S_LYR_INSTR)
                       : state == LYR_NOTFOUND ? T(S_LYR_NOTFOUND) : state == LYR_ERROR ? T(S_LYR_ERROR)
                       : state == LYR_OFF ? T(S_LYR_OFF) : nullptr;
    if (msg) { SetTextColor(dc, dim); Text(dc, msg, body, DT_CENTER); }
    else {
        auto& lines = lyr->lines;
        int n = (int)lines.size(), cur = -1, now = LyricsNow();
        if (state == LYR_SYNCED) {
            while (cur + 1 < n && lines[cur + 1].first <= now) cur++;
            // proxima troca de linha: acorda so nessa hora (sem timer fixo)
            if (playing && cur + 1 < n) SetTimer(h, 1, std::max(40, lines[cur + 1].first - now + 15), nullptr);
        }
        UINT fmt = DT_CENTER | DT_WORDBREAK | DT_NOPREFIX;
        int width = body.right - body.left, gap = S(6);
        auto height = [&](int i) {
            SelectObject(dc, i == cur ? bold : g_font);
            RECT m = {0, 0, width, 0};
            DrawTextW(dc, lines[i].second.c_str(), -1, &m, fmt | DT_CALCRECT);
            return (int)m.bottom;
        };
        // linha atual no meio (um pouco acima); letra sem tempo rola com a roda do mouse
        if (state == LYR_PLAIN) { // altura total medida uma vez por letra: a rolagem para no fim
            static std::wstring measured;
            static int total;
            if (measured != g_lyrKey) {
                measured = g_lyrKey; total = 0;
                for (int i = 0; i < n; i++) total += height(i) + gap;
            }
            g_lyrMax = std::max(0, total - gap - (int)(body.bottom - body.top));
        } else g_lyrMax = 0; // a letra sincronizada acompanha a musica sozinha
        g_lyrScroll = std::min(g_lyrScroll, g_lyrMax);
        int first = 0, y = body.top - g_lyrScroll;
        if (cur >= 0) {
            first = cur; y = body.top + (body.bottom - body.top) * 2 / 5 - height(cur) / 2;
            while (first > 0 && y > body.top) { first--; y -= height(first) + gap; }
        }
        g_lyrCenter = state == LYR_SYNCED ? cur : -1;
        HRGN clip = CreateRectRgnIndirect(&body);
        SelectClipRgn(dc, clip);
        for (int i = first; i < n && y < body.bottom; i++) {
            int hh = height(i);
            SetTextColor(dc, state == LYR_PLAIN || i == cur ? fg : dim);
            RECT r = {body.left, y, body.right, y + hh};
            DrawTextW(dc, lines[i].second.c_str(), -1, &r, fmt);
            y += hh + gap;
        }
        SelectClipRgn(dc, nullptr);
        DeleteObject(clip);
    }
    LeaveCriticalSection(&g_lyrLock);
    BitBlt(screen, 0, 0, c.right, c.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldBmp); SelectObject(dc, oldFont);
    DeleteObject(bmp); DeleteDC(dc);
    EndPaint(h, &ps);
}
static LRESULT CALLBACK LyricsProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_ACTIVATE: if (LOWORD(w) == WA_INACTIVE) PostMessageW(h, WM_CLOSE, 0, 0); break;
    case WM_DESTROY: g_lyrWnd = g_lyrNotify = nullptr; break;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: PaintLyrics(h); return 0;
    case WM_TIMER: case WM_LYRICS: InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_MOUSEWHEEL:
        if (int s = std::max(0, std::min(g_lyrMax, g_lyrScroll - GET_WHEEL_DELTA_WPARAM(w) * S(40) / WHEEL_DELTA)); s != g_lyrScroll) {
            g_lyrScroll = s;
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
// esquece as buscas que falharam (ex.: sem internet), para tentar de novo. so ao abrir o popup:
// tentar a cada desenho repetia o pedido sem parar enquanto a falha durasse.
static void ForgetErrors() {
    EnterCriticalSection(&g_lyrLock);
    for (auto it = g_lyrCache.begin(); it != g_lyrCache.end();)
        it = it->second && it->second->state == LYR_ERROR ? g_lyrCache.erase(it) : std::next(it);
    LeaveCriticalSection(&g_lyrLock);
}
static void ToggleLyrics(int center) { // clique no nome da musica
    static bool init = false;
    if (!init) {
        init = true;
        InitializeCriticalSection(&g_lyrLock);
        WNDCLASSW wc = {};
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpfnWndProc = LyricsProc; wc.lpszClassName = L"VoidBarLetra";
        RegisterClassW(&wc);
    }
    if (g_lyrWnd) { DestroyWindow(g_lyrWnd); return; }
    ForgetErrors();
    g_lyrWnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"VoidBarLetra", L"", WS_POPUP | WS_BORDER,
                               0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    g_lyrNotify = g_lyrWnd;
    Popup(g_lyrWnd, center, S(380), S(330));
    SetForegroundWindow(g_lyrWnd);
}
static void LyricsPolled() { // a cada leitura do spotify (so faz algo com o popup aberto)
    if (!g_lyrWnd) return;
    if (!g_hasSession) { DestroyWindow(g_lyrWnd); return; }
    InvalidateRect(g_lyrWnd, nullptr, FALSE);
}
