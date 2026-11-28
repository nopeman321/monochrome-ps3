#include "ui_i18n.h"
#include "app_state.h"

static const char *const k_strings[STR_COUNT][LANG_COUNT] = {
    /* STR_LANG_NAME_* */
    [STR_LANG_NAME_ES] = { "Español", "Español", "Español" },
    [STR_LANG_NAME_EN] = { "English", "English", "English" },
    [STR_LANG_NAME_PT] = { "Português", "Português", "Português" },

    /* Shell: Left Rail & Top Tabs */
    [STR_NAV_SEARCH]    = { "BUSCAR",        "SEARCH",    "BUSCAR" },
    [STR_NAV_HOME]      = { "INICIO",        "HOME",      "INICIO" },
    [STR_NAV_LIBRARY]   = { "BIBLIOTECA",    "LIBRARY",   "BIBLIOTECA" },
    [STR_NAV_PLAYLISTS] = { "PLAYLISTS",     "PLAYLISTS", "PLAYLISTS" },
    [STR_NAV_INSTANCES] = { "INSTANCIAS",    "INSTANCES", "INSTANCIAS" },
    [STR_NAV_SETTINGS]  = { "AJUSTES",       "SETTINGS",  "AJUSTES" },
    [STR_TAB_ALL]       = { "TODO",          "ALL",       "TUDO" },
    [STR_TAB_ALBUMS]    = { "ALBUMES",       "ALBUMS",    "ALBUNS" },
    [STR_TAB_ARTISTS]   = { "ARTISTAS",      "ARTISTS",   "ARTISTAS" },
    [STR_TAB_PLAYLISTS] = { "PLAYLISTS",     "PLAYLISTS", "PLAYLISTS" },
    [STR_TAB_TRACKS]    = { "PISTAS",        "TRACKS",    "FAIXAS" },
    [STR_RAIL_OPEN_HINT]= { "D-PAD > ABRIR", "D-PAD > OPEN", "D-PAD > ABRIR" },
    [STR_RAIL_CLOSE_HINT]= { "D-PAD > CERRAR", "D-PAD > CLOSE", "D-PAD > FECHAR" },

    /* Splash & Global Shell */
    [STR_SPLASH_PROMPT]      = { "Pulsa cualquier boton para iniciar...", "Press any button to start...", "Pressione qualquer botao para iniciar..." },
    [STR_SCREEN_UNAVAILABLE] = { "Pantalla no disponible", "Screen unavailable", "Tela indisponivel" },
    [STR_EXITING_XMB]        = { "SALIENDO AL XMB...", "EXITING TO XMB...", "SAINDO PARA O XMB..." },

    /* Tab Headings & Common Track Fallbacks */
    [STR_HEADING_TRACKS]    = { "PISTAS DISPONIBLES //",    "AVAILABLE TRACKS //",    "FAIXAS DISPONIVEIS //" },
    [STR_HEADING_ALBUMS]    = { "ALBUMES DISPONIBLES //",   "AVAILABLE ALBUMS //",    "ALBUNS DISPONIVEIS //" },
    [STR_HEADING_ARTISTS]   = { "ARTISTAS DISPONIBLES //",  "AVAILABLE ARTISTS //",   "ARTISTAS DISPONIVEIS //" },
    [STR_HEADING_PLAYLISTS] = { "PLAYLISTS DISPONIBLES //", "AVAILABLE PLAYLISTS //", "PLAYLISTS DISPONIVEIS //" },
    [STR_UNTITLED]          = { "Sin titulo",               "Untitled",               "Sem titulo" },
    [STR_UNKNOWN_ARTIST]    = { "Desconocido",              "Unknown",                "Desconhecido" },
    [STR_ARTIST_TAG]        = { "Artista",                  "Artist",                 "Artista" },

    /* Audio Engine Status / Errors */
    [STR_AUDIO_INVALID_ID]    = { "ID de pista invalido",             "Invalid track ID",                "ID de faixa invalido" },
    [STR_AUDIO_ERR_404]       = { "Pista no disponible (404)",        "Track unavailable (404)",         "Faixa indisponivel (404)" },
    [STR_AUDIO_ERR_403]       = { "Acceso restringido (403)",         "Access restricted (403)",         "Acesso restrito (403)" },
    [STR_AUDIO_ERR_410]       = { "Pista retirada (410)",             "Track removed (410)",             "Faixa removida (410)" },
    [STR_AUDIO_NO_NET]        = { "Sin conexion de red",              "No network connection",           "Sem conexao de rede" },
    [STR_AUDIO_CONN_ERR]      = { "Error de conexion",                "Connection error",                "Erro de conexao" },
    [STR_AUDIO_CONN_LOST]     = { "Conexion perdida tras reintentos", "Connection lost after retries",   "Conexao perdida apos tentativas" },
    [STR_AUDIO_NO_RESUME]     = { "Servidor no soporta reanudacion",  "Server does not support resume",  "Servidor nao suporta retomada" },
    [STR_AUDIO_RESUME_HTTP_FMT]={ "Error HTTP %d al reanudar",        "HTTP %d error on resume",         "Erro HTTP %d ao retomar" },
    [STR_AUDIO_INVALID_FLAC]  = { "Formato FLAC invalido",            "Invalid FLAC format",             "Formato FLAC invalido" },
    [STR_AUDIO_UNSUP_FMT]     = { "Formato %uHz/%uch no soportado",   "Unsupported %uHz/%uch format",    "Formato %uHz/%uch nao suportado" },
    [STR_AUDIO_CONNECTING]    = { "Conectando...",                    "Connecting...",                   "Conectando..." },

    /* Home */
    [STR_HOME_FEATURED]       = { "DESTACADO //",                  "FEATURED //",                  "DESTAQUE //" },
    [STR_HOME_BADGE_PLAYING]  = { "[ EN REPRODUCCION ]",           "[ PLAYING ]",                  "[ REPRODUZINDO ]" },
    [STR_HOME_BADGE_READY]    = { "[ LISTO // FLAC ]",             "[ READY // FLAC ]",            "[ PRONTO // FLAC ]" },
    [STR_HOME_DEFAULT_ARTIST] = { "Audio de Alta Resolucion PS3",  "PS3 High Resolution Audio",    "Audio de Alta Resolucao PS3" },
    [STR_HOME_DEFAULT_ALBUM]  = { "Streaming Lossless FLAC",       "Lossless FLAC Streamer",       "Streaming Lossless FLAC" },
    [STR_HOME_EMPTY_TITLE]    = { "[ ! ] NO HAY ELEMENTOS EN ESTA PESTANA", "NO ITEMS IN THIS TAB", "SEM ITENS NESTA ABA" },
    [STR_HOME_EMPTY_SUB_PREFIX] = { "Cambia de pestana con",       "Switch tabs with",             "Troque de aba com" },
    [STR_HOME_EMPTY_SUB_MID]    = { "o ve a BUSCAR para explorar.", "or open SEARCH to browse.",   "ou abra BUSCAR para explorar." },
    [STR_HOME_HINT_PLAY]      = { "REPRODUCIR / PAUSA",            "PLAY / PAUSE",                 "TOCAR / PAUSA" },
    [STR_HOME_HINT_TABS]      = { "PESTANAS",                      "TABS",                         "ABAS" },
    [STR_HOME_HINT_VIZ]       = { "VISUALIZADOR",                  "VISUALIZER",                   "VISUALIZADOR" },
    [STR_HOME_HINT_QUEUE]     = { "COLA",                          "QUEUE",                        "FILA" },

    /* Library / Playlists / Instances */
    [STR_LIB_HEADER_PREFIX]    = { "BIBLIOTECA //",                  "LIBRARY //",                  "BIBLIOTECA //" },
    [STR_LIB_EMPTY_TITLE]      = { "NO HAY ELEMENTOS EN ESTA PESTANA DE BIBLIOTECA", "NO ITEMS IN THIS LIBRARY TAB", "SEM ITENS NESTA ABA DA BIBLIOTECA" },
    [STR_LIB_EMPTY_SUB]        = { "Explora en BUSCAR o cambia de pestana:", "Browse in SEARCH or switch tabs:", "Explore em BUSCAR ou troque de aba:" },
    [STR_PLAYLISTS_HEADER]     = { "PLAYLISTS //",                   "PLAYLISTS //",                "PLAYLISTS //" },
    [STR_PLAYLISTS_EMPTY_TITLE]= { "NO HAY PLAYLISTS GUARDADAS",     "NO SAVED PLAYLISTS",          "NENHUMA PLAYLIST SALVA" },
    [STR_PLAYLISTS_EMPTY_SUB]  = { "Crea y sincroniza listas desde la API de Monochrome.", "Create and sync playlists via the Monochrome API.", "Crie e sincronize playlists pela API do Monochrome." },
    [STR_INSTANCES_HEADER]     = { "INSTANCIAS //",                  "INSTANCES //",                "INSTANCIAS //" },
    [STR_INSTANCES_ACTIVE]     = { "NODOS MONOCHROME ACTIVOS",       "ACTIVE MONOCHROME NODES",     "NOS MONOCHROME ATIVOS" },
    [STR_INSTANCES_NODE_DESC]  = { "tracks.monochrome.st [ONLINE - STREAMING FLAC]", "tracks.monochrome.st [ONLINE - FLAC STREAMING]", "tracks.monochrome.st [ONLINE - STREAMING FLAC]" },
    [STR_HINT_NAVIGATE]        = { "D-PAD NAVEGAR",                  "D-PAD NAVIGATE",              "D-PAD NAVEGAR" },
    [STR_HINT_OPEN_PLAY]       = { "ABRIR / REPRODUCIR",             "OPEN / PLAY",                 "ABRIR / TOCAR" },
    [STR_HINT_PLAY]            = { "REPRODUCIR",                     "PLAY",                        "TOCAR" },
    [STR_HINT_TABS]            = { "PESTANAS",                       "TABS",                        "ABAS" },

    /* Search */
    [STR_SEARCH_HEADER]        = { "BUSQUEDA //",                    "SEARCH //",                   "BUSCA //" },
    [STR_SEARCH_404_HINT]      = { "Pista no disponible (404) - selecciona otra", "Track unavailable (404) - pick another", "Faixa indisponivel (404) - escolha outra" },
    [STR_SEARCH_PLACEHOLDER]   = { "> Escribe un termino y pulsa START para buscar...", "> Type a query and press START to search...", "> Digite um termo e pressione START para buscar..." },
    [STR_SEARCH_BTN_SPACE]     = { "ESPACIO", "SPACE", "ESPACO" },
    [STR_SEARCH_BTN_DEL]       = { "BORRAR",  "DELETE", "APAGAR" },
    [STR_SEARCH_BTN_CLEAR]     = { "LIMPIAR", "CLEAR",  "LIMPAR" },
    [STR_SEARCH_BTN_SEARCH]    = { "BUSCAR",  "SEARCH", "BUSCAR" },
    [STR_SEARCH_LEG_MOVE]      = { "D-PAD MOVER", "D-PAD MOVE", "D-PAD MOVER" },
    [STR_SEARCH_LEG_TYPE]      = { "ESCRIBIR",    "TYPE",       "DIGITAR" },
    [STR_SEARCH_LEG_SEARCH]    = { "BUSCAR",      "SEARCH",     "BUSCAR" },
    [STR_SEARCH_LEG_DEL]       = { "BORRAR",      "DELETE",     "APAGAR" },
    [STR_SEARCH_LEG_SPACE]     = { "ESPACIO",     "SPACE",      "ESPACO" },
    [STR_SEARCH_LEG_CLEAR]     = { "LIMPIAR",     "CLEAR",      "LIMPAR" },
    [STR_SEARCH_LEG_MENU]      = { "MENU",        "MENU",       "MENU" },
    [STR_SEARCH_BUSY]          = { "CONSULTANDO CATALOGO EN TIEMPO REAL...", "QUERYING CATALOG IN REAL TIME...", "CONSULTANDO CATALOGO EM TEMPO REAL..." },
    [STR_SEARCH_ERR_TITLE]     = { "ERROR DE CONEXION CON EL SERVIDOR TRACKS", "CONNECTION ERROR TO TRACKS SERVER", "ERRO DE CONEXAO COM O SERVIDOR TRACKS" },
    [STR_SEARCH_ERR_SUB]       = { "Verifica tu conexion o pulsa START para reintentar.", "Check your connection or press START to retry.", "Verifique sua conexao ou pressione START para tentar novamente." },
    [STR_SEARCH_ALBUM_HDR_FMT] = { "ALBUM: %s  (VOLVER A ALBUMES)", "ALBUM: %s  (BACK TO ALBUMS)", "ALBUM: %s  (VOLTAR AOS ALBUNS)" },
    [STR_SEARCH_NO_ALBUM_TRACKS] = { "Sin pistas en este album",    "No tracks in this album",   "Sem faixas neste album" },
    [STR_SEARCH_NO_ALBUMS]     = { "Sin albumes para esta busqueda", "No albums for this search", "Sem albuns para esta busca" },
    [STR_SEARCH_NO_ARTISTS]    = { "Sin artistas para esta busqueda", "No artists for this search", "Sem artistas para esta busca" },
    [STR_SEARCH_NO_PLAYLISTS]  = { "Sin playlists para esta busqueda", "No playlists for this search", "Sem playlists para esta busca" },
    [STR_SEARCH_NO_RESULTS_FMT]= { "NO SE ENCONTRARON PISTAS PARA \"%s\"", "NO TRACKS FOUND FOR \"%s\"", "NENHUMA FAIXA ENCONTRADA PARA \"%s\"" },
    [STR_SEARCH_PROMPT_START]  = { "Escribe un termino y pulsa START para buscar musica.", "Type a query and press START to search music.", "Digite um termo e pressione START para buscar musicas." },
    [STR_SEARCH_SUB_EXPLORE]   = { "Explora millones de canciones en alta calidad.", "Explore millions of songs in high quality.", "Explore milhoes de musicas em alta qualidade." },
    [STR_SEARCH_PLAYLIST_TRACKS_FMT] = { "%s (%u pistas)", "%s (%u tracks)", "%s (%u faixas)" },

    /* Queue */
    [STR_QUEUE_HEADER]      = { "COLA DE REPRODUCCION //", "PLAYBACK QUEUE //", "FILA DE REPRODUCAO //" },
    [STR_QUEUE_COUNT_ZERO]  = { "0 pistas en lista",       "0 tracks in queue", "0 faixas na fila" },
    [STR_QUEUE_COUNT_FMT]   = { "%u pistas preparadas",    "%u tracks queued",  "%u faixas na fila" },
    [STR_QUEUE_EMPTY_TITLE] = { "[ COLA DE REPRODUCCION VACIA ]", "[ PLAYBACK QUEUE EMPTY ]", "[ FILA DE REPRODUCAO VAZIA ]" },
    [STR_QUEUE_EMPTY_SUB1]  = { "No hay pistas en la cola de reproduccion.", "There are no tracks in the playback queue.", "Nao ha faixas na fila de reproducao." },
    [STR_QUEUE_EMPTY_SUB2]  = { "Agrega pistas desde Inicio o Busqueda.", "Add tracks from Home or Search.", "Adicione faixas a partir de Inicio ou Busca." },
    [STR_QUEUE_HINT_PLAY]   = { "REPRODUCIR",  "PLAY",        "TOCAR" },
    [STR_QUEUE_HINT_CLOSE]  = { "CERRAR COLA", "CLOSE QUEUE", "FECHAR FILA" },

    /* Player Dock & Visualizer */
    [STR_DOCK_NONE_SELECTED] = { "Ningun tema seleccionado",          "No track selected",           "Nenhuma faixa selecionada" },
    [STR_DOCK_PRESS_TO_PLAY] = { "Selecciona un tema para reproducir", "Select a track to play",     "Selecione uma faixa para tocar" },
    [STR_VIZ_NO_PLAYBACK]    = { "Sin reproduccion",                   "Nothing playing",             "Nada reproduzindo" },
    [STR_VIZ_TRACK_FMT]      = { "PISTA %02u / %02u",                  "TRACK %02u / %02u",           "FAIXA %02u / %02u" },
    [STR_VIZ_TIME_FMT]       = { "TIEMPO: %02u:%02u / %02u:%02u",      "TIME: %02u:%02u / %02u:%02u", "TEMPO: %02u:%02u / %02u:%02u" },
    [STR_VIZ_CTRL_PREV_NEXT] = { "ANT/SIG",                            "PREV/NEXT",                   "ANT/PROX" },
    [STR_VIZ_CTRL_SEEK]      = { "AVANCE",                             "SEEK",                        "AVANCAR" },
    [STR_VIZ_CTRL_PLAY]      = { "PLAY/PAUSA",                         "PLAY/PAUSE",                  "TOCAR/PAUSA" },
    [STR_VIZ_CTRL_QUEUE]     = { "COLA",                               "QUEUE",                       "FILA" },
    [STR_VIZ_CTRL_CLOSE]     = { "CERRAR",                             "CLOSE",                       "FECHAR" },

    /* Settings */
    [STR_SET_HEADER]          = { "AJUSTES //",                                              "SETTINGS //",                                        "AJUSTES //" },
    [STR_SET_LANGUAGE]        = { "Idioma",                                                  "Language",                                           "Idioma" },
    [STR_SET_BG_THEME]        = { "Fondo de Interfaz",                                       "Interface Background",                               "Fundo da Interface" },
    [STR_SET_ACCENT_COLOR]    = { "Color de Resaltado",                                      "Highlight Color",                                    "Cor de Destaque" },
    [STR_SET_FONT_SIZE]       = { "Tamano de Fuente",                                        "Font Size",                                          "Tamanho da Fonte" },
    [STR_SET_SAFE_AREA]       = { "Escalado de Zona Segura",                                 "Safe Area Scaling",                                  "Escala da Area Segura" },
    [STR_SET_HTTP_TIMEOUT]    = { "Timeout de Red (HTTP)",                                   "Network Timeout (HTTP)",                             "Timeout de Rede (HTTP)" },
    [STR_SET_RESET_SAFE_AREA] = { "Restablecer Zona Segura al 100% (Pantalla Completa)",     "Reset Safe Area to 100% (Full Screen)",              "Redefinir Area Segura para 100% (Tela Cheia)" },
    [STR_SET_VISUALIZER]      = { "Visualizador de Reproduccion",                            "Playback Visualizer",                                "Visualizador de Reproducao" },

    /* Background Themes */
    [STR_BG_FRACTURE] = { "Fractura HUD",  "Fracture HUD",  "Fratura HUD" },
    [STR_BG_MATTE]    = { "Planos Mate",   "Matte Slabs",   "Planos Foscos" },
    [STR_BG_CHROME]   = { "Cromo Liquido", "Liquid Chrome", "Cromo Liquido" },
    [STR_BG_BLACK]    = { "Negro Puro",    "Pure Black",    "Preto Puro" },

    /* Font Presets */
    [STR_FONT_SMALL]  = { "Pequena (0.85x)",      "Small (0.85x)",       "Pequena (0.85x)" },
    [STR_FONT_NORMAL] = { "Normal (1.00x)",       "Normal (1.00x)",      "Normal (1.00x)" },
    [STR_FONT_LARGE]  = { "Grande (1.15x)",       "Large (1.15x)",       "Grande (1.15x)" },
    [STR_FONT_XLARGE] = { "Extra Grande (1.30x)", "Extra Large (1.30x)", "Extra Grande (1.30x)" },

    /* Visualizer Presets */
    [STR_VIZ_BARS]   = { "Espectro 32 Barras",        "32-Band Spectrum",        "Espectro 32 Barras" },
    [STR_VIZ_TOPO]   = { "Malla Topografica 3D",      "3D Topographic Mesh",     "Malha Topografica 3D" },
    [STR_VIZ_RADIAL] = { "Anillo Radial Frecuencia",  "Radial Frequency Ring",   "Anel Radial de Frequencia" },
    [STR_VIZ_OSC]    = { "Osciloscopio Vib-Ribbon",   "Vib-Ribbon Oscilloscope", "Osciloscopio Vib-Ribbon" },

    /* Accent Names */
    [STR_ACCENT_0]  = { "Blanco Puro",     "Pure White",     "Branco Puro" },
    [STR_ACCENT_1]  = { "Plata Cromada",   "Chrome Silver",  "Prata Cromada" },
    [STR_ACCENT_2]  = { "Rojo Carmesi",    "Crimson Red",    "Vermelho Carmesim" },
    [STR_ACCENT_3]  = { "Coral",           "Coral",          "Coral" },
    [STR_ACCENT_4]  = { "Naranja Ambar",   "Amber Orange",   "Laranja Ambar" },
    [STR_ACCENT_5]  = { "Oro Viejo",       "Old Gold",       "Ouro Velho" },
    [STR_ACCENT_6]  = { "Amarillo Lima",   "Lime Yellow",    "Amarelo Lima" },
    [STR_ACCENT_7]  = { "Menta",           "Mint",           "Menta" },
    [STR_ACCENT_8]  = { "Verde Esmeralda", "Emerald Green",  "Verde Esmeralda" },
    [STR_ACCENT_9]  = { "Turquesa",        "Turquoise",      "Turquesa" },
    [STR_ACCENT_10] = { "Cian Electrico",  "Electric Cyan",  "Ciano Eletrico" },
    [STR_ACCENT_11] = { "Azul Cobalto",    "Cobalt Blue",    "Azul Cobalto" },
    [STR_ACCENT_12] = { "Indigo Suave",    "Soft Indigo",    "Indigo Suave" },
    [STR_ACCENT_13] = { "Morado Profundo", "Deep Purple",    "Roxo Profundo" },
    [STR_ACCENT_14] = { "Lavanda",         "Lavender",       "Lavanda" },
    [STR_ACCENT_15] = { "Magenta Neon",    "Neon Magenta",   "Magenta Neon" },

    /* Settings Telemetry */
    [STR_TEL_HEADER]           = { "DIAGNOSTICO DEL SISTEMA & TELEMETRIA // MONOCHROME PS3", "SYSTEM DIAGNOSTICS & TELEMETRY // MONOCHROME PS3", "DIAGNOSTICO DO SISTEMA & TELEMETRIA // MONOCHROME PS3" },
    [STR_TEL_NET_DISCONNECTED] = { "DESCONECTADO",  "DISCONNECTED", "DESCONECTADO" },
    [STR_TEL_NET_CONNECTING]   = { "CONECTANDO",    "CONNECTING",   "CONECTANDO" },
    [STR_TEL_NET_IP_OBTAINED]  = { "IP OBTENIDA",   "IP OBTAINED",  "IP OBTIDO" },
    [STR_TEL_NET_ERROR]        = { "ERROR",         "ERROR",        "ERRO" },
    [STR_TEL_NET_UNKNOWN]      = { "DESCONOCIDO",   "UNKNOWN",      "DESCONHECIDO" },
    [STR_TEL_BUILD_FMT]        = { "BUILD SHA:      %s  |  COMPILACION: %s", "BUILD SHA:      %s  |  BUILD TIME: %s", "BUILD SHA:      %s  |  COMPILACAO: %s" },
    [STR_TEL_XMB_PAUSE]        = { "  [PAUSA XMB]", "  [XMB PAUSED]", "  [PAUSA XMB]" },
    [STR_TEL_LATENCY]          = { "Latencia",      "Latency",      "Latencia" },
    [STR_TEL_RECONNECTS]       = { "Reconexiones",  "Reconnects",   "Reconexoes" },
    [STR_TEL_UNDERRUNS]        = { "Underruns",     "Underruns",    "Underruns" },
    [STR_TEL_SERVER]           = { "SERVIDOR",      "SERVER",       "SERVIDOR" },

    /* Settings Controls Guide */
    [STR_GUIDE_HEADER]   = { "GUIA DE CONTROLES // DUALSHOCK 3", "CONTROLS GUIDE // DUALSHOCK 3", "GUIA DE CONTROLES // DUALSHOCK 3" },
    [STR_GUIDE_CROSS]    = { "Seleccionar / Reproducir-Pausa",   "Select / Play-Pause",           "Selecionar / Tocar-Pausar" },
    [STR_GUIDE_CIRCLE]   = { "Volver / Abrir Menu Lateral",      "Back / Open Side Menu",         "Voltar / Abrir Menu Lateral" },
    [STR_GUIDE_SQUARE]   = { "Visualizador / Borrar (Busqueda)", "Visualizer / Delete (Search)",  "Visualizador / Apagar (Busca)" },
    [STR_GUIDE_TRIANGLE] = { "Cola de Reproduccion / Espacio",   "Playback Queue / Space",        "Fila de Reproducao / Espaco" },
    [STR_GUIDE_L1_R1]    = { "Cambiar Pestana Superior",         "Switch Top Tabs",               "Trocar Aba Superior" },
    [STR_GUIDE_L2_R2]    = { "Avanzar / Retroceder Pista",       "Seek Track Forward / Back",     "Avancar / Retroceder Faixa" },
    [STR_GUIDE_START]    = { "Buscar / Reproducir-Pausa",        "Search / Play-Pause",           "Buscar / Tocar-Pausar" },
    [STR_GUIDE_DPAD]     = { "D-PAD: Navegar y Ajustar Valores", "D-PAD: Navigate & Adjust Values", "D-PAD: Navegar e Ajustar Valores" },
    [STR_SET_HINT_ADJUST]  = { "D-PAD AJUSTAR",      "D-PAD ADJUST",     "D-PAD AJUSTAR" },
    [STR_SET_HINT_PRESETS] = { "PREAJUSTES / ACCION","PRESETS / ACTION", "PREDEFINICOES / ACAO" },
    [STR_SET_HINT_MENU]    = { "MENU",               "MENU",             "MENU" },
    [STR_SET_HINT_TABS]    = { "PESTANAS",           "TABS",             "ABAS" },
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
