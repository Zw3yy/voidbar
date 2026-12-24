// textos da interface em cada idioma. incluido por voidbar.cpp.
//
// para adicionar um idioma:
//   1. acrescente uma linha em languages (nome no proprio idioma e o codigo lang_* do windows);
//   2. acrescente uma coluna, na mesma posicao, em cada linha de strings.
// se faltar uma coluna em alguma linha, o compilador avisa (numero errado de argumentos da macro).
// os textos ficam no proprio .exe: nao ha arquivo para carregar nem memoria extra.

#define LANGUAGES(X)                       \
    X(L"Português", LANG_PORTUGUESE)       \
    X(L"English", LANG_ENGLISH)            \
    X(L"Español", LANG_SPANISH)

//  id                 portugues (brasil)                         english                                   espanol
#define STRINGS(X) \
    X(S_PAUSE,          L"Pausar",                                L"Pause",                                 L"Pausar") \
    X(S_RESUME,         L"Ligar",                                 L"Resume",                                L"Reanudar") \
    X(S_WIDGETS,        L"Widgets",                               L"Widgets",                               L"Widgets") \
    X(S_SETTINGS,       L"Configurações",                         L"Settings",                              L"Configuración") \
    X(S_TASKMGR,        L"Gerenciador de Tarefas",                L"Task Manager",                          L"Administrador de tareas") \
    X(S_EXIT,           L"Sair",                                  L"Exit",                                  L"Salir") \
    X(S_TIP_ON,         L"VoidBar: ligada",                       L"VoidBar: on",                           L"VoidBar: activa") \
    X(S_TIP_OFF,        L"VoidBar: pausada",                      L"VoidBar: paused",                       L"VoidBar: en pausa") \
    X(S_NEW_WINDOW,     L"Nova janela",                           L"New window",                            L"Nueva ventana") \
    X(S_PIN,            L"Fixar na barra",                        L"Pin to bar",                            L"Anclar a la barra") \
    X(S_UNPIN,          L"Desafixar",                             L"Unpin",                                 L"Desanclar") \
    X(S_CLOSE,          L"Fechar",                                L"Close",                                 L"Cerrar") \
    X(S_CLOSE_ALL,      L"Fechar todas",                          L"Close all",                             L"Cerrar todas") \
    X(S_TASKS,          L"Tarefas",                               L"Tasks",                                 L"Tareas") \
    X(S_RECENT,         L"Recentes",                              L"Recent",                                L"Recientes") \
    X(S_FREQUENT,       L"Mais usados",                           L"Frequent",                              L"Frecuentes") \
    X(S_OLD_RUNNING,   L"O BarraWidgets antigo (barra.exe) ainda está aberto. Feche-o e abra o VoidBar de novo.", \
                        L"The old BarraWidgets (barra.exe) is still open. Close it and open VoidBar again.", \
                        L"El antiguo BarraWidgets (barra.exe) sigue abierto. Ciérralo y vuelve a abrir VoidBar.") \
    X(S_SETTINGS_TITLE, L"Configurações do VoidBar",              L"VoidBar settings",                      L"Configuración de VoidBar") \
    X(S_TAB_LOOK,       L"Aparência",                             L"Appearance",                            L"Apariencia") \
    X(S_TAB_GENERAL,    L"Geral",                                 L"General",                               L"General") \
    X(S_TAB_HELP,       L"Ajuda",                                 L"Help",                                  L"Ayuda") \
    X(S_LABELS,         L"Rótulos das janelas",                   L"Window labels",                         L"Nombres de las ventanas") \
    X(S_ANIM,           L"Animações",                             L"Animations",                            L"Animaciones") \
    X(S_GLASS,          L"Transparência",                         L"Transparency",                          L"Transparencia") \
    X(S_GLASS_DESK,     L"Transparente só na área de trabalho",   L"Transparent only on the desktop",       L"Transparente solo en el escritorio") \
    X(S_POSITION,       L"Posição",                               L"Position",                              L"Posición") \
    X(S_TOP,            L"Topo",                                  L"Top",                                   L"Arriba") \
    X(S_BOTTOM,         L"Rodapé",                                L"Bottom",                                L"Abajo") \
    X(S_SIZE,           L"Tamanho",                               L"Size",                                  L"Tamaño") \
    X(S_SMALL,          L"Pequena",                               L"Small",                                 L"Pequeña") \
    X(S_MEDIUM,         L"Média",                                 L"Medium",                                L"Mediana") \
    X(S_LARGE,          L"Grande",                                L"Large",                                 L"Grande") \
    X(S_BLUR,           L"Desfoque",                              L"Blur",                                  L"Desenfoque") \
    X(S_NONE,           L"Nenhum",                                L"None",                                  L"Ninguno") \
    X(S_SOFT,           L"Suave",                                 L"Soft",                                  L"Suave") \
    X(S_STRONG,         L"Forte",                                 L"Strong",                                L"Fuerte") \
    X(S_OPACITY,        L"Opacidade",                             L"Opacity",                               L"Opacidad") \
    X(S_LOW,            L"Baixa",                                 L"Low",                                   L"Baja") \
    X(S_MID,            L"Média",                                 L"Medium",                                L"Media") \
    X(S_HIGH,           L"Alta",                                  L"High",                                  L"Alta") \
    X(S_COLOR,          L"Cor",                                   L"Color",                                 L"Color") \
    X(S_PICK,           L"Escolher...",                           L"Choose...",                             L"Elegir...") \
    X(S_DEFAULT,        L"Padrão",                                L"Default",                               L"Predeterminado") \
    X(S_AUTOSTART,      L"Iniciar com o Windows",                 L"Start with Windows",                    L"Iniciar con Windows") \
    X(S_PER_MONITOR,    L"Cada monitor só com as suas janelas",   L"Each monitor shows only its windows",   L"Cada monitor solo con sus ventanas") \
    X(S_LANGUAGE,       L"Idioma",                                L"Language",                              L"Idioma") \
    X(S_LANG_AUTO,      L"Automático",                            L"Automatic",                             L"Automático") \
    X(S_HELP_0,         L"Bem-vindo! Alguns atalhos úteis:",      L"Welcome! A few useful shortcuts:",      L"¡Bienvenido! Algunos atajos útiles:") \
    X(S_HELP_1,         L"Ctrl+Alt+B: pausar ou ligar a barra",   L"Ctrl+Alt+B: pause or resume the bar",   L"Ctrl+Alt+B: pausar o reanudar la barra") \
    X(S_HELP_2,         L"Botão do meio num programa: nova janela", L"Middle-click a program: new window",  L"Clic central en un programa: nueva ventana") \
    X(S_HELP_3,         L"Botão direito num programa: fixar ou fechar", L"Right-click a program: pin or close", L"Clic derecho en un programa: anclar o cerrar") \
    X(S_HELP_4,         L"Botão direito na barra: configurações e sair", L"Right-click the bar: settings and exit", L"Clic derecho en la barra: configuración y salir") \
    X(S_HELP_5,         L"Arraste para reorganizar ícones e widgets", L"Drag to reorder icons and widgets", L"Arrastra para reordenar iconos y widgets") \
    X(S_HELP_6,         L"Role sobre o volume para ajustar o som", L"Scroll over the volume to change it",  L"Desplaza sobre el volumen para ajustarlo") \
    X(S_HELP_7,         L"Clique no nome da música para ver a letra", L"Click the song name to see the lyrics", L"Haz clic en la canción para ver la letra") \
    X(S_GOT_IT,         L"Entendi",                               L"Got it",                                L"Entendido") \
    X(S_W_CPU,          L"CPU (uso do processador)",              L"CPU (processor usage)",                 L"CPU (uso del procesador)") \
    X(S_W_RAM,          L"RAM (uso da memória)",                  L"RAM (memory usage)",                    L"RAM (uso de la memoria)") \
    X(S_W_VOL,          L"Volume",                                L"Volume",                                L"Volumen") \
    X(S_W_SW,           L"Cronômetro",                            L"Stopwatch",                             L"Cronómetro") \
    X(S_W_TIMER,        L"Timer",                                 L"Timer",                                 L"Temporizador") \
    X(S_W_ALARM,        L"Alarme",                                L"Alarm",                                 L"Alarma") \
    X(S_W_MEDIA,        L"Mídia: Spotify, YouTube e outros (aparece quando toca)", \
                        L"Media: Spotify, YouTube and more (shows while playing)", \
                        L"Multimedia: Spotify, YouTube y más (aparece al reproducir)") \
    X(S_W_BAT,          L"Bateria (só em aparelhos com bateria)", L"Battery (only on devices with one)",    L"Batería (solo en equipos con batería)") \
    X(S_W_NET,          L"Rede (velocidade de download e upload)", L"Network (download and upload speed)",  L"Red (velocidad de descarga y subida)") \
    X(S_BAT_CHARGING,   L"carregando",                            L"charging",                              L"cargando") \
    X(S_BAT_PLUGGED,    L"na tomada",                             L"plugged in",                            L"conectada") \
    X(S_BAT_USING,      L"usando a bateria",                      L"on battery",                            L"usando la batería") \
    X(S_BAT_LEFT,       L" restantes",                            L" left",                                 L" restantes") \
    X(S_POWER_SET,      L"Configurações de energia",              L"Power settings",                        L"Configuración de energía") \
    X(S_NET_NONE,       L"Sem rede",                              L"Offline",                               L"Sin red") \
    X(S_NET_SET,        L"Configurações de rede",                 L"Network settings",                      L"Configuración de red") \
    X(S_MUTE,          L"Mudo",                                  L"Mute",                                  L"Silenciar") \
    X(S_UNMUTE,         L"Ativar",                                L"Unmute",                                L"Activar") \
    X(S_START,          L"Iniciar",                               L"Start",                                 L"Iniciar") \
    X(S_RESET,          L"Zerar",                                 L"Reset",                                 L"Reiniciar") \
    X(S_TURN_ON,        L"Ligar",                                 L"Turn on",                               L"Activar") \
    X(S_TURN_OFF,       L"Desligar",                              L"Turn off",                              L"Desactivar") \
    X(S_ALARM_ON,       L"  (ligado)",                            L"  (on)",                                L"  (activada)") \
    X(S_ALARM_OFF,      L"  (desligado)",                         L"  (off)",                               L"  (desactivada)") \
    X(S_LAST_60,        L"  (últimos 60 s)",                      L"  (last 60 s)",                         L"  (últimos 60 s)") \
    X(S_TOP_APPS,       L"Programas que mais usam",               L"Top programs",                          L"Programas que más usan") \
    X(S_MEASURING,      L"Medindo...",                            L"Measuring...",                          L"Midiendo...") \
    X(S_NO_ICONS,       L"Nenhum ícone",                          L"No icons",                              L"Sin iconos") \
    X(S_LYR_FETCHING,   L"Buscando a letra...",                   L"Looking for the lyrics...",             L"Buscando la letra...") \
    X(S_LYR_INSTR,      L"Música instrumental",                   L"Instrumental track",                    L"Canción instrumental") \
    X(S_LYR_NOTFOUND,   L"Letra não encontrada",                  L"Lyrics not found",                      L"Letra no encontrada") \
    X(S_LYR_ERROR,      L"Sem conexão com o LRCLIB",              L"Can't reach LRCLIB",                    L"Sin conexión con LRCLIB") \
    X(S_LYR_OFF,        L"Letras online desligadas (Configurações)", L"Online lyrics are off (Settings)",     L"Letras en línea desactivadas (Configuración)") \
    X(S_LYR_ONLINE,     L"Buscar letras de músicas online (LRCLIB)", L"Find song lyrics online (LRCLIB)",     L"Buscar letras de canciones en línea (LRCLIB)")

#define LANG_ID(id, ...) id,
enum StringId { STRINGS(LANG_ID) STRING_COUNT };
#undef LANG_ID
#define LANG_ROW(id, ...) {__VA_ARGS__},
#define LANG_NAME(name, code) name,
#define LANG_CODE(name, code) code,
static const wchar_t* const g_langNames[] = {LANGUAGES(LANG_NAME)};
static const WORD g_langCodes[] = {LANGUAGES(LANG_CODE)};
enum { LANG_COUNT = sizeof g_langNames / sizeof *g_langNames };
static const wchar_t* const g_strings[STRING_COUNT][LANG_COUNT] = {STRINGS(LANG_ROW)};
#undef LANG_ROW
#undef LANG_NAME
#undef LANG_CODE

static int g_lang;        // idioma em uso (indice em languages)
static int g_langChoice;  // 0 = o do windows; 1.. = languages escolhido nas configuracoes
static const wchar_t* T(StringId id) { return g_strings[id][g_lang]; }

static void SetLanguage(int choice) {
    g_langChoice = choice >= 0 && choice <= LANG_COUNT ? choice : 0;
    if (g_langChoice) { g_lang = g_langChoice - 1; return; }
    WORD primary = PRIMARYLANGID(GetUserDefaultUILanguage());
    g_lang = 0;
    for (int i = 0; i < LANG_COUNT; i++) if (g_langCodes[i] == LANG_ENGLISH) g_lang = i; // se o do windows nao estiver na lista
    for (int i = 0; i < LANG_COUNT; i++) if (g_langCodes[i] == primary) g_lang = i;
}
