#include "ui_i18n.h"
#include "app_state.h"

static const char *const k_strings[STR_COUNT][LANG_COUNT] = {
    /* STR_LANG_NAME_* */
    [STR_LANG_NAME_ES] = { "Español",   "Español",   "Español" },
    [STR_LANG_NAME_EN] = { "English",   "English",   "English" },
    [STR_LANG_NAME_PT] = { "Português", "Português", "Português" },

    /* Shell: Left Rail & Top Tabs */
    [STR_NAV_SEARCH]      = { "BUSCAR",         "SEARCH",        "BUSCAR" },
    [STR_NAV_HOME]        = { "INICIO",         "HOME",          "INÍCIO" },
    [STR_NAV_LIBRARY]     = { "BIBLIOTECA",     "LIBRARY",       "BIBLIOTECA" },
    [STR_NAV_PLAYLISTS]   = { "PLAYLISTS",      "PLAYLISTS",     "PLAYLISTS" },
    [STR_NAV_INSTANCES]   = { "INSTANCIAS",     "INSTANCES",     "INSTÂNCIAS" },
    [STR_NAV_SETTINGS]    = { "AJUSTES",        "SETTINGS",      "CONFIGURAÇÕES" },
    [STR_TAB_ALL]         = { "TODO",           "ALL",           "TUDO" },
    [STR_TAB_ALBUMS]      = { "ÁLBUMES",        "ALBUMS",        "ÁLBUNS" },
    [STR_TAB_ARTISTS]     = { "ARTISTAS",       "ARTISTS",       "ARTISTAS" },
    [STR_TAB_PLAYLISTS]   = { "PLAYLISTS",      "PLAYLISTS",     "PLAYLISTS" },
    [STR_TAB_TRACKS]      = { "PISTAS",         "TRACKS",        "FAIXAS" },
    [STR_RAIL_OPEN_HINT]  = { "D-PAD > ABRIR",  "D-PAD > OPEN",  "D-PAD > ABRIR" },
    [STR_RAIL_CLOSE_HINT] = { "D-PAD > CERRAR", "D-PAD > CLOSE", "D-PAD > FECHAR" },

    /* Settings Sub-Tabs */
    [STR_SET_TAB_APPEARANCE] = { "APARIENCIA",  "APPEARANCE",      "APARÊNCIA" },
    [STR_SET_TAB_NET_AUDIO]  = { "RED Y AUDIO", "NETWORK & AUDIO", "REDE E ÁUDIO" },
    [STR_SET_TAB_SYSTEM]     = { "SISTEMA",     "SYSTEM",          "SISTEMA" },

    /* Splash, Volume Toast & Global Shell */
    [STR_SPLASH_PROMPT]      = { "Pulsa cualquier botón para iniciar...", "Press any button to start...", "Pressione qualquer botão para iniciar..." },
    [STR_SCREEN_UNAVAILABLE] = { "Pantalla no disponible",                "Screen unavailable",          "Tela indisponível" },
    [STR_EXITING_XMB]        = { "SALIENDO AL XMB...",                    "EXITING TO XMB...",           "SAINDO PARA O XMB..." },
    [STR_VOL_TOAST_LABEL]    = { "VOLUMEN",                               "VOLUME",                      "VOLUME" },
    [STR_VOL_MUTED]          = { "SILENCIADO",                            "MUTED",                       "MUDO" },

    /* Tab Headings & Common Track Fallbacks */
    [STR_HEADING_TRACKS]    = { "PISTAS DISPONIBLES //",    "AVAILABLE TRACKS //",    "FAIXAS DISPONÍVEIS //" },
    [STR_HEADING_ALBUMS]    = { "ÁLBUMES DISPONIBLES //",   "AVAILABLE ALBUMS //",    "ÁLBUNS DISPONÍVEIS //" },
    [STR_HEADING_ARTISTS]   = { "ARTISTAS DISPONIBLES //",  "AVAILABLE ARTISTS //",   "ARTISTAS DISPONÍVEIS //" },
    [STR_HEADING_PLAYLISTS] = { "PLAYLISTS DISPONIBLES //", "AVAILABLE PLAYLISTS //", "PLAYLISTS DISPONÍVEIS //" },
    [STR_UNTITLED]          = { "Sin título",               "Untitled",               "Sem título" },
    [STR_UNKNOWN_ARTIST]    = { "Desconocido",              "Unknown",                "Desconhecido" },
    [STR_ARTIST_TAG]        = { "Artista",                  "Artist",                 "Artista" },

    /* Audio Engine Status / Errors */
    [STR_AUDIO_INVALID_ID]      = { "ID de pista inválido",             "Invalid track ID",               "ID de faixa inválido" },
    [STR_AUDIO_ERR_404]         = { "Pista no disponible (404)",        "Track unavailable (404)",        "Faixa indisponível (404)" },
    [STR_AUDIO_ERR_403]         = { "Acceso restringido (403)",         "Access restricted (403)",        "Acesso restrito (403)" },
    [STR_AUDIO_ERR_410]         = { "Pista retirada (410)",             "Track removed (410)",            "Faixa removida (410)" },
    [STR_AUDIO_NO_NET]          = { "Sin conexión de red",              "No network connection",          "Sem conexão de rede" },
    [STR_AUDIO_CONN_ERR]        = { "Error de conexión",                "Connection error",               "Erro de conexão" },
    [STR_AUDIO_CONN_LOST]       = { "Conexión perdida tras reintentos", "Connection lost after retries",  "Conexão perdida após tentativas" },
    [STR_AUDIO_NO_RESUME]       = { "Servidor no soporta reanudación",  "Server does not support resume", "Servidor não suporta retomada" },
    [STR_AUDIO_RESUME_HTTP_FMT] = { "Error HTTP %d al reanudar",        "HTTP %d error on resume",        "Erro HTTP %d ao retomar" },
    [STR_AUDIO_INVALID_FLAC]    = { "Formato FLAC inválido",            "Invalid FLAC format",            "Formato FLAC inválido" },
    [STR_AUDIO_UNSUP_FMT]       = { "Formato %uHz/%uch no soportado",   "Unsupported %uHz/%uch format",   "Formato %uHz/%uch não suportado" },
    [STR_AUDIO_CONNECTING]      = { "Conectando...",                    "Connecting...",                  "Conectando..." },

    /* Home */
    [STR_HOME_FEATURED]         = { "DESTACADO //",                     "FEATURED //",                 "DESTAQUE //" },
    [STR_HOME_BADGE_PLAYING]    = { "[ EN REPRODUCCIÓN ]",              "[ PLAYING ]",                 "[ REPRODUZINDO ]" },
    [STR_HOME_BADGE_READY]      = { "[ LISTO // FLAC ]",                "[ READY // FLAC ]",           "[ PRONTO // FLAC ]" },
    [STR_HOME_DEFAULT_ARTIST]   = { "Audio de Alta Resolución PS3",     "PS3 High Resolution Audio",   "Áudio de Alta Resolução PS3" },
    [STR_HOME_DEFAULT_ALBUM]    = { "Streaming Lossless FLAC",          "Lossless FLAC Streamer",      "Streaming Lossless FLAC" },
    [STR_HOME_EMPTY_TITLE]      = { "[ ! ] NO HAY ELEMENTOS EN ESTA PESTAÑA", "NO ITEMS IN THIS TAB",  "SEM ITENS NESTA ABA" },
    [STR_HOME_EMPTY_SUB_PREFIX] = { "Cambia de pestaña con",            "Switch tabs with",            "Troque de aba com" },
    [STR_HOME_EMPTY_SUB_MID]    = { "o ve a BUSCAR para explorar.",     "or open SEARCH to browse.",   "ou abra BUSCAR para explorar." },
    [STR_HOME_HINT_PLAY]        = { "REPRODUCIR / PAUSA",               "PLAY / PAUSE",                "TOCAR / PAUSA" },
    [STR_HOME_HINT_TABS]        = { "PESTAÑAS",                         "TABS",                        "ABAS" },
    [STR_HOME_HINT_VIZ]         = { "VISUALIZADOR",                     "VISUALIZER",                  "VISUALIZADOR" },
    [STR_HOME_HINT_QUEUE]       = { "COLA",                             "QUEUE",                       "FILA" },

    /* Library / Playlists / Instances */
    [STR_LIB_HEADER_PREFIX]     = { "BIBLIOTECA //",                    "LIBRARY //",                  "BIBLIOTECA //" },
    [STR_LIB_EMPTY_TITLE]       = { "NO HAY ELEMENTOS EN ESTA PESTAÑA DE BIBLIOTECA", "NO ITEMS IN THIS LIBRARY TAB", "SEM ITENS NESTA ABA DA BIBLIOTECA" },
    [STR_LIB_EMPTY_SUB]         = { "Explora en BUSCAR o cambia de pestaña:", "Browse in SEARCH or switch tabs:", "Explore em BUSCAR ou troque de aba:" },
    [STR_PLAYLISTS_HEADER]      = { "PLAYLISTS //",                     "PLAYLISTS //",                "PLAYLISTS //" },
    [STR_PLAYLISTS_EMPTY_TITLE] = { "NO HAY PLAYLISTS GUARDADAS",       "NO SAVED PLAYLISTS",          "NENHUMA PLAYLIST SALVA" },
    [STR_PLAYLISTS_EMPTY_SUB]   = { "Crea y sincroniza listas desde la API de Monochrome.", "Create and sync playlists via the Monochrome API.", "Crie e sincronize playlists pela API do Monochrome." },
    [STR_INSTANCES_HEADER]      = { "INSTANCIAS //",                    "INSTANCES //",                "INSTÂNCIAS //" },
    [STR_INSTANCES_ACTIVE]      = { "NODOS MONOCHROME ACTIVOS",         "ACTIVE MONOCHROME NODES",     "NÓS MONOCHROME ATIVOS" },
    [STR_INSTANCES_NODE_DESC]   = { "apiv2.monochrome.st [ONLINE - STREAMING FLAC]", "apiv2.monochrome.st [ONLINE - FLAC STREAMING]", "apiv2.monochrome.st [ONLINE - STREAMING FLAC]" },
    [STR_HINT_NAVIGATE]         = { "D-PAD NAVEGAR",                    "D-PAD NAVIGATE",              "D-PAD NAVEGAR" },
    [STR_HINT_OPEN_PLAY]        = { "ABRIR / REPRODUCIR",               "OPEN / PLAY",                 "ABRIR / TOCAR" },
    [STR_HINT_PLAY]             = { "REPRODUCIR",                       "PLAY",                        "TOCAR" },
    [STR_HINT_TABS]             = { "PESTAÑAS",                         "TABS",                        "ABAS" },

    /* Search */
    [STR_SEARCH_HEADER]              = { "BÚSQUEDA //",                                  "SEARCH //",                                  "BUSCA //" },
    [STR_SEARCH_404_HINT]            = { "Pista no disponible (404) - selecciona otra",  "Track unavailable (404) - pick another",     "Faixa indisponível (404) - escolha outra" },
    [STR_SEARCH_PLACEHOLDER]         = { "> Escribe un término y pulsa START para buscar...", "> Type a query and press START to search...", "> Digite um termo e pressione START para buscar..." },
    [STR_SEARCH_BTN_SPACE]           = { "ESPACIO",                                      "SPACE",                                      "ESPAÇO" },
    [STR_SEARCH_BTN_DEL]             = { "BORRAR",                                       "DELETE",                                     "APAGAR" },
    [STR_SEARCH_BTN_CLEAR]           = { "LIMPIAR",                                      "CLEAR",                                      "LIMPAR" },
    [STR_SEARCH_BTN_SEARCH]          = { "BUSCAR",                                       "SEARCH",                                     "BUSCAR" },
    [STR_SEARCH_LEG_MOVE]            = { "D-PAD MOVER",                                  "D-PAD MOVE",                                 "D-PAD MOVER" },
    [STR_SEARCH_LEG_TYPE]            = { "ESCRIBIR",                                     "TYPE",                                       "DIGITAR" },
    [STR_SEARCH_LEG_SEARCH]          = { "BUSCAR",                                       "SEARCH",                                     "BUSCAR" },
    [STR_SEARCH_LEG_DEL]             = { "BORRAR",                                       "DELETE",                                     "APAGAR" },
    [STR_SEARCH_LEG_SPACE]           = { "ESPACIO",                                      "SPACE",                                      "ESPAÇO" },
    [STR_SEARCH_LEG_CLEAR]           = { "LIMPIAR",                                      "CLEAR",                                      "LIMPAR" },
    [STR_SEARCH_LEG_MENU]            = { "MENÚ",                                         "MENU",                                       "MENU" },
    [STR_SEARCH_BUSY]                = { "CONSULTANDO CATÁLOGO EN TIEMPO REAL...",       "QUERYING CATALOG IN REAL TIME...",           "CONSULTANDO CATÁLOGO EM TEMPO REAL..." },
    [STR_SEARCH_ERR_TITLE]           = { "ERROR DE CONEXIÓN CON EL SERVIDOR DE AUDIO",   "CONNECTION ERROR TO AUDIO SERVER",           "ERRO DE CONEXÃO COM O SERVIDOR DE ÁUDIO" },
    [STR_SEARCH_ERR_SUB]             = { "Verifica tu conexión o pulsa START para reintentar.", "Check your connection or press START to retry.", "Verifique sua conexão ou pressione START para tentar novamente." },
    [STR_SEARCH_ALBUM_HDR_FMT]       = { "ÁLBUM: %s  (VOLVER A ÁLBUMES)",                "ALBUM: %s  (BACK TO ALBUMS)",                "ÁLBUM: %s  (VOLTAR AOS ÁLBUNS)" },
    [STR_SEARCH_NO_ALBUM_TRACKS]     = { "Sin pistas en este álbum",                     "No tracks in this album",                    "Sem faixas neste álbum" },
    [STR_SEARCH_NO_ALBUMS]           = { "Sin álbumes para esta búsqueda",               "No albums for this search",                  "Sem álbuns para esta busca" },
    [STR_SEARCH_NO_ARTISTS]          = { "Sin artistas para esta búsqueda",              "No artists for this search",                 "Sem artistas para esta busca" },
    [STR_SEARCH_NO_PLAYLISTS]        = { "Sin playlists para esta búsqueda",             "No playlists for this search",               "Sem playlists para esta busca" },
    [STR_SEARCH_NO_RESULTS_FMT]      = { "NO SE ENCONTRARON PISTAS PARA \"%s\"",         "NO TRACKS FOUND FOR \"%s\"",                 "NENHUMA FAIXA ENCONTRADA PARA \"%s\"" },
    [STR_SEARCH_PROMPT_START]        = { "Escribe un término y pulsa START para buscar música.", "Type a query and press START to search music.", "Digite um termo e pressione START para buscar músicas." },
    [STR_SEARCH_SUB_EXPLORE]         = { "Explora millones de canciones en alta calidad.", "Explore millions of songs in high quality.", "Explore milhões de músicas em alta qualidade." },
    [STR_SEARCH_PLAYLIST_TRACKS_FMT] = { "%s (%u pistas)",                               "%s (%u tracks)",                             "%s (%u faixas)" },

    /* Queue & Repeat Modes */
    [STR_QUEUE_HEADER]      = { "COLA DE REPRODUCCIÓN //",       "PLAYBACK QUEUE //",       "FILA DE REPRODUÇÃO //" },
    [STR_QUEUE_COUNT_ZERO]  = { "0 pistas en lista",             "0 tracks in queue",       "0 faixas na fila" },
    [STR_QUEUE_COUNT_FMT]   = { "%u pistas preparadas",          "%u tracks queued",        "%u faixas na fila" },
    [STR_QUEUE_EMPTY_TITLE] = { "[ COLA DE REPRODUCCIÓN VACÍA ]","[ PLAYBACK QUEUE EMPTY ]","[ FILA DE REPRODUÇÃO VAZIA ]" },
    [STR_QUEUE_EMPTY_SUB1]  = { "No hay pistas en la cola de reproducción.", "There are no tracks in the playback queue.", "Não há faixas na fila de reprodução." },
    [STR_QUEUE_EMPTY_SUB2]  = { "Agrega pistas desde Inicio o Búsqueda.", "Add tracks from Home or Search.", "Adicione faixas a partir de Início ou Busca." },
    [STR_QUEUE_HINT_PLAY]   = { "REPRODUCIR",  "PLAY",        "TOCAR" },
    [STR_QUEUE_HINT_REMOVE] = { "QUITAR",      "REMOVE",      "REMOVER" },
    [STR_QUEUE_HINT_CLEAR]  = { "VACIAR",      "CLEAR",       "LIMPAR" },
    [STR_QUEUE_HINT_REPEAT] = { "REPETIR",     "REPEAT",      "REPETIR" },
    [STR_QUEUE_HINT_CLOSE]  = { "CERRAR",      "CLOSE",       "FECHAR" },
    [STR_REPEAT_OFF]        = { "REPETIR: OFF",   "REPEAT: OFF", "REPETIR: OFF" },
    [STR_REPEAT_ALL]        = { "REPETIR: TODOS", "REPEAT: ALL", "REPETIR: TODOS" },
    [STR_REPEAT_ONE]        = { "REPETIR: UNO",   "REPEAT: ONE", "REPETIR: UM" },

    /* Player Dock & Visualizer */
    [STR_DOCK_NONE_SELECTED] = { "Ningún tema seleccionado",          "No track selected",           "Nenhuma faixa selecionada" },
    [STR_DOCK_PRESS_TO_PLAY] = { "Selecciona un tema para reproducir", "Select a track to play",     "Selecione uma faixa para tocar" },
    [STR_VIZ_NO_PLAYBACK]    = { "Sin reproducción",                   "Nothing playing",             "Nada reproduzindo" },
    [STR_VIZ_TRACK_FMT]      = { "PISTA %02u / %02u",                  "TRACK %02u / %02u",           "FAIXA %02u / %02u" },
    [STR_VIZ_TIME_FMT]       = { "TIEMPO: %02u:%02u / %02u:%02u",      "TIME: %02u:%02u / %02u:%02u", "TEMPO: %02u:%02u / %02u:%02u" },
    [STR_VIZ_CTRL_PREV_NEXT] = { "ANT/SIG",                            "PREV/NEXT",                   "ANT/PRÓX" },
    [STR_VIZ_CTRL_SEEK]      = { "AVANCE",                             "SEEK",                        "AVANÇAR" },
    [STR_VIZ_CTRL_PLAY]      = { "PLAY/PAUSA",                         "PLAY/PAUSE",                  "TOCAR/PAUSA" },
    [STR_VIZ_CTRL_QUEUE]     = { "COLA",                               "QUEUE",                       "FILA" },
    [STR_VIZ_CTRL_CLOSE]     = { "CERRAR",                             "CLOSE",                       "FECHAR" },

    /* Settings */
    [STR_SET_HEADER]          = { "AJUSTES //",                                          "SETTINGS //",                           "CONFIGURAÇÕES //" },
    [STR_SET_LANGUAGE]        = { "Idioma",                                              "Language",                              "Idioma" },
    [STR_SET_BG_THEME]        = { "Fondo de Interfaz",                                   "Interface Background",                  "Fundo da Interface" },
    [STR_SET_ACCENT_COLOR]    = { "Color de Resaltado",                                  "Highlight Color",                       "Cor de Destaque" },
    [STR_SET_FONT_SIZE]       = { "Tamaño de Fuente",                                    "Font Size",                             "Tamanho da Fonte" },
    [STR_SET_SAFE_AREA]       = { "Escalado de Zona Segura",                             "Safe Area Scaling",                     "Escala da Área Segura" },
    [STR_SET_HTTP_TIMEOUT]    = { "Timeout de Red (HTTP)",                               "Network Timeout (HTTP)",                "Timeout de Rede (HTTP)" },
    [STR_SET_RESET_SAFE_AREA] = { "Restablecer Zona Segura al 100% (Pantalla Completa)", "Reset Safe Area to 100% (Full Screen)", "Redefinir Área Segura para 100% (Tela Cheia)" },
    [STR_SET_VISUALIZER]      = { "Visualizador de Reproducción",                        "Playback Visualizer",                   "Visualizador de Reprodução" },

    /* Background Themes */
    [STR_BG_FRACTURE] = { "Fractura HUD",  "Fracture HUD",  "Fratura HUD" },
    [STR_BG_MATTE]    = { "Planos Mate",   "Matte Slabs",   "Planos Foscos" },
    [STR_BG_CHROME]   = { "Cromo Líquido", "Liquid Chrome", "Cromo Líquido" },
    [STR_BG_BLACK]    = { "Negro Puro",    "Pure Black",    "Preto Puro" },

    /* Visualizer Presets */
    [STR_VIZ_BARS]   = { "Espectro 32 Barras",        "32-Band Spectrum",        "Espectro 32 Barras" },
    [STR_VIZ_TOPO]   = { "Malla Topográfica 3D",      "3D Topographic Mesh",     "Malha Topográfica 3D" },
    [STR_VIZ_RADIAL] = { "Anillo Radial Frecuencia",  "Radial Frequency Ring",   "Anel Radial de Frequência" },
    [STR_VIZ_OSC]    = { "Osciloscopio Vib-Ribbon",   "Vib-Ribbon Oscilloscope", "Osciloscópio Vib-Ribbon" },

    /* Accent Names */
    [STR_ACCENT_0]  = { "Blanco Puro",     "Pure White",     "Branco Puro" },
    [STR_ACCENT_1]  = { "Plata Cromada",   "Chrome Silver",  "Prata Cromada" },
    [STR_ACCENT_2]  = { "Rojo Carmesí",    "Crimson Red",    "Vermelho Carmesim" },
    [STR_ACCENT_3]  = { "Coral",           "Coral",          "Coral" },
    [STR_ACCENT_4]  = { "Naranja Ámbar",   "Amber Orange",   "Laranja Âmbar" },
    [STR_ACCENT_5]  = { "Oro Viejo",       "Old Gold",       "Ouro Velho" },
    [STR_ACCENT_6]  = { "Amarillo Lima",   "Lime Yellow",    "Amarelo Lima" },
    [STR_ACCENT_7]  = { "Menta",           "Mint",           "Menta" },
    [STR_ACCENT_8]  = { "Verde Esmeralda", "Emerald Green",  "Verde Esmeralda" },
    [STR_ACCENT_9]  = { "Turquesa",        "Turquoise",      "Turquesa" },
    [STR_ACCENT_10] = { "Cian Eléctrico",  "Electric Cyan",  "Ciano Elétrico" },
    [STR_ACCENT_11] = { "Azul Cobalto",    "Cobalt Blue",    "Azul Cobalto" },
    [STR_ACCENT_12] = { "Índigo Suave",    "Soft Indigo",    "Índigo Suave" },
    [STR_ACCENT_13] = { "Morado Profundo", "Deep Purple",    "Roxo Profundo" },
    [STR_ACCENT_14] = { "Lavanda",         "Lavender",       "Lavanda" },
    [STR_ACCENT_15] = { "Magenta Neón",    "Neon Magenta",   "Magenta Néon" },

    /* Settings Telemetry */
    [STR_TEL_HEADER]           = { "DIAGNÓSTICO DEL SISTEMA & TELEMETRÍA // MONOCHROME PS3", "SYSTEM DIAGNOSTICS & TELEMETRY // MONOCHROME PS3", "DIAGNÓSTICO DO SISTEMA & TELEMETRIA // MONOCHROME PS3" },
    [STR_TEL_NET_DISCONNECTED] = { "DESCONECTADO",  "DISCONNECTED",  "DESCONECTADO" },
    [STR_TEL_NET_CONNECTING]   = { "CONECTANDO",    "CONNECTING",    "CONECTANDO" },
    [STR_TEL_NET_IP_OBTAINED]  = { "IP OBTENIDA",   "IP OBTAINED",   "IP OBTIDO" },
    [STR_TEL_NET_ERROR]        = { "ERROR",         "ERROR",         "ERRO" },
    [STR_TEL_NET_UNKNOWN]      = { "DESCONOCIDO",   "UNKNOWN",       "DESCONHECIDO" },
    [STR_TEL_BUILD_FMT]        = { "BUILD SHA:      %s  |  COMPILACIÓN: %s", "BUILD SHA:      %s  |  BUILD TIME: %s", "BUILD SHA:      %s  |  COMPILAÇÃO: %s" },
    [STR_TEL_XMB_PAUSE]        = { "  [PAUSA XMB]", "  [XMB PAUSED]","  [PAUSA XMB]" },
    [STR_TEL_LATENCY]          = { "Latencia",      "Latency",       "Latência" },
    [STR_TEL_RECONNECTS]       = { "Reconexiones",  "Reconnects",    "Reconexões" },
    [STR_TEL_UNDERRUNS]        = { "Underruns",     "Underruns",     "Underruns" },
    [STR_TEL_SERVER]           = { "SERVIDOR",      "SERVER",        "SERVIDOR" },

    /* Settings Controls Guide */
    [STR_GUIDE_HEADER]     = { "GUÍA DE CONTROLES // DUALSHOCK 3", "CONTROLS GUIDE // DUALSHOCK 3",   "GUIA DE CONTROLES // DUALSHOCK 3" },
    [STR_GUIDE_CROSS]      = { "Seleccionar / Reproducir-Pausa",   "Select / Play-Pause",             "Selecionar / Tocar-Pausar" },
    [STR_GUIDE_CIRCLE]     = { "Volver / Abrir Menú Lateral",      "Back / Open Side Menu",           "Voltar / Abrir Menu Lateral" },
    [STR_GUIDE_SQUARE]     = { "Visualizador / Borrar (Búsqueda)", "Visualizer / Delete (Search)",    "Visualizador / Apagar (Busca)" },
    [STR_GUIDE_TRIANGLE]   = { "Cola de Reproducción / Espacio",   "Playback Queue / Space",          "Fila de Reprodução / Espaço" },
    [STR_GUIDE_L1_R1]      = { "Cambiar Pestaña Superior",         "Switch Top Tabs",                 "Trocar Aba Superior" },
    [STR_GUIDE_L2_R2]      = { "Avanzar / Retroceder Pista",       "Seek Track Forward / Back",       "Avançar / Retroceder Faixa" },
    [STR_GUIDE_START]      = { "Buscar / Reproducir-Pausa",        "Search / Play-Pause",             "Buscar / Tocar-Pausar" },
    [STR_GUIDE_DPAD]       = { "D-PAD: Navegar y Ajustar Valores", "D-PAD: Navigate & Adjust Values", "D-PAD: Navegar e Ajustar Valores" },
    [STR_SET_HINT_ADJUST]  = { "D-PAD AJUSTAR",                    "D-PAD ADJUST",                    "D-PAD AJUSTAR" },
    [STR_SET_HINT_PRESETS] = { "PREAJUSTES / ACCIÓN",              "PRESETS / ACTION",                "PREDEFINIÇÕES / AÇÃO" },
    [STR_SET_HINT_MENU]    = { "MENÚ",                             "MENU",                            "MENU" },
    [STR_SET_HINT_TABS]    = { "PESTAÑAS",                         "TABS",                            "ABAS" },

    /* Audio 401 & Session Activation Gate */
    [STR_AUDIO_ERR_401]      = { "Sesión requerida/expirada (401) - Renueva en Ajustes", "Session required/expired (401) - Renew in Settings", "Sessão necessária/expirada (401) - Renove em Config." },
    [STR_SESS_TITLE]         = { "ACTIVACIÓN DE SESIÓN // MONOCHROME", "SESSION ACTIVATION // MONOCHROME", "ATIVAÇÃO DE SESSÃO // MONOCHROME" },
    [STR_SESS_SUB]           = { "El servidor requiere una verificación de sesión para reproducir audio FLAC.", "The server requires a playback session check to stream FLAC audio.", "O servidor exige uma verificação de sessão para reproduzir áudio FLAC." },
    [STR_SESS_STEP1]         = { "1. Escanea el código QR o abre esta dirección en tu móvil o PC:", "1. Scan the QR code or open this URL on your phone or PC:", "1. Escaneie o QR Code ou abra este endereço no celular ou PC:" },
    [STR_SESS_STEP2]         = { "2. Abre monochrome.st desde esa página, reproduce un tema y copia tu token.", "2. Open monochrome.st from that page, play a track, and copy your token.", "2. Abra monochrome.st por essa página, toque uma faixa e copie seu token." },
    [STR_SESS_STEP3]         = { "3. Pega el token y pulsa 'Activar en PS3'. Se integrará automáticamente.", "3. Paste the token and click 'Activate on PS3'. It integrates automatically.", "3. Cole o token e clique em 'Ativar no PS3'. Ele será integrado automaticamente." },
    [STR_SESS_WAITING]       = { "Esperando token desde tu navegador en red local...", "Waiting for token from your browser on local network...", "Aguardando token do seu navegador na rede local..." },
    [STR_SESS_VERIFYING]     = { "Token recibido. Verificando con apiv2.monochrome.st...", "Token received. Verifying with apiv2.monochrome.st...", "Token recebido. Verificando com apiv2.monochrome.st..." },
    [STR_SESS_OK]            = { "¡SESIÓN ACTIVADA! Iniciando Monochrome...", "SESSION ACTIVATED! Entering Monochrome...", "SESSÃO ATIVADA! Entrando no Monochrome..." },
    [STR_SESS_ERR_401]       = { "Token rechazado (401). Genera uno nuevo en monochrome.st.", "Token rejected (401). Generate a new one on monochrome.st.", "Token rejeitado (401). Gere um novo em monochrome.st." },
    [STR_SESS_ERR_NET]       = { "Sin red local (LAN). Conecta la PS3 o pulsa Círculo para modo offline.", "No local network (LAN). Connect PS3 or press Circle for offline mode.", "Sem rede local (LAN). Conecte o PS3 ou pressione Círculo para modo offline." },
    [STR_SESS_HINT_SKIP]     = { "OMITIR (MODO CATÁLOGO / OFFLINE)", "SKIP (CATALOG / OFFLINE MODE)", "PULAR (MODO CATÁLOGO / OFFLINE)" },
    [STR_SET_SESSION]        = { "Sesión de Audio Monochrome", "Monochrome Audio Session", "Sessão de Áudio Monochrome" },
    [STR_SET_SESSION_ACTIVE] = { "ACTIVA", "ACTIVE", "ATIVA" },
    [STR_SET_SESSION_NONE]   = { "NO ACTIVADA", "NOT ACTIVATED", "NÃO ATIVADA" },
    [STR_SET_SESSION_ACTION] = { "[ X : VINCULAR / RENOVAR ]", "[ X : PAIR / RENEW ]", "[ X : VINCULAR / RENOVAR ]" },
};

const char *ui_tr(UiStringId id)
{
    int lang = (int)g_app_state.language;
    if (lang < 0 || lang >= LANG_COUNT) {
        lang = LANG_ES;
    }
    if (id < 0 || id >= STR_COUNT) {
        return "";
    }
    return k_strings[id][lang];
}

const char *ui_tr_lang_name(AppLanguage lang)
{
    switch (lang) {
        case LANG_EN: return k_strings[STR_LANG_NAME_EN][LANG_EN];
        case LANG_PT: return k_strings[STR_LANG_NAME_PT][LANG_PT];
        case LANG_ES:
        default:      return k_strings[STR_LANG_NAME_ES][LANG_ES];
    }
}

int ui_utf8_char_count(const char *utf8)
{
    if (!utf8) return 0;
    int count = 0;
    const unsigned char *p = (const unsigned char *)utf8;
    while (*p) {
        if ((*p & 0xC0u) != 0x80u) {
            count++;
        }
        p++;
    }
    return count;
}
