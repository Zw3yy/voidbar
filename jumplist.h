// listas de atalhos (jump lists) no menu do botao direito: tarefas do programa (ex.: "nova janela
// privada") e arquivos recentes. incluido por voidbar.cpp.
// tudo e lido na hora em que o menu abre; nada fica na memoria depois. quem guarda os recentes e o
// windows: se eles estiverem desligados nas configuracoes dele, tambem nao aparecem aqui.

// ---------- id que o windows usa para as listas do programa ----------
// interface interna do shell (windows 8 ou mais novo), a mesma que a barra do windows usa. se um
// dia ela sumir, o iid deixa de ser aceito e o menu apenas fica sem a lista.
struct IAppResolver : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE OfShortcut(IShellItem*, LPWSTR*) = 0;
    virtual HRESULT STDMETHODCALLTYPE OfShortcutObject(IShellLinkW*, IShellItem*, LPWSTR*) = 0;
    virtual HRESULT STDMETHODCALLTYPE OfWindow(HWND, LPWSTR*, BOOL*, BOOL*, BOOL*) = 0;
};
static std::wstring JumpId(const Task& t, const std::wstring& lnk) {
    static const CLSID cls = {0x660B90C8, 0x73A9, 0x4B58, {0x8C, 0xAE, 0x35, 0x5B, 0x7F, 0x55, 0x34, 0x1B}};
    static const IID iid = {0xDE25675A, 0x72DE, 0x44B4, {0x93, 0x73, 0x05, 0x17, 0x04, 0x50, 0xC1, 0x40}};
    if (!lstrcmpiW(t.key.substr(t.key.find_last_of(L'\\') + 1).c_str(), L"explorer.exe")) return L"Microsoft.Windows.Explorer";
    std::wstring id = t.app;
    IAppResolver* r = nullptr;
    if (!id.empty() || FAILED(CoCreateInstance(cls, nullptr, CLSCTX_INPROC_SERVER, iid, (void**)&r))) return id;
    LPWSTR s = nullptr;
    BOOL a = FALSE, b = FALSE, c = FALSE;
    IShellItem* item = nullptr;
    if (t.hwnd) { if (!IsHungAppWindow(t.hwnd) && FAILED(r->OfWindow(t.hwnd, &s, &a, &b, &c))) s = nullptr; }
    else if (SUCCEEDED(SHCreateItemFromParsingName(lnk.c_str(), nullptr, __uuidof(IShellItem), (void**)&item))) {
        if (FAILED(r->OfShortcut(item, &s))) s = nullptr;
        item->Release();
    }
    if (s) { id = s; CoTaskMemFree(s); }
    r->Release();
    return id;
}

// ---------- itens ----------
struct JumpItem {
    enum Kind { HEADER, SEPARATOR, LINK, DOC } kind;
    std::wstring title, path;       // path: so em doc
    std::shared_ptr<IUnknown> link; // ishelllink, so em link
};
enum { JUMP_MAX = 10 }; // por categoria

static std::wstring LinkTitle(IUnknown* link) {
    std::wstring s;
    IPropertyStore* store;
    if (SUCCEEDED(link->QueryInterface(__uuidof(IPropertyStore), (void**)&store))) {
        const PROPERTYKEY title = {{0xF29F85E0, 0x4FF9, 0x1068, {0xAB, 0x91, 0x08, 0x00, 0x2B, 0x27, 0xB3, 0xD9}}, 2};
        PROPVARIANT v; PropVariantInit(&v);
        if (SUCCEEDED(store->GetValue(title, &v))) {
            if (v.vt == VT_LPWSTR && v.pwszVal) s = v.pwszVal;
            else if (v.vt == VT_BSTR && v.bstrVal) s = v.bstrVal;
        }
        PropVariantClear(&v);
        store->Release();
    }
    IShellLinkW* l;
    if (s.empty() && SUCCEEDED(link->QueryInterface(IID_IShellLinkW, (void**)&l))) {
        wchar_t buf[MAX_PATH] = L"";
        if (FAILED(l->GetDescription(buf, MAX_PATH)) || !*buf) {
            l->GetPath(buf, MAX_PATH, nullptr, 0);
            if (wchar_t* name = wcsrchr(buf, L'\\')) s = name + 1;
        } else s = buf;
        l->Release();
    }
    if (!s.empty() && s[0] == L'@') { // "@arquivo,-n": texto guardado numa dll
        typedef HRESULT (WINAPI *Indirect)(PCWSTR, PWSTR, UINT, void**);
        static Indirect load = (Indirect)(void*)GetProcAddress(LoadLibraryW(L"shlwapi.dll"), "SHLoadIndirectString");
        wchar_t buf[300] = L"";
        s = load && SUCCEEDED(load(s.c_str(), buf, 300, nullptr)) ? buf : L"";
    }
    return s;
}
static bool IsSeparator(IUnknown* link) { // linha divisoria que o programa pos entre as tarefas
    bool yes = false;
    IPropertyStore* store;
    if (FAILED(link->QueryInterface(__uuidof(IPropertyStore), (void**)&store))) return false;
    PROPVARIANT v; PropVariantInit(&v);
    if (SUCCEEDED(store->GetValue(AppProp(6), &v)) && v.vt == VT_BOOL) yes = v.boolVal != 0;
    PropVariantClear(&v);
    store->Release();
    return yes;
}
static void AddLink(std::vector<JumpItem>& out, IUnknown* link) {
    JumpItem i = {JumpItem::LINK, L"", L"", nullptr};
    if (IsSeparator(link)) i.kind = JumpItem::SEPARATOR;
    else if ((i.title = LinkTitle(link)).empty()) return;
    link->AddRef();
    i.link.reset(link, [](IUnknown* p) { p->Release(); });
    out.push_back(i);
}
static void AddCategory(std::vector<JumpItem>& out, const std::wstring& name, const std::vector<JumpItem>& items) {
    if (items.empty()) return;
    out.push_back({JumpItem::HEADER, name, L"", nullptr});
    out.insert(out.end(), items.begin(), items.end());
}

// arquivos recentes (ou mais usados) do programa, que o proprio windows registra
static void AddDocs(std::vector<JumpItem>& out, const std::wstring& id, bool frequent) {
    IApplicationDocumentLists* docs;
    if (FAILED(CoCreateInstance(CLSID_ApplicationDocumentLists, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IApplicationDocumentLists), (void**)&docs))) return;
    IObjectArray* list = nullptr;
    std::vector<JumpItem> items;
    if (SUCCEEDED(docs->SetAppID(id.c_str())) &&
        SUCCEEDED(docs->GetList(frequent ? ADLT_FREQUENT : ADLT_RECENT, JUMP_MAX, __uuidof(IObjectArray), (void**)&list)) && list) {
        UINT n = 0;
        list->GetCount(&n);
        for (UINT i = 0; i < n && i < JUMP_MAX; i++) {
            IUnknown* u = nullptr; IShellItem* item = nullptr;
            if (FAILED(list->GetAt(i, IID_IUnknown, (void**)&u)) || !u) continue;
            if (SUCCEEDED(u->QueryInterface(__uuidof(IShellItem), (void**)&item))) {
                PWSTR name = nullptr, path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &name)) && SUCCEEDED(item->GetDisplayName(SIGDN_DESKTOPABSOLUTEPARSING, &path)))
                    items.push_back({JumpItem::DOC, name, path, nullptr});
                CoTaskMemFree(name); CoTaskMemFree(path);
                item->Release();
            } else AddLink(items, u);
            u->Release();
        }
        list->Release();
    }
    docs->Release();
    AddCategory(out, T(frequent ? S_FREQUENT : S_RECENT), items);
}

// o nome do arquivo com a lista do programa e o crc-64 do id em maiusculas
static std::wstring ListFile(std::wstring id, const wchar_t* format) {
    CharUpperBuffW(&id[0], (DWORD)id.size());
    ULONGLONG crc = ~0ull;
    const BYTE* b = (const BYTE*)id.data();
    for (size_t i = 0; i < id.size() * sizeof(wchar_t); i++) {
        crc ^= b[i];
        for (int k = 0; k < 8; k++) crc = crc & 1 ? (crc >> 1) ^ 0x92C64265D32139A4ull : crc >> 1;
    }
    wchar_t name[24], path[MAX_PATH];
    swprintf(name, 24, format, crc);
    ExpandEnvironmentStringsW((std::wstring(L"%APPDATA%\\Microsoft\\Windows\\Recent\\CustomDestinations\\") + name + L".customDestinations-ms").c_str(), path, MAX_PATH);
    return path;
}
static IStream* OpenList(const std::wstring& id) { // copia na memoria: nao segura o arquivo do programa
    for (const wchar_t* format : {L"%llx", L"%016llx"}) {
        HANDLE f = CreateFileW(ListFile(id, format).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (f == INVALID_HANDLE_VALUE) continue;
        IStream* s = nullptr;
        DWORD size = GetFileSize(f, nullptr), got = 0;
        if (size >= 12 && size < (4u << 20))
            if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, size)) {
                BOOL ok = ReadFile(f, GlobalLock(mem), size, &got, nullptr);
                GlobalUnlock(mem);
                if (!ok || got != size || FAILED(CreateStreamOnHGlobal(mem, TRUE, &s))) { GlobalFree(mem); s = nullptr; }
            }
        CloseHandle(f);
        return s;
    }
    return nullptr;
}
static std::vector<JumpItem> JumpItems(const std::wstring& id) {
    std::vector<JumpItem> out;
    if (id.empty()) return out;
    IStream* s = OpenList(id);
    if (!s) { AddDocs(out, id, false); return out; } // sem lista propria: os recentes, como no windows
    auto read = [&](void* to, ULONG n) { ULONG got = 0; return SUCCEEDED(s->Read(to, n, &got)) && got == n; };
    // versao, numero de categorias, reservado; cada categoria: tipo, dados e uma marca no fim.
    // qualquer coisa fora do formato encerra a leitura e fica o que ja foi lido.
    DWORD head[3] = {};
    bool ok = read(head, sizeof head) && head[0] == 2;
    for (DWORD c = 0; ok && c < head[1] && c < 20; c++) {
        DWORD type = 0, count = 0, known = 0, mark = 0;
        std::wstring name = T(S_TASKS);
        if (!read(&type, 4)) break;
        if (type == 0) { // categoria do programa
            WORD len = 0;
            if (!read(&len, 2) || len > 300) break;
            name.assign(len, 0);
            if (len && !read(&name[0], len * sizeof(wchar_t))) break;
            ok = read(&count, 4);
        } else if (type == 1) { // 1: mais usados, 2: recentes (o windows preenche)
            ok = read(&known, 4);
            if (ok && (known == 1 || known == 2)) AddDocs(out, id, known == 1);
        } else if (type == 2) ok = read(&count, 4); // tarefas
        else break;
        std::vector<JumpItem> items;
        for (DWORD i = 0; ok && i < count; i++) {
            CLSID cls; IPersistStream* link = nullptr;
            ok = read(&cls, sizeof cls) && IsEqualCLSID(cls, CLSID_ShellLink) &&
                 SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IPersistStream, (void**)&link)) &&
                 SUCCEEDED(link->Load(s));
            if (ok && items.size() < JUMP_MAX) AddLink(items, link);
            if (link) link->Release();
        }
        AddCategory(out, name, items);
        ok = ok && read(&mark, 4) && mark == 0xBABFFBAB;
    }
    s->Release();
    return out;
}

// ---------- menu ----------
enum { JUMP_FIRST = 100 }; // id no menu do item 0
static void AppendJumpItems(HMENU menu, const std::vector<JumpItem>& items) {
    for (size_t i = 0; i < items.size(); i++) {
        const JumpItem& j = items[i];
        if (j.kind == JumpItem::SEPARATOR) { AppendMenuW(menu, MF_SEPARATOR, 0, nullptr); continue; }
        if (j.kind == JumpItem::HEADER && i) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        std::wstring text = j.title.size() > 60 ? j.title.substr(0, 59) + L"…" : j.title, shown;
        for (wchar_t c : text) { if (c == L'&') shown += c; shown += c < 32 ? L' ' : c; } // "&" sozinho viraria sublinhado
        AppendMenuW(menu, MF_STRING | (j.kind == JumpItem::HEADER ? MF_GRAYED : 0), j.kind == JumpItem::HEADER ? 0 : JUMP_FIRST + i, shown.c_str());
    }
    if (!items.empty()) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
}

// ---------- abrir ----------
struct JumpJob { IStream* link; std::wstring doc, exe, app; };
static bool OpenWithApp(IShellItem* item, const std::wstring& path, const std::wstring& app) { // app da store
    IEnumAssocHandlers* all = nullptr;
    size_t dot = path.find_last_of(L".\\");
    if (dot == std::wstring::npos || path[dot] != L'.' || FAILED(SHAssocEnumHandlers(path.c_str() + dot, ASSOC_FILTER_NONE, &all))) return false;
    bool done = false;
    IAssocHandler* h;
    while (!done && all->Next(1, &h, nullptr) == S_OK) {
        IObjectWithAppUserModelID* with; PWSTR id = nullptr; IDataObject* data;
        if (SUCCEEDED(h->QueryInterface(__uuidof(IObjectWithAppUserModelID), (void**)&with))) {
            if (SUCCEEDED(with->GetAppID(&id)) && id && !lstrcmpiW(id, app.c_str()) &&
                SUCCEEDED(item->BindToHandler(nullptr, BHID_DataObject, IID_IDataObject, (void**)&data))) {
                done = SUCCEEDED(h->Invoke(data));
                data->Release();
            }
            CoTaskMemFree(id);
            with->Release();
        }
        h->Release();
    }
    all->Release();
    return done;
}
static bool OpenDoc(const JumpJob& j) {
    IShellItem* item;
    if (FAILED(SHCreateItemFromParsingName(j.doc.c_str(), nullptr, __uuidof(IShellItem), (void**)&item))) return false; // apagado ou movido
    SFGAOF attr = 0;
    item->GetAttributes(SFGAO_FOLDER | SFGAO_STREAM, &attr);
    bool folder = (attr & SFGAO_FOLDER) && !(attr & SFGAO_STREAM); // um .zip tem os dois
    bool done = !folder && !j.app.empty() && OpenWithApp(item, j.doc, j.app);
    SHELLEXECUTEINFOW sei = {sizeof sei};
    sei.fMask = SEE_MASK_NOASYNC; sei.nShow = SW_SHOWNORMAL;
    std::wstring args = L"\"" + j.doc + L"\"";
    if (!done && !folder && !j.exe.empty()) { // com o programa do botao, que pode nao ser o padrao do arquivo
        sei.lpFile = j.exe.c_str(); sei.lpParameters = args.c_str();
        done = ShellExecuteExW(&sei);
    }
    PIDLIST_ABSOLUTE pidl = nullptr;
    if (!done && SUCCEEDED(SHGetIDListFromObject(item, &pidl))) {
        sei.fMask |= SEE_MASK_IDLIST; sei.lpIDList = pidl; sei.lpFile = sei.lpParameters = nullptr;
        done = ShellExecuteExW(&sei);
        CoTaskMemFree(pidl);
    }
    item->Release();
    return done;
}
static bool OpenLink(IStream* s) { // pelo menu do proprio atalho: vale para programas e apps da store
    bool done = false;
    IPersistStream* link = nullptr; IContextMenu* menu = nullptr;
    LARGE_INTEGER zero = {};
    s->Seek(zero, STREAM_SEEK_SET, nullptr);
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IPersistStream, (void**)&link)) &&
        SUCCEEDED(link->Load(s)) && SUCCEEDED(link->QueryInterface(IID_IContextMenu, (void**)&menu))) {
        HMENU popup = CreatePopupMenu();
        menu->QueryContextMenu(popup, 0, 1, 0x7FFF, CMF_DEFAULTONLY);
        UINT id = GetMenuDefaultItem(popup, FALSE, 0);
        CMINVOKECOMMANDINFO ci = {sizeof ci};
        ci.fMask = SEE_MASK_NOASYNC; // = cmic_mask_noasync: a thread nao pode terminar antes
        ci.lpVerb = MAKEINTRESOURCEA(id - 1); ci.nShow = SW_SHOWNORMAL;
        done = id != (UINT)-1 && SUCCEEDED(menu->InvokeCommand(&ci));
        DestroyMenu(popup);
    }
    if (menu) menu->Release();
    if (link) link->Release();
    return done;
}
static DWORD WINAPI JumpThread(LPVOID p) { // fora da thread da interface, como launchthread
    std::unique_ptr<JumpJob> j((JumpJob*)p);
    bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
    if (!(j->link ? OpenLink(j->link) : OpenDoc(*j))) MessageBeep(MB_ICONWARNING);
    if (j->link) j->link->Release();
    if (com) CoUninitialize();
    return 0;
}
static void OpenJumpItem(const JumpItem& item, const Task& t) {
    JumpJob* j = new JumpJob{nullptr, item.path, L"", t.app};
    if (item.kind == JumpItem::LINK) { // o objeto e desta thread: vai uma copia
        IPersistStream* link;
        if (SUCCEEDED(item.link->QueryInterface(IID_IPersistStream, (void**)&link))) {
            if (SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &j->link)) && FAILED(link->Save(j->link, FALSE))) { j->link->Release(); j->link = nullptr; }
            link->Release();
        }
        if (!j->link) { delete j; MessageBeep(MB_ICONWARNING); return; }
    } else if (t.app.empty() && t.key.size() > 4 && !lstrcmpiW(t.key.c_str() + t.key.size() - 4, L".exe")) j->exe = t.key;
    AllowSetForegroundWindow(ASFW_ANY); // a janela nova pode vir para a frente
    if (HANDLE h = CreateThread(nullptr, 0, JumpThread, j, 0, nullptr)) CloseHandle(h);
    else { if (j->link) j->link->Release(); delete j; }
    QueueRefresh(500);
}
