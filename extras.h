// volume, cronometro, timer, alarme, bateria, rede e midia (spotify, youtube etc.). incluido por widgets.h.
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <iphlpapi.h>
#include <netioapi.h>

static ULONGLONG g_swStart, g_swSum, g_tmEnd, g_tmLeft = 300000, g_tmSet = 300000; // ms; g_tmset: duracao escolhida, para onde o timer volta
static int g_alMin = 420, g_alFired = -1, g_ring = -1, g_panelId;
static bool g_alOn, g_muted;
static HWND g_panel;

// ---------- volume ----------
// todo acesso ao audio fica na thread do poller (abaixo). a barra so pede a mudanca e le o
// resultado em g_volstate; antes o rolar do mouse fazia a chamada entre processos aqui, e as
// duas threads escreviam no mesmo valor sem trava.
static volatile LONG g_volState = -1, g_volDelta, g_volToggle; // estado: nivel 0..100 | mudo << 8
static HANDLE g_pollWake;
static void Volume(int delta, bool toggle = false) { // delta em %
    Widget& w = g_widgets[W_VOL];
    if (delta) { w.value = std::max(0, std::min(100, w.value + delta)); g_muted = false; } // resposta imediata
    if (toggle) g_muted = !g_muted;
    InterlockedExchangeAdd(&g_volDelta, delta);
    if (toggle) InterlockedExchange(&g_volToggle, 1);
    if (g_pollWake) SetEvent(g_pollWake);
}
static void SyncVolume() { // thread da interface
    LONG s = g_volState;
    if (s < 0) return;
    g_widgets[W_VOL].value = s & 255;
    g_muted = (s & 256) != 0;
}

// ---------- midia: spotify, youtube no navegador e outros (controles de midia do windows 10/11, via com puro) ----------
template <class... A> static HRESULT V(void* o, int i, A... a) {
    return ((HRESULT (STDMETHODCALLTYPE*)(void*, A...))(*(void***)o)[i])(o, a...);
}
static void Free(void* o) { if (o) ((IUnknown*)o)->Release(); }
static void* Await(void* op) { // espera no maximo ~200 ms
    static const GUID info = {0x36, 0, 0, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}};
    void *i = nullptr, *out = nullptr;
    if (!op || FAILED(((IUnknown*)op)->QueryInterface(info, &i))) { Free(op); return nullptr; }
    int status = 0;
    for (int n = 0; n < 100 && SUCCEEDED(V(i, 7, &status)) && !status; n++) Sleep(2);
    if (status == 1) V(op, 8, &out);
    Free(i); Free(op);
    return out;
}
typedef HRESULT (WINAPI *MakeStr)(const wchar_t*, UINT32, void**);
typedef HRESULT (WINAPI *DelStr)(void*);
typedef const wchar_t* (WINAPI *RawStr)(void*, UINT32*);
typedef HRESULT (WINAPI *Factory)(void*, REFIID, void**);
static HMODULE Combase() { static HMODULE m = LoadLibraryW(L"combase.dll"); return m; }
template <class F> static F Fn(const char* n) { return (F)(void*)GetProcAddress(Combase(), n); }
static std::wstring Str(void* obj, int index) {
    void* h = nullptr; std::wstring s;
    if (SUCCEEDED(V(obj, index, &h)) && h) {
        s = Fn<RawStr>("WindowsGetStringRawBuffer")(h, nullptr);
        Fn<DelStr>("WindowsDeleteString")(h);
    }
    return s;
}
// a leitura de volume e do spotify roda numa thread propria (poller, abaixo): sao chamadas
// entre processos que, se o servico de audio ou de midia demorar, deixavam a barra parada.
static thread_local void *g_media, *g_session; // so a thread do poller mexe nestes
static CRITICAL_SECTION g_spotLock;            // protege os campos abaixo
static std::wstring g_song, g_title, g_artist, g_album; // titulo, artista e album: busca da letra
static long long g_pos, g_len;
static ULONGLONG g_posTick; // quando g_pos foi lido
static bool g_playing;
static volatile bool g_hasSession;
static volatile LONG g_spotCmd;

static ULONGLONG g_mediaScan; // ultima vez que a lista de sessoes foi percorrida
static int SessionStatus(void* s) { // 4 = tocando, 5 = pausado
    void* play = nullptr; int status = 0;
    if (SUCCEEDED(V(s, 9, &play)) && play) { V(play, 7, &status); Free(play); }
    return status;
}
// qual player mostrar: um que esta tocando (spotify primeiro), senao o atual do windows,
// senao o spotify pausado. a lista e refeita a cada 5 s tocando e a cada 2 s parado; entre
// uma e outra so a sessao escolhida e lida.
static void PickSession() {
    void *list = nullptr, *cur = nullptr; unsigned count = 0;
    g_mediaScan = GetTickCount64();
    std::wstring current;
    if (SUCCEEDED(V(g_media, 6, &cur)) && cur) { current = Str(cur, 6); Free(cur); }
    if (FAILED(V(g_media, 7, &list)) || !list) return;
    V(list, 7, &count);
    void* best = nullptr; int bestScore = 0;
    for (unsigned i = 0; i < count; i++) {
        void* s = nullptr;
        if (FAILED(V(list, 6, i, &s)) || !s) continue;
        std::wstring app = Str(s, 6);
        bool spotify = app.find(L"Spotify") != std::wstring::npos;
        int score = SessionStatus(s) == 4 ? 4 + spotify : !current.empty() && app == current ? 2 : spotify ? 1 : 0;
        if (score > bestScore) { Free(best); best = s; bestScore = score; } else Free(s);
    }
    Free(list);
    Free(g_session);
    g_session = best;
}
static void SpotifyPoll() {
    if (!g_media) {
        static const GUID iid = {0x2050c4ee, 0x11a0, 0x57de, {0xae, 0xd7, 0xc9, 0x7c, 0x70, 0x33, 0x82, 0x45}};
        const wchar_t* name = L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager";
        void *str = nullptr, *factory = nullptr, *op = nullptr;
        if (!Combase() || FAILED(Fn<MakeStr>("WindowsCreateString")(name, lstrlenW(name), &str))) return;
        if (SUCCEEDED(Fn<Factory>("RoGetActivationFactory")(str, iid, &factory)) && SUCCEEDED(V(factory, 6, &op))) g_media = Await(op);
        Fn<DelStr>("WindowsDeleteString")(str); Free(factory);
        if (!g_media) { g_hasSession = false; return; }
    }
    if (!g_session || GetTickCount64() - g_mediaScan > (g_playing ? 5000u : 2000u)) PickSession();
    if (!g_session) { g_hasSession = false; return; }
    void *op = nullptr, *props = nullptr, *line = nullptr, *play = nullptr;
    std::wstring song, title, artist, album;
    bool haveSong = false;
    if (FAILED(V(g_session, 7, &op))) { Free(g_session); g_session = nullptr; g_hasSession = false; return; } // player fechou
    if ((props = Await(op))) {
        title = Str(props, 6); artist = Str(props, 9); album = Str(props, 10);
        song = artist.empty() ? title : title + L" - " + artist;
        haveSong = true;
        Free(props);
    }
    int status = 0;
    if (SUCCEEDED(V(g_session, 9, &play)) && play) V(play, 7, &status);
    bool playing = status == 4;
    long long start = 0, end = 0, pos = 0, updated = 0;
    if (SUCCEEDED(V(g_session, 8, &line)) && line) { V(line, 6, &start); V(line, 7, &end); V(line, 10, &pos); V(line, 11, &updated); }
    FILETIME now; GetSystemTimeAsFileTime(&now);
    if (playing && updated > 0) pos += (long long)U64(now) - updated; // o spotify atualiza a posicao raramente
    long long len = end - start;
    EnterCriticalSection(&g_spotLock);
    if (haveSong) { g_song = song; g_title = title; g_artist = artist; g_album = album; }
    g_playing = playing;
    g_len = len;
    g_pos = std::max(0LL, std::min(pos - start, len));
    g_posTick = GetTickCount64();
    LeaveCriticalSection(&g_spotLock);
    g_hasSession = true;
    Free(play); Free(line);
}
static void SpotifyInvoke(int method) { // 17 anterior, 20 tocar/pausar, 16 proxima (thread do poller)
    void* op = nullptr;
    if (g_session && SUCCEEDED(V(g_session, method, &op))) Free(op);
}

// ---------- poller: volume e spotify, fora da thread da interface ----------
enum { WM_POLLED = WM_APP + 4 };
static HANDLE g_pollThread, g_pollStop;
struct PollCtx { HANDLE stop, wake; };

static void PublishVolume(float v, BOOL muted) {
    LONG s = (LONG)(v * 100 + .5f) | (muted ? 256 : 0);
    if (InterlockedExchange(&g_volState, s) != s) PostMessageW(g_bar, WM_POLLED, 0, 0);
}
// o windows avisa quando o volume muda: nao e preciso perguntar a cada segundo
class VolumeEvents final : public IAudioEndpointVolumeCallback {
    LONG refs = 1;
public:
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
    ULONG STDMETHODCALLTYPE Release() override { LONG r = InterlockedDecrement(&refs); if (!r) delete this; return r; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (IsEqualIID(id, IID_IUnknown) || IsEqualIID(id, __uuidof(IAudioEndpointVolumeCallback))) {
            *out = this; AddRef(); return S_OK;
        }
        *out = nullptr; return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA d) override {
        if (d) PublishVolume(d->fMasterVolume, d->bMuted);
        return S_OK;
    }
};
struct VolumeLink { IAudioEndpointVolume* vol; VolumeEvents* events; ULONGLONG got; };

static void VolumeDrop(VolumeLink& v) {
    if (v.vol && v.events) v.vol->UnregisterControlChangeNotify(v.events);
    if (v.events) v.events->Release();
    if (v.vol) v.vol->Release();
    v.vol = nullptr; v.events = nullptr;
}
static void VolumeRead(VolumeLink& v) {
    ULONGLONG now = GetTickCount64();
    if (v.vol && now - v.got > 15000) VolumeDrop(v); // o dispositivo padrao pode mudar
    if (v.vol) return; // mudancas chegam pelo aviso
    IMMDeviceEnumerator* en = nullptr; IMMDevice* dev = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) &&
        SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eMultimedia, &dev)))
        dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&v.vol);
    if (dev) dev->Release();
    if (en) en->Release();
    v.got = now;
    if (!v.vol) return;
    v.events = new VolumeEvents;
    if (FAILED(v.vol->RegisterControlChangeNotify(v.events))) { v.events->Release(); v.events = nullptr; }
    float level = 0; BOOL m = FALSE;
    if (SUCCEEDED(v.vol->GetMasterVolumeLevelScalar(&level)) && SUCCEEDED(v.vol->GetMute(&m))) PublishVolume(level, m);
    else VolumeDrop(v); // dispositivo sumiu: procura outro na proxima volta
}
static void VolumeApply(VolumeLink& v) { // pedidos da barra (roda do mouse, botoes do painel)
    LONG delta = InterlockedExchange(&g_volDelta, 0), toggle = InterlockedExchange(&g_volToggle, 0);
    if (!v.vol || (!delta && !toggle)) return;
    float level = 0; BOOL m = FALSE;
    v.vol->GetMasterVolumeLevelScalar(&level); v.vol->GetMute(&m);
    if (delta) { level = std::max(0.f, std::min(1.f, level + delta / 100.f)); v.vol->SetMasterVolumeLevelScalar(level, nullptr); m = FALSE; v.vol->SetMute(m, nullptr); }
    if (toggle) { m = !m; v.vol->SetMute(m, nullptr); }
    PublishVolume(level, m); // o aviso tambem chega, mas isto garante a barra certa sem ele
}

static DWORD WINAPI PollThread(LPVOID p) {
    PollCtx ctx = *(PollCtx*)p;
    delete (PollCtx*)p;
    bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    VolumeLink vol = {};
    bool pHas = false, pPlaying = false; long long pPos = -1; std::wstring pSong;
    for (;;) {
        if (g_widgets[W_VOL].on) { VolumeRead(vol); VolumeApply(vol); } else VolumeDrop(vol);
        if (g_widgets[W_SPOT].on) SpotifyPoll(); else g_hasSession = false;
        // avisa a barra so se algo do spotify mudou (o volume avisa sozinho)
        EnterCriticalSection(&g_spotLock);
        bool changed = pHas != g_hasSession || pPlaying != g_playing || pPos != g_pos / 1000 || pSong != g_song;
        pHas = g_hasSession; pPlaying = g_playing; pPos = g_pos / 1000; pSong = g_song;
        LeaveCriticalSection(&g_spotLock);
        if (changed) PostMessageW(g_bar, WM_POLLED, 0, 0);
        // player tocando ou aberto: a cada 1 s (barra de progresso). fechado: so a cada 5 s
        // procura se ele abriu. so volume: acorda apenas para conferir o dispositivo padrao.
        DWORD wait = !g_widgets[W_SPOT].on ? 15000 : g_hasSession ? 1000 : 5000;
        HANDLE h[2] = {ctx.stop, ctx.wake};
        DWORD r = WaitForMultipleObjects(2, h, FALSE, wait);
        if (r == WAIT_OBJECT_0) break;
        if (r == WAIT_OBJECT_0 + 1) // botao do spotify clicado ou pedido de volume
            if (LONG c = InterlockedExchange(&g_spotCmd, 0)) {
                SpotifyInvoke((int)c);
                if (WaitForSingleObject(ctx.stop, 150) == WAIT_OBJECT_0) break; // deixa o comando surtir efeito
            }
    }
    VolumeDrop(vol);
    Free(g_session); Free(g_media);
    g_session = g_media = nullptr;
    g_hasSession = false;
    if (com) CoUninitialize();
    return 0;
}
static void StopPoller() {
    if (!g_pollThread) return;
    SetEvent(g_pollStop);
    if (WaitForSingleObject(g_pollThread, 2000) == WAIT_OBJECT_0) { CloseHandle(g_pollStop); CloseHandle(g_pollWake); }
    // se a thread estiver presa numa chamada do sistema, ela termina sozinha depois; os
    // handles dela ficam abertos de proposito para ela nao esperar em handle invalido
    CloseHandle(g_pollThread);
    g_pollThread = g_pollStop = g_pollWake = nullptr;
    g_hasSession = false;
}
static void SyncPoller() { // roda enquanto o volume ou o spotify estiverem ligados
    bool need = g_widgets[W_VOL].on || g_widgets[W_SPOT].on;
    if (!need) { StopPoller(); return; }
    if (g_pollThread) { SetEvent(g_pollWake); return; } // ja roda: so reavalia quais widgets estao ligados
    g_pollStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_pollWake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    PollCtx* ctx = new PollCtx{g_pollStop, g_pollWake};
    g_pollThread = CreateThread(nullptr, 0, PollThread, ctx, 0, nullptr);
    if (!g_pollThread) { delete ctx; CloseHandle(g_pollStop); CloseHandle(g_pollWake); g_pollStop = g_pollWake = nullptr; }
}
static void SpotifyCommand(int method) { // pede a thread do poller; nunca bloqueia a barra
    InterlockedExchange(&g_spotCmd, method);
    if (g_pollWake) SetEvent(g_pollWake);
}

// ---------- tempo ----------
static ULONGLONG Stopwatch() { return g_swSum + (g_swStart ? GetTickCount64() - g_swStart : 0); }
static ULONGLONG TimerLeft() {
    ULONGLONG now = GetTickCount64();
    return !g_tmEnd ? g_tmLeft : g_tmEnd > now ? g_tmEnd - now : 0;
}
static std::wstring Clock(ULONGLONG ms) {
    wchar_t s[24];
    int t = (int)(ms / 1000);
    if (t >= 3600) wsprintfW(s, L"%d:%02d:%02d", t / 3600, t / 60 % 60, t % 60);
    else wsprintfW(s, L"%02d:%02d", t / 60, t % 60);
    return s;
}
static std::wstring AlarmText() { return Clock((ULONGLONG)g_alMin * 1000); } // hh:mm
static void ExtraTick() {
    if (g_tmEnd && !TimerLeft()) { g_tmEnd = 0; g_tmLeft = g_tmSet; g_ring = W_TIMER; }
    SYSTEMTIME st; GetLocalTime(&st);
    int minute = st.wHour * 60 + st.wMinute;
    if (minute != g_alMin) g_alFired = -1;
    else if (g_alOn && g_alFired != minute) { g_alFired = minute; g_ring = W_ALARM; }
    if (g_ring >= 0 && !g_widgets[g_ring].on) g_ring = -1;
    if (g_ring >= 0) MessageBeep(MB_ICONEXCLAMATION);
}

// ---------- bateria ----------
// nada de timer: o windows avisa (wm_powerbroadcast) quando a carga ou a tomada mudam
static bool g_hasBattery, g_batteryAc, g_batteryCharging;
static DWORD g_batteryLeft = (DWORD)-1; // segundos restantes; -1 = desconhecido
static bool ReadBattery() { // true se algo mudou
    SYSTEM_POWER_STATUS s = {};
    if (!GetSystemPowerStatus(&s)) return false;
    bool has = s.BatteryFlag != 255 && !(s.BatteryFlag & 128) && s.BatteryLifePercent <= 100;
    bool ac = s.ACLineStatus == 1, charging = has && (s.BatteryFlag & 8);
    int value = has ? s.BatteryLifePercent : 0;
    DWORD left = ac ? (DWORD)-1 : s.BatteryLifeTime;
    int& shown = g_widgets[W_BAT].value;
    bool changed = has != g_hasBattery || ac != g_batteryAc || charging != g_batteryCharging || value != shown || left != g_batteryLeft;
    g_hasBattery = has; g_batteryAc = ac; g_batteryCharging = charging; shown = value; g_batteryLeft = left;
    return changed;
}
static void InitBattery() {
    static const GUID percent = {0xa7ad8041, 0xb45a, 0x4cae, {0x87, 0xa3, 0xee, 0xcb, 0xb4, 0x68, 0xa9, 0xe1}};
    static const GUID source = {0x5d3e9a59, 0xe9d5, 0x4b00, {0xa6, 0xbd, 0xff, 0x34, 0xff, 0x51, 0x65, 0x48}};
    RegisterPowerSettingNotification(g_bar, &percent, DEVICE_NOTIFY_WINDOW_HANDLE);
    RegisterPowerSettingNotification(g_bar, &source, DEVICE_NOTIFY_WINDOW_HANDLE);
    ReadBattery();
}
static wchar_t BatteryGlyph() { // segoe mdl2: um icone a cada 10%, com e sem o raio
    int n = std::min(10, g_widgets[W_BAT].value / 10);
    if (g_batteryAc) return n == 10 ? L'\uEA93' : n == 9 ? L'\uE83E' : (wchar_t)(0xE85A + n);
    return n == 10 ? L'\uE83F' : (wchar_t)(0xE850 + n);
}
static std::wstring BatteryText() {
    std::wstring s = std::to_wstring(g_widgets[W_BAT].value) + L"%, ";
    if (g_batteryCharging) return s + T(S_BAT_CHARGING);
    if (g_batteryAc) return s + T(S_BAT_PLUGGED);
    if (g_batteryLeft == (DWORD)-1) return s + T(S_BAT_USING);
    int m = (int)(g_batteryLeft / 60);
    if (m >= 60) s += std::to_wstring(m / 60) + L" h ";
    return s + std::to_wstring(m % 60) + L" min" + T(S_BAT_LEFT);
}

// ---------- rede ----------
// contadores da conexao que leva a internet (a rota padrao), para nao somar adaptadores virtuais.
// so consulta a tabela local do windows: nada e enviado. a iphlpapi so e carregada se o widget for usado.
static ULONGLONG g_netTick, g_netIn, g_netOut; // ultima leitura
static NET_IFINDEX g_netIndex;
static std::wstring g_netDown, g_netUp, g_netName; // vazios: sem rede
static std::wstring Speed(const wchar_t* arrow, ULONGLONG bytes, ULONGLONG ms) {
    ULONGLONG kb = bytes * 1000 / ms / 1024;
    wchar_t s[40], dot[4] = L".";
    GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SDECIMAL, dot, 4);
    const wchar_t* unit = L"MB/s";
    if (kb < 1000) { wsprintfW(s, L"%s %d KB/s", arrow, (int)kb); return s; }
    if (kb >= 1000 * 1024) { kb /= 1024; unit = L"GB/s"; }
    int tenths = (int)(kb * 10 / 1024);
    if (tenths < 100) wsprintfW(s, L"%s %d%s%d %s", arrow, tenths / 10, dot, tenths % 10, unit);
    else wsprintfW(s, L"%s %d %s", arrow, tenths / 10, unit);
    return s;
}
static void ReadNet() { // uma vez por segundo (~0,1 ms)
    static HMODULE m = LoadLibraryW(L"iphlpapi.dll");
    static auto best = (decltype(&GetBestInterfaceEx))(void*)GetProcAddress(m, "GetBestInterfaceEx");
    static auto entry = (decltype(&GetIfEntry2))(void*)GetProcAddress(m, "GetIfEntry2");
    sockaddr_in v4 = {}; // 8.8.8.8 e 2001:4860:4860::8888: servem so para perguntar qual e a rota
    v4.sin_family = AF_INET; v4.sin_addr.s_addr = 0x08080808;
    sockaddr_in6 v6 = {};
    const BYTE addr[16] = {0x20, 0x01, 0x48, 0x60, 0x48, 0x60, 0, 0, 0, 0, 0, 0, 0, 0, 0x88, 0x88};
    v6.sin6_family = AF_INET6; memcpy(&v6.sin6_addr, addr, 16);
    DWORD index = 0;
    MIB_IF_ROW2 row = {};
    bool ok = best && entry && (!best((sockaddr*)&v4, &index) || !best((sockaddr*)&v6, &index));
    row.InterfaceIndex = index;
    if (!ok || entry(&row) || row.Type == IF_TYPE_SOFTWARE_LOOPBACK || row.OperStatus != IfOperStatusUp) {
        g_netTick = 0; g_netDown.clear(); g_netUp.clear(); g_netName.clear();
        return;
    }
    ULONGLONG now = GetTickCount64(), ms = now - g_netTick;
    bool valid = g_netTick && ms && index == g_netIndex && row.InOctets >= g_netIn && row.OutOctets >= g_netOut;
    if (g_netTick && !ms) return;
    g_netDown = Speed(L"\u2193", valid ? row.InOctets - g_netIn : 0, valid ? ms : 1);
    g_netUp = Speed(L"\u2191", valid ? row.OutOctets - g_netOut : 0, valid ? ms : 1);
    g_netName = row.Alias;
    g_netTick = now; g_netIndex = index; g_netIn = row.InOctets; g_netOut = row.OutOctets;
}

// ---------- painel com botoes ----------
static std::vector<const wchar_t*> Buttons() {
    if (g_panelId == W_VOL) return {L"-10", g_muted ? T(S_UNMUTE) : T(S_MUTE), L"+10"};
    if (g_panelId == W_SW) return {g_swStart ? T(S_PAUSE) : T(S_START), T(S_RESET)};
    if (g_panelId == W_TIMER) return {L"-1m", L"+1m", L"+5m", g_tmEnd ? T(S_PAUSE) : T(S_START), T(S_RESET)};
    if (g_panelId == W_BAT) return {T(S_POWER_SET)};
    if (g_panelId == W_NET) return {T(S_NET_SET)};
    return {L"-1h", L"+1h", L"-5m", L"+5m", g_alOn ? T(S_TURN_OFF) : T(S_TURN_ON)};
}
static void Press(int b) {
    ULONGLONG now = GetTickCount64();
    if (g_panelId == W_BAT) Launch(L"ms-settings:powersleep");
    else if (g_panelId == W_NET) Launch(L"ms-settings:network");
    else if (g_panelId == W_VOL) Volume(b == 0 ? -10 : b == 2 ? 10 : 0, b == 1);
    else if (g_panelId == W_SW) {
        if (b == 1) g_swStart = g_swSum = 0;
        else if (g_swStart) { g_swSum = Stopwatch(); g_swStart = 0; }
        else g_swStart = now;
    } else if (g_panelId == W_TIMER) {
        long long left = (long long)TimerLeft();
        bool run = g_tmEnd != 0, fresh = !run && g_tmLeft == g_tmSet;
        if (b < 3) {
            left = std::max(60000LL, left + (b == 0 ? -60000 : b == 1 ? 60000 : 300000));
            if (fresh) { g_tmSet = left; Save(L"TimerMin", (DWORD)(left / 60000)); } // ajuste no meio da contagem nao muda a duracao escolhida
        }
        else if (b == 3) run = !run;
        else { left = g_tmSet; run = false; }
        g_tmLeft = left; g_tmEnd = run ? now + left : 0;
    } else {
        const int step[] = {-60, 60, -5, 5};
        if (b < 4) g_alMin = (g_alMin + step[b] + 1440) % 1440; else g_alOn = !g_alOn;
        Save(L"AlarmeMin", g_alMin); Save(L"AlarmeLigado", g_alOn);
    }
}
static LRESULT CALLBACK PanelProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    RECT c; GetClientRect(h, &c);
    auto buttons = Buttons();
    int n = (int)buttons.size(), bw = (c.right - S(8)) / n;
    switch (m) {
    case WM_ACTIVATE: if (LOWORD(w) == WA_INACTIVE) PostMessageW(h, WM_CLOSE, 0, 0); break;
    case WM_DESTROY: g_panel = nullptr; break;
    case WM_ERASEBKGND: return 1;
    case WM_TIMER: InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_LBUTTONUP: {
        int i = (GET_X_LPARAM(l) - S(4)) / bw;
        if (GET_Y_LPARAM(l) >= S(48) && i >= 0 && i < n) { Press(i); InvalidateRect(h, nullptr, FALSE); Redraw(); }
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC screen = BeginPaint(h, &ps);
        HDC dc = CreateCompatibleDC(screen); // desenha fora da tela para nao piscar
        HBITMAP bmp = CreateCompatibleBitmap(screen, c.right, c.bottom);
        HGDIOBJ oldBmp = SelectObject(dc, bmp), old = SelectObject(dc, g_font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, IsLight() ? RGB(20, 22, 28) : RGB(236, 239, 244));
        Box(dc, c, g_color);
        std::wstring title = g_panelId == W_VOL ? std::wstring(T(S_W_VOL)) + L": " + std::to_wstring(g_widgets[W_VOL].value) + L"%"
            : g_panelId == W_SW ? Clock(Stopwatch()) + L"." + std::to_wstring(Stopwatch() / 100 % 10)
            : g_panelId == W_TIMER ? Clock(TimerLeft())
            : g_panelId == W_BAT ? BatteryText()
            : g_panelId == W_NET ? (g_netDown.empty() ? std::wstring(T(S_NET_NONE)) : g_netDown + L"   " + g_netUp + L"   " + g_netName)
            : AlarmText() + T(g_alOn ? S_ALARM_ON : S_ALARM_OFF);
        Text(dc, title.c_str(), {0, 0, c.right, S(46)}, DT_CENTER);
        for (int i = 0; i < n; i++) {
            RECT r = {S(4) + i * bw + S(2), S(50), S(4) + (i + 1) * bw - S(2), S(82)};
            Round(dc, r, Tint(34), S(6)); Text(dc, buttons[i], r, DT_CENTER);
        }
        BitBlt(screen, 0, 0, c.right, c.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, old); SelectObject(dc, oldBmp); DeleteObject(bmp); DeleteDC(dc);
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}
static void TogglePanel(int id, int center) {
    bool same = g_panel && g_panelId == id;
    if (g_panel) DestroyWindow(g_panel);
    if (same) return;
    g_panelId = id;
    g_panel = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"VoidBarAcao", L"", WS_POPUP | WS_BORDER,
                              0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    Popup(g_panel, center, S(300), S(90));
    // so o cronometro (decimos), o timer e a rede mudam sozinhos; volume, bateria e alarme redesenham quando mudam
    if (id == W_SW || id == W_TIMER || id == W_NET) SetTimer(g_panel, 1, id == W_SW ? 100 : 500, nullptr);
    SetForegroundWindow(g_panel);
}

#include "lyrics.h"
