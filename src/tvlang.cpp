// The TV menu's languages: every label, value and page title, keyed by its
// English text. Order: Japanese, Spanish, French, German, Italian, Portuguese,
// Simplified Chinese, Traditional Chinese, Korean. Anything not listed (numbers,
// model names, NTSC/PAL/SECAM) is shown as it is.
#include "tvmenu.h"

#include <cwchar>

namespace
{
    struct Row { const wchar_t* en; const wchar_t* t[9]; };
    const Row kRows[] = {
        // Values
        { L"ON", { L"\u5165", L"S\u00cd", L"OUI", L"EIN", L"S\u00cc", L"SIM", L"\u5f00", L"\u958b", L"\ucf1c\uc9d0" } },
        { L"OFF", { L"\u5207", L"NO", L"NON", L"AUS", L"NO", L"N\u00c3O", L"\u5173", L"\u95dc", L"\uaebc\uc9d0" } },
        { L"ENTER", { L"\u6c7a\u5b9a", L"ENTER", L"ENTR\u00c9E", L"ENTER", L"INVIO", L"ENTER", L"\u786e\u5b9a", L"\u78ba\u5b9a", L"\ud655\uc778" } },
        { L"LEFT", { L"\u5de6", L"IZQUIERDA", L"GAUCHE", L"LINKS", L"SINISTRA", L"ESQUERDA", L"\u5de6", L"\u5de6", L"\uc67c\ucabd" } },
        { L"RIGHT", { L"\u53f3", L"DERECHA", L"DROITE", L"RECHTS", L"DESTRA", L"DIREITA", L"\u53f3", L"\u53f3", L"\uc624\ub978\ucabd" } },
        { L"NONE", { L"\u306a\u3057", L"NINGUNO", L"AUCUN", L"KEINES", L"NESSUNO", L"NENHUM", L"\u65e0", L"\u7121", L"\uc5c6\uc74c" } },
        { L"STANDARD", { L"\u30b9\u30bf\u30f3\u30c0\u30fc\u30c9", L"EST\u00c1NDAR", L"STANDARD", L"STANDARD", L"STANDARD", L"PADR\u00c3O", L"\u6807\u51c6", L"\u6a19\u6e96", L"\ud45c\uc900" } },
        { L"VIVID", { L"\u30c0\u30a4\u30ca\u30df\u30c3\u30af", L"VIVO", L"\u00c9CLATANT", L"LEBENDIG", L"BRILLANTE", L"V\u00cdVIDO", L"\u9c9c\u8273", L"\u9bae\u8c54", L"\uc120\uba85" } },
        { L"CINEMA", { L"\u30b7\u30cd\u30de", L"CINE", L"CIN\u00c9MA", L"KINO", L"CINEMA", L"CINEMA", L"\u5f71\u9662", L"\u5f71\u9662", L"\uc601\ud654" } },
        { L"GAME", { L"\u30b2\u30fc\u30e0", L"JUEGO", L"JEU", L"SPIEL", L"GIOCO", L"JOGO", L"\u6e38\u620f", L"\u904a\u6232", L"\uac8c\uc784" } },
        { L"CUSTOM", { L"\u30ab\u30b9\u30bf\u30e0", L"PERSONALIZADO", L"PERSONNALIS\u00c9", L"BENUTZER", L"PERSONALIZZATO", L"PERSONALIZADO", L"\u81ea\u5b9a\u4e49", L"\u81ea\u8a02", L"\uc0ac\uc6a9\uc790" } },
        { L"COOL", { L"\u5bd2\u8272", L"FR\u00cdO", L"FROID", L"KALT", L"FREDDO", L"FRIO", L"\u51b7\u8272", L"\u51b7\u8272", L"\ucc28\uac11\uac8c" } },
        { L"NORMAL", { L"\u6a19\u6e96", L"NORMAL", L"NORMAL", L"NORMAL", L"NORMALE", L"NORMAL", L"\u6807\u51c6", L"\u6a19\u6e96", L"\ubcf4\ud1b5" } },
        { L"WARM 1", { L"\u6696\u82721", L"C\u00c1LIDO 1", L"CHAUD 1", L"WARM 1", L"CALDO 1", L"QUENTE 1", L"\u6696\u82721", L"\u6696\u82721", L"\ub530\ub73b\ud558\uac8c 1" } },
        { L"WARM 2", { L"\u6696\u82722", L"C\u00c1LIDO 2", L"CHAUD 2", L"WARM 2", L"CALDO 2", L"QUENTE 2", L"\u6696\u82722", L"\u6696\u82722", L"\ub530\ub73b\ud558\uac8c 2" } },
        { L"LOW", { L"\u5f31", L"BAJO", L"FAIBLE", L"NIEDRIG", L"BASSO", L"BAIXO", L"\u4f4e", L"\u4f4e", L"\ub0ae\uc74c" } },
        { L"MEDIUM", { L"\u4e2d", L"MEDIO", L"MOYEN", L"MITTEL", L"MEDIO", L"M\u00c9DIO", L"\u4e2d", L"\u4e2d", L"\uc911\uac04" } },
        { L"HIGH", { L"\u5f37", L"ALTO", L"\u00c9LEV\u00c9", L"HOCH", L"ALTO", L"ALTO", L"\u9ad8", L"\u9ad8", L"\ub192\uc74c" } },
        { L"MUSIC", { L"\u30df\u30e5\u30fc\u30b8\u30c3\u30af", L"M\u00daSICA", L"MUSIQUE", L"MUSIK", L"MUSICA", L"M\u00daSICA", L"\u97f3\u4e50", L"\u97f3\u6a02", L"\uc74c\uc545" } },
        { L"MOVIE", { L"\u30b7\u30cd\u30de", L"PEL\u00cdCULA", L"FILM", L"FILM", L"FILM", L"FILME", L"\u7535\u5f71", L"\u96fb\u5f71", L"\uc601\ud654" } },
        { L"VOICE", { L"\u30dc\u30a4\u30b9", L"VOZ", L"VOIX", L"STIMME", L"VOCE", L"VOZ", L"\u4eba\u58f0", L"\u4eba\u8072", L"\uc74c\uc131" } },
        { L"WIDE", { L"\u30ef\u30a4\u30c9", L"AMPLIO", L"LARGE", L"BREIT", L"AMPIO", L"AMPLO", L"\u5bbd", L"\u5bec", L"\ub113\uac8c" } },
        { L"WIDER", { L"\u30ef\u30a4\u30c9\u5f37", L"M\u00c1S AMPLIO", L"PLUS LARGE", L"BREITER", L"PI\u00d9 AMPIO", L"MAIS AMPLO", L"\u66f4\u5bbd", L"\u66f4\u5bec", L"\ub354 \ub113\uac8c" } },
        { L"CENTRE", { L"\u30bb\u30f3\u30bf\u30fc", L"CENTRO", L"CENTRE", L"MITTE", L"CENTRO", L"CENTRO", L"\u5c45\u4e2d", L"\u7f6e\u4e2d", L"\uac00\uc6b4\ub370" } },
        { L"NO SOUND", { L"\u97f3\u58f0\u306a\u3057", L"SIN SONIDO", L"PAS DE SON", L"KEIN TON", L"NESSUN AUDIO", L"SEM SOM", L"\u65e0\u58f0\u97f3", L"\u7121\u8072\u97f3", L"\uc18c\ub9ac \uc5c6\uc74c" } },
        { L"READY", { L"\u6e96\u5099\u5b8c\u4e86", L"LISTO", L"PR\u00caT", L"BEREIT", L"PRONTO", L"PRONTO", L"\u5c31\u7eea", L"\u5c31\u7dd2", L"\uc900\ube44\ub428" } },
        { L"INSTALL: ENTER", { L"\u30a4\u30f3\u30b9\u30c8\u30fc\u30eb\uff1a\u6c7a\u5b9a", L"INSTALAR: ENTER", L"INSTALLER : ENTR\u00c9E", L"INSTALLIEREN: ENTER", L"INSTALLA: INVIO", L"INSTALAR: ENTER", L"\u5b89\u88c5\uff1a\u786e\u5b9a", L"\u5b89\u88dd\uff1a\u78ba\u5b9a", L"\uc124\uce58: \ud655\uc778" } },
        { L"NO ACCESS", { L"\u30a2\u30af\u30bb\u30b9\u4e0d\u53ef", L"SIN ACCESO", L"PAS D'ACC\u00c8S", L"KEIN ZUGRIFF", L"NESSUN ACCESSO", L"SEM ACESSO", L"\u65e0\u6743\u9650", L"\u7121\u6b0a\u9650", L"\uc811\uadfc \ubd88\uac00" } },
        { L"SOFT", { L"\u30bd\u30d5\u30c8", L"SUAVE", L"DOUX", L"WEICH", L"MORBIDO", L"SUAVE", L"\u67d4\u548c", L"\u67d4\u548c", L"\ubd80\ub4dc\ub7fd\uac8c" } },
        { L"HARD", { L"\u30cf\u30fc\u30c9", L"FUERTE", L"FORT", L"HART", L"FORTE", L"FORTE", L"\u5f3a", L"\u5f37", L"\uac15\ud558\uac8c" } },
        { L"RF AERIAL", { L"RF\u30a2\u30f3\u30c6\u30ca", L"ANTENA RF", L"ANTENNE RF", L"RF-ANTENNE", L"ANTENNA RF", L"ANTENA RF", L"\u5c04\u9891\u5929\u7ebf", L"\u5c04\u983b\u5929\u7dda", L"RF \uc548\ud14c\ub098" } },
        { L"COMPONENT", { L"\u30b3\u30f3\u30dd\u30fc\u30cd\u30f3\u30c8", L"COMPONENTES", L"COMPOSANTES", L"KOMPONENTEN", L"COMPONENT", L"COMPONENTE", L"\u8272\u5dee\u5206\u91cf", L"\u8272\u5dee\u7aef\u5b50", L"\ucef4\ud3ec\ub10c\ud2b8" } },
        { L"COMPOSITE", { L"\u30b3\u30f3\u30dd\u30b8\u30c3\u30c8", L"COMPUESTO", L"COMPOSITE", L"COMPOSITE", L"COMPOSITO", L"COMPOSTO", L"\u590d\u5408", L"\u8907\u5408", L"\ucef4\ud3ec\uc9c0\ud2b8" } },
        { L"EVERY FRAME", { L"\u6bce\u30d5\u30ec\u30fc\u30e0", L"CADA FOTOGRAMA", L"CHAQUE IMAGE", L"JEDES BILD", L"OGNI FOTOGRAMMA", L"CADA QUADRO", L"\u6bcf\u5e27", L"\u6bcf\u5e40", L"\ub9e4 \ud504\ub808\uc784" } },
        { L"WINDOW", { L"\u30a6\u30a3\u30f3\u30c9\u30a6", L"VENTANA", L"FEN\u00caTRE", L"FENSTER", L"FINESTRA", L"JANELA", L"\u7a97\u53e3", L"\u8996\u7a97", L"\ucc3d" } },
        { L"VIDEO", { L"\u30d3\u30c7\u30aa", L"V\u00cdDEO", L"VID\u00c9O", L"VIDEO", L"VIDEO", L"V\u00cdDEO", L"\u89c6\u9891", L"\u5f71\u7247", L"\ube44\ub514\uc624" } },
        { L"AUTO", { L"\u81ea\u52d5", L"AUTO", L"AUTO", L"AUTO", L"AUTO", L"AUTO", L"\u81ea\u52a8", L"\u81ea\u52d5", L"\uc790\ub3d9" } },
        { L"LIGHT", { L"\u8584\u3044", L"CLARO", L"CLAIR", L"HELL", L"CHIARO", L"CLARO", L"\u6d45", L"\u6dfa", L"\ubc1d\uac8c" } },
        { L"DARK", { L"\u6fc3\u3044", L"OSCURO", L"FONC\u00c9", L"DUNKEL", L"SCURO", L"ESCURO", L"\u6df1", L"\u6df1", L"\uc5b4\ub461\uac8c" } },
        { L"OWN MODEL", { L"\u72ec\u81ea\u30e2\u30c7\u30eb", L"MODELO PROPIO", L"MOD\u00c8LE PERSO", L"EIGENES MODELL", L"MODELLO PROPRIO", L"MODELO PR\u00d3PRIO", L"\u81ea\u5b9a\u6a21\u578b", L"\u81ea\u8a02\u6a21\u578b", L"\uc0ac\uc6a9\uc790 \ubaa8\ub378" } },

        // Labels
        { L"Reset page", { L"\u521d\u671f\u5316", L"Restablecer p\u00e1gina", L"R\u00e9initialiser la page", L"Seite zur\u00fccksetzen", L"Ripristina pagina", L"Repor p\u00e1gina", L"\u91cd\u7f6e\u672c\u9875", L"\u91cd\u8a2d\u672c\u9801", L"\ud398\uc774\uc9c0 \ucd08\uae30\ud654" } },
        { L"Depth", { L"\u7acb\u4f53\u611f", L"Profundidad", L"Profondeur", L"Tiefe", L"Profondit\u00e0", L"Profundidade", L"\u6df1\u5ea6", L"\u6df1\u5ea6", L"\uae4a\uc774" } },
        { L"Pop-out", { L"\u98db\u3073\u51fa\u3057", L"Relieve", L"Jaillissement", L"Hervortreten", L"Sporgenza", L"Proje\u00e7\u00e3o", L"\u51fa\u5c4f", L"\u51fa\u5c4f", L"\ub3cc\ucd9c" } },
        { L"Dominant eye", { L"\u5229\u304d\u76ee", L"Ojo dominante", L"\u0152il directeur", L"F\u00fchrungsauge", L"Occhio dominante", L"Olho dominante", L"\u4e3b\u89c6\u773c", L"\u4e3b\u8996\u773c", L"\uc8fc\uc2dc\uc548" } },
        { L"Other eye share", { L"\u53cd\u5bfe\u306e\u76ee\u306e\u5272\u5408", L"Parte del otro ojo", L"Part de l'autre \u0153il", L"Anteil anderes Auge", L"Quota altro occhio", L"Parte do outro olho", L"\u53e6\u4e00\u773c\u6bd4\u4f8b", L"\u53e6\u4e00\u773c\u6bd4\u4f8b", L"\ubc18\ub300 \ub208 \ube44\uc728" } },
        { L"Auto pop-out", { L"\u81ea\u52d5\u98db\u3073\u51fa\u3057", L"Relieve autom\u00e1tico", L"Jaillissement auto", L"Auto-Hervortreten", L"Sporgenza auto", L"Proje\u00e7\u00e3o autom\u00e1tica", L"\u81ea\u52a8\u51fa\u5c4f", L"\u81ea\u52d5\u51fa\u5c4f", L"\uc790\ub3d9 \ub3cc\ucd9c" } },
        { L"Swap eyes", { L"\u5de6\u53f3\u5165\u66ff", L"Invertir ojos", L"Inverser les yeux", L"Augen tauschen", L"Inverti occhi", L"Trocar olhos", L"\u5de6\u53f3\u4e92\u6362", L"\u5de6\u53f3\u4e92\u63db", L"\uc88c\uc6b0 \ubc14\uafb8\uae30" } },
        { L"Sharpen", { L"\u30b7\u30e3\u30fc\u30d7\u5316", L"Enfocar", L"Accentuer", L"Sch\u00e4rfen", L"Accentua", L"Real\u00e7ar", L"\u9510\u5316", L"\u92b3\u5316", L"\uc120\uba85\ud558\uac8c" } },
        { L"Edge smoothing", { L"\u8f2a\u90ed\u30b9\u30e0\u30fc\u30b8\u30f3\u30b0", L"Suavizado de bordes", L"Lissage des contours", L"Kantengl\u00e4ttung", L"Smussatura bordi", L"Suaviza\u00e7\u00e3o de bordas", L"\u8fb9\u7f18\u5e73\u6ed1", L"\u908a\u7de3\u5e73\u6ed1", L"\uac00\uc7a5\uc790\ub9ac \ubd80\ub4dc\ub7fd\uac8c" } },
        { L"Edge grow", { L"\u8f2a\u90ed\u62e1\u5f35", L"Ampliar bordes", L"\u00c9largir les contours", L"Kanten erweitern", L"Allarga bordi", L"Expandir bordas", L"\u8fb9\u7f18\u6269\u5c55", L"\u908a\u7de3\u64f4\u5c55", L"\uac00\uc7a5\uc790\ub9ac \ud655\uc7a5" } },
        { L"Ghost reduction", { L"\u30b4\u30fc\u30b9\u30c8\u4f4e\u6e1b", L"Reducci\u00f3n de fantasma", L"R\u00e9duction des fant\u00f4mes", L"Geisterbild-Reduktion", L"Riduzione ghosting", L"Redu\u00e7\u00e3o de fantasma", L"\u91cd\u5f71\u6291\u5236", L"\u91cd\u5f71\u6291\u5236", L"\uace0\uc2a4\ud2b8 \uac10\uc18c" } },
        { L"Floating window", { L"\u30d5\u30ed\u30fc\u30c6\u30a3\u30f3\u30b0\u7a93", L"Ventana flotante", L"Fen\u00eatre flottante", L"Schwebendes Fenster", L"Finestra fluttuante", L"Janela flutuante", L"\u6d6e\u52a8\u7a97\u53e3", L"\u6d6e\u52d5\u8996\u7a97", L"\ud50c\ub85c\ud305 \ucc3d" } },
        { L"Picture mode", { L"\u6620\u50cf\u30e2\u30fc\u30c9", L"Modo de imagen", L"Mode image", L"Bildmodus", L"Modalit\u00e0 immagine", L"Modo de imagem", L"\u56fe\u50cf\u6a21\u5f0f", L"\u5f71\u50cf\u6a21\u5f0f", L"\ud654\uba74 \ubaa8\ub4dc" } },
        { L"Brightness", { L"\u660e\u308b\u3055", L"Brillo", L"Luminosit\u00e9", L"Helligkeit", L"Luminosit\u00e0", L"Brilho", L"\u4eae\u5ea6", L"\u4eae\u5ea6", L"\ubc1d\uae30" } },
        { L"Contrast", { L"\u30b3\u30f3\u30c8\u30e9\u30b9\u30c8", L"Contraste", L"Contraste", L"Kontrast", L"Contrasto", L"Contraste", L"\u5bf9\u6bd4\u5ea6", L"\u5c0d\u6bd4", L"\uba85\uc554" } },
        { L"Colour", { L"\u8272\u306e\u6fc3\u3055", L"Color", L"Couleur", L"Farbe", L"Colore", L"Cor", L"\u8272\u5f69", L"\u8272\u5f69", L"\uc0c9\uc0c1" } },
        { L"Tint", { L"\u8272\u3042\u3044", L"Matiz", L"Teinte", L"Farbton", L"Tinta", L"Matiz", L"\u8272\u8c03", L"\u8272\u8abf", L"\uc0c9\uc870" } },
        { L"Sharpness", { L"\u30b7\u30e3\u30fc\u30d7\u30cd\u30b9", L"Nitidez", L"Nettet\u00e9", L"Sch\u00e4rfe", L"Nitidezza", L"Nitidez", L"\u6e05\u6670\u5ea6", L"\u92b3\u5229\u5ea6", L"\uc120\uba85\ub3c4" } },
        { L"Colour temp", { L"\u8272\u6e29\u5ea6", L"Temp. de color", L"Temp. couleur", L"Farbtemperatur", L"Temp. colore", L"Temp. de cor", L"\u8272\u6e29", L"\u8272\u6eab", L"\uc0c9\uc628\ub3c4" } },
        { L"Gamma", { L"\u30ac\u30f3\u30de", L"Gamma", L"Gamma", L"Gamma", L"Gamma", L"Gama", L"\u4f3d\u9a6c", L"\u4f3d\u746a", L"\uac10\ub9c8" } },
        { L"Black boost", { L"\u9ed2\u30ec\u30d9\u30eb\u5f37\u8abf", L"Realce de negro", L"Renfort du noir", L"Schwarzverst\u00e4rkung", L"Potenziamento nero", L"Realce de preto", L"\u9ed1\u8272\u589e\u5f3a", L"\u9ed1\u8272\u589e\u5f37", L"\ube14\ub799 \uac15\ud654" } },
        { L"Noise reduction", { L"\u30ce\u30a4\u30ba\u4f4e\u6e1b", L"Reducci\u00f3n de ruido", L"R\u00e9duction du bruit", L"Rauschunterdr\u00fcckung", L"Riduzione rumore", L"Redu\u00e7\u00e3o de ru\u00eddo", L"\u964d\u566a", L"\u964d\u566a", L"\ub178\uc774\uc988 \uac10\uc18c" } },
        { L"Demo split", { L"\u30c7\u30e2\u5206\u5272", L"Divisi\u00f3n demo", L"\u00c9cran partag\u00e9 d\u00e9mo", L"Demo-Teilung", L"Divisione demo", L"Divis\u00e3o demo", L"\u6f14\u793a\u5206\u5c4f", L"\u793a\u7bc4\u5206\u5272", L"\ub370\ubaa8 \ubd84\ud560" } },
        { L"Volume", { L"\u97f3\u91cf", L"Volumen", L"Volume", L"Lautst\u00e4rke", L"Volume", L"Volume", L"\u97f3\u91cf", L"\u97f3\u91cf", L"\uc74c\ub7c9" } },
        { L"Mute", { L"\u6d88\u97f3", L"Silencio", L"Muet", L"Stumm", L"Muto", L"Mudo", L"\u9759\u97f3", L"\u975c\u97f3", L"\uc74c\uc18c\uac70" } },
        { L"Balance", { L"\u30d0\u30e9\u30f3\u30b9", L"Balance", L"Balance", L"Balance", L"Bilanciamento", L"Balan\u00e7o", L"\u5e73\u8861", L"\u5e73\u8861", L"\ubc38\ub7f0\uc2a4" } },
        { L"Game volume", { L"\u30b2\u30fc\u30e0\u97f3\u91cf", L"Volumen del juego", L"Volume du jeu", L"Spiellautst\u00e4rke", L"Volume del gioco", L"Volume do jogo", L"\u6e38\u620f\u97f3\u91cf", L"\u904a\u6232\u97f3\u91cf", L"\uac8c\uc784 \uc74c\ub7c9" } },
        { L"Sound mode", { L"\u97f3\u58f0\u30e2\u30fc\u30c9", L"Modo de sonido", L"Mode son", L"Tonmodus", L"Modalit\u00e0 audio", L"Modo de som", L"\u58f0\u97f3\u6a21\u5f0f", L"\u8072\u97f3\u6a21\u5f0f", L"\uc0ac\uc6b4\ub4dc \ubaa8\ub4dc" } },
        { L"Bass", { L"\u4f4e\u97f3", L"Graves", L"Graves", L"Bass", L"Bassi", L"Graves", L"\u4f4e\u97f3", L"\u4f4e\u97f3", L"\uc800\uc74c" } },
        { L"Treble", { L"\u9ad8\u97f3", L"Agudos", L"Aigus", L"H\u00f6hen", L"Alti", L"Agudos", L"\u9ad8\u97f3", L"\u9ad8\u97f3", L"\uace0\uc74c" } },
        { L"Clear voice", { L"\u30af\u30ea\u30a2\u30dc\u30a4\u30b9", L"Voz clara", L"Voix claire", L"Klare Stimme", L"Voce chiara", L"Voz clara", L"\u6e05\u6670\u4eba\u58f0", L"\u6e05\u6670\u4eba\u8072", L"\uc74c\uc131 \uac15\uc870" } },
        { L"Surround width", { L"\u30b5\u30e9\u30a6\u30f3\u30c9\u5e45", L"Amplitud envolvente", L"Largeur surround", L"Surround-Breite", L"Ampiezza surround", L"Largura surround", L"\u73af\u7ed5\u5bbd\u5ea6", L"\u74b0\u7e5e\u5bec\u5ea6", L"\uc11c\ub77c\uc6b4\ub4dc \ud3ed" } },
        { L"Loudness", { L"\u30e9\u30a6\u30c9\u30cd\u30b9", L"Sonoridad", L"Loudness", L"Loudness", L"Loudness", L"Loudness", L"\u54cd\u5ea6", L"\u97ff\u5ea6", L"\ub77c\uc6b0\ub4dc\ub2c8\uc2a4" } },
        { L"Sound processor", { L"\u30b5\u30a6\u30f3\u30c9\u30d7\u30ed\u30bb\u30c3\u30b5", L"Procesador de sonido", L"Processeur audio", L"Soundprozessor", L"Processore audio", L"Processador de som", L"\u58f0\u97f3\u5904\u7406\u5668", L"\u8072\u97f3\u8655\u7406\u5668", L"\uc0ac\uc6b4\ub4dc \ud504\ub85c\uc138\uc11c" } },
        { L"Motion comp", { L"\u52d5\u304d\u88dc\u6b63", L"Compensaci\u00f3n de movimiento", L"Compensation du mouvement", L"Bewegungsausgleich", L"Compensazione movimento", L"Compensa\u00e7\u00e3o de movimento", L"\u8fd0\u52a8\u8865\u507f", L"\u52d5\u614b\u88dc\u511f", L"\uc6c0\uc9c1\uc784 \ubcf4\uc815" } },
        { L"Steady edges", { L"\u8f2a\u90ed\u5b89\u5b9a\u5316", L"Bordes estables", L"Contours stables", L"Stabile Kanten", L"Bordi stabili", L"Bordas est\u00e1veis", L"\u7a33\u5b9a\u8fb9\u7f18", L"\u7a69\u5b9a\u908a\u7de3", L"\uac00\uc7a5\uc790\ub9ac \uc548\uc815\ud654" } },
        { L"Soft hair edges", { L"\u9aea\u306e\u8f2a\u90ed\u88dc\u6b63", L"Bordes suaves del pelo", L"Contours doux des cheveux", L"Weiche Haarkanten", L"Bordi morbidi capelli", L"Bordas suaves do cabelo", L"\u67d4\u548c\u53d1\u4e1d\u8fb9\u7f18", L"\u67d4\u548c\u9aee\u7d72\u908a\u7de3", L"\uba38\ub9ac\uce74\ub77d \uac00\uc7a5\uc790\ub9ac \ubcf4\uc815" } },
        { L"AI gap fill", { L"AI\u9699\u9593\u88dc\u5b8c", L"Relleno IA de huecos", L"Comblement IA", L"KI-L\u00fcckenf\u00fcllung", L"Riempimento IA", L"Preenchimento IA", L"AI\u586b\u8865\u7a7a\u9699", L"AI\u586b\u88dc\u7a7a\u9699", L"AI \ube48\ud2c8 \ucc44\uc6b0\uae30" } },
        { L"Fill gaps", { L"\u9699\u9593\u88dc\u5b8c", L"Rellenar huecos", L"Combler les trous", L"L\u00fccken f\u00fcllen", L"Riempi vuoti", L"Preencher lacunas", L"\u586b\u8865\u7a7a\u9699", L"\u586b\u88dc\u7a7a\u9699", L"\ube48\ud2c8 \ucc44\uc6b0\uae30" } },
        { L"Real-world depth", { L"\u5b9f\u5bf8\u306e\u5965\u884c\u304d", L"Profundidad real", L"Profondeur r\u00e9elle", L"Echte Tiefe", L"Profondit\u00e0 reale", L"Profundidade real", L"\u771f\u5b9e\u6df1\u5ea6", L"\u771f\u5be6\u6df1\u5ea6", L"\uc2e4\uc81c \uae4a\uc774" } },
        { L"Filter", { L"\u30d5\u30a3\u30eb\u30bf\u30fc", L"Filtro", L"Filtre", L"Filter", L"Filtro", L"Filtro", L"\u6ee4\u955c", L"\u6ffe\u93e1", L"\ud544\ud130" } },
        { L"Standard", { L"\u65b9\u5f0f", L"Norma", L"Norme", L"Norm", L"Standard", L"Padr\u00e3o", L"\u5236\u5f0f", L"\u5236\u5f0f", L"\ubc29\uc2dd" } },
        { L"Colour signal", { L"\u6620\u50cf\u4fe1\u53f7", L"Se\u00f1al de color", L"Signal couleur", L"Farbsignal", L"Segnale colore", L"Sinal de cor", L"\u8272\u5f69\u4fe1\u53f7", L"\u8272\u5f69\u8a0a\u865f", L"\uc0c9 \uc2e0\ud638" } },
        { L"Scanlines", { L"\u8d70\u67fb\u7dda", L"L\u00edneas de barrido", L"Lignes de balayage", L"Scanlines", L"Linee di scansione", L"Linhas de varredura", L"\u626b\u63cf\u7ebf", L"\u6383\u63cf\u7dda", L"\uc8fc\uc0ac\uc120" } },
        { L"Strength", { L"\u5f37\u3055", L"Intensidad", L"Intensit\u00e9", L"St\u00e4rke", L"Intensit\u00e0", L"Intensidade", L"\u5f3a\u5ea6", L"\u5f37\u5ea6", L"\uac15\ub3c4" } },
        { L"Depth model", { L"\u6df1\u5ea6\u30e2\u30c7\u30eb", L"Modelo de profundidad", L"Mod\u00e8le de profondeur", L"Tiefenmodell", L"Modello profondit\u00e0", L"Modelo de profundidade", L"\u6df1\u5ea6\u6a21\u578b", L"\u6df1\u5ea6\u6a21\u578b", L"\uae4a\uc774 \ubaa8\ub378" } },
        { L"Depth updates", { L"\u6df1\u5ea6\u306e\u66f4\u65b0", L"Actualizaci\u00f3n de profundidad", L"Mises \u00e0 jour profondeur", L"Tiefen-Updates", L"Aggiornamenti profondit\u00e0", L"Atualiza\u00e7\u00e3o de profundidade", L"\u6df1\u5ea6\u66f4\u65b0", L"\u6df1\u5ea6\u66f4\u65b0", L"\uae4a\uc774 \uac31\uc2e0" } },
        { L"Show depth map", { L"\u6df1\u5ea6\u30de\u30c3\u30d7\u8868\u793a", L"Mostrar mapa de profundidad", L"Afficher la carte de profondeur", L"Tiefenkarte zeigen", L"Mostra mappa profondit\u00e0", L"Mostrar mapa de profundidade", L"\u663e\u793a\u6df1\u5ea6\u56fe", L"\u986f\u793a\u6df1\u5ea6\u5716", L"\uae4a\uc774 \ub9f5 \ubcf4\uae30" } },
        { L"Stats window", { L"\u7d71\u8a08\u30a6\u30a3\u30f3\u30c9\u30a6", L"Ventana de estad\u00edsticas", L"Fen\u00eatre de statistiques", L"Statistikfenster", L"Finestra statistiche", L"Janela de estat\u00edsticas", L"\u7edf\u8ba1\u7a97\u53e3", L"\u7d71\u8a08\u8996\u7a97", L"\ud1b5\uacc4 \ucc3d" } },
        { L"Skin", { L"\u30b9\u30ad\u30f3", L"Tema", L"Th\u00e8me", L"Design", L"Tema", L"Tema", L"\u5916\u89c2", L"\u5916\u89c0", L"\uc2a4\ud0a8" } },
        { L"Position", { L"\u4f4d\u7f6e", L"Posici\u00f3n", L"Position", L"Position", L"Posizione", L"Posi\u00e7\u00e3o", L"\u4f4d\u7f6e", L"\u4f4d\u7f6e", L"\uc704\uce58" } },
        { L"Glass", { L"\u30ac\u30e9\u30b9", L"Cristal", L"Verre", L"Glas", L"Vetro", L"Vidro", L"\u73bb\u7483", L"\u73bb\u7483", L"\uc720\ub9ac" } },
        { L"Menu sounds", { L"\u64cd\u4f5c\u97f3", L"Sonidos del men\u00fa", L"Sons du menu", L"Men\u00fct\u00f6ne", L"Suoni del menu", L"Sons do menu", L"\u83dc\u5355\u97f3\u6548", L"\u9078\u55ae\u97f3\u6548", L"\uba54\ub274 \uc18c\ub9ac" } },
        { L"Language", { L"\u8a00\u8a9e", L"Idioma", L"Langue", L"Sprache", L"Lingua", L"Idioma", L"\u8bed\u8a00", L"\u8a9e\u8a00", L"\uc5b8\uc5b4" } },
        { L"Picture", { L"\u6620\u50cf", L"Imagen", L"Image", L"Bild", L"Immagine", L"Imagem", L"\u753b\u9762", L"\u756b\u9762", L"\ud654\uba74" } },
        { L"Source", { L"\u5165\u529b", L"Fuente", L"Source", L"Quelle", L"Sorgente", L"Fonte", L"\u4fe1\u53f7\u6e90", L"\u8a0a\u865f\u6e90", L"\uc785\ub825" } },
        { L"Frame rate", { L"\u30d5\u30ec\u30fc\u30e0\u30ec\u30fc\u30c8", L"Fotogramas/s", L"Images/s", L"Bildrate", L"Frequenza fotogrammi", L"Taxa de quadros", L"\u5e27\u7387", L"\u5e40\u7387", L"\ud504\ub808\uc784 \uc18d\ub3c4" } },
        { L"Depth time", { L"\u6df1\u5ea6\u51e6\u7406\u6642\u9593", L"Tiempo de profundidad", L"Temps de profondeur", L"Tiefenzeit", L"Tempo profondit\u00e0", L"Tempo de profundidade", L"\u6df1\u5ea6\u8017\u65f6", L"\u6df1\u5ea6\u8017\u6642", L"\uae4a\uc774 \ucc98\ub9ac \uc2dc\uac04" } },
        { L"Eye width", { L"\u7247\u76ee\u306e\u5e45", L"Ancho por ojo", L"Largeur par \u0153il", L"Breite pro Auge", L"Larghezza per occhio", L"Largura por olho", L"\u5355\u773c\u5bbd\u5ea6", L"\u55ae\u773c\u5bec\u5ea6", L"\ud55c\ucabd \ub208 \ub108\ube44" } },
        { L"Mode", { L"\u30e2\u30fc\u30c9", L"Modo", L"Mode", L"Modus", L"Modalit\u00e0", L"Modo", L"\u6a21\u5f0f", L"\u6a21\u5f0f", L"\ubaa8\ub4dc" } },

        // Page titles (Japanese pages use their own Japanese title)
        { L"3D ADJUST", { L"\u7acb\u4f53\u8abf\u6574", L"AJUSTE 3D", L"R\u00c9GLAGE 3D", L"3D-EINSTELLUNG", L"REGOLAZIONE 3D", L"AJUSTE 3D", L"3D\u8c03\u6574", L"3D\u8abf\u6574", L"3D \uc870\uc815" } },
        { L"3D EDGES", { L"\u8f2a\u90ed\u8abf\u6574", L"BORDES 3D", L"CONTOURS 3D", L"3D-KANTEN", L"BORDI 3D", L"BORDAS 3D", L"3D\u8fb9\u7f18", L"3D\u908a\u7de3", L"3D \uac00\uc7a5\uc790\ub9ac" } },
        { L"PICTURE", { L"\u753b\u8cea\u8abf\u6574", L"IMAGEN", L"IMAGE", L"BILD", L"IMMAGINE", L"IMAGEM", L"\u56fe\u50cf", L"\u5f71\u50cf", L"\ud654\uba74" } },
        { L"ADVANCED", { L"\u753b\u8cea\u8a73\u7d30", L"AVANZADO", L"AVANC\u00c9", L"ERWEITERT", L"AVANZATE", L"AVAN\u00c7ADO", L"\u9ad8\u7ea7", L"\u9032\u968e", L"\uace0\uae09" } },
        { L"SOUND", { L"\u97f3\u58f0", L"SONIDO", L"SON", L"TON", L"AUDIO", L"SOM", L"\u58f0\u97f3", L"\u8072\u97f3", L"\uc0ac\uc6b4\ub4dc" } },
        { L"SOUND+", { L"\u97f3\u58f0\u8a73\u7d30", L"SONIDO+", L"SON+", L"TON+", L"AUDIO+", L"SOM+", L"\u58f0\u97f3+", L"\u8072\u97f3+", L"\uc0ac\uc6b4\ub4dc+" } },
        { L"EXTRAS", { L"\u753b\u8cea\u88dc\u6b63", L"EXTRAS", L"EXTRAS", L"EXTRAS", L"EXTRA", L"EXTRAS", L"\u589e\u5f3a", L"\u589e\u5f37", L"\ubd80\uac00 \uae30\ub2a5" } },
        { L"ANALOGUE", { L"\u30a2\u30ca\u30ed\u30b0", L"ANAL\u00d3GICO", L"ANALOGIQUE", L"ANALOG", L"ANALOGICO", L"ANAL\u00d3GICO", L"\u6a21\u62df", L"\u985e\u6bd4", L"\uc544\ub0a0\ub85c\uadf8" } },
        { L"DEPTH", { L"\u6df1\u5ea6\u8a2d\u5b9a", L"PROFUNDIDAD", L"PROFONDEUR", L"TIEFE", L"PROFONDIT\u00c0", L"PROFUNDIDADE", L"\u6df1\u5ea6", L"\u6df1\u5ea6", L"\uae4a\uc774" } },
        { L"MENU STYLE", { L"\u8868\u793a\u8a2d\u5b9a", L"ESTILO DEL MEN\u00da", L"STYLE DU MENU", L"MEN\u00dcSTIL", L"STILE MENU", L"ESTILO DO MENU", L"\u83dc\u5355\u6837\u5f0f", L"\u9078\u55ae\u6a23\u5f0f", L"\uba54\ub274 \uc2a4\ud0c0\uc77c" } },
        { L"INFORMATION", { L"\u60c5\u5831", L"INFORMACI\u00d3N", L"INFORMATIONS", L"INFORMATION", L"INFORMAZIONI", L"INFORMA\u00c7\u00d5ES", L"\u4fe1\u606f", L"\u8cc7\u8a0a", L"\uc815\ubcf4" } },

        // Live translation
        { L"OFFLINE", { L"\u30aa\u30d5\u30e9\u30a4\u30f3", L"SIN CONEXI\u00d3N", L"HORS LIGNE", L"OFFLINE", L"OFFLINE", L"OFFLINE", L"\u79bb\u7ebf", L"\u96e2\u7dda", L"\uc624\ud504\ub77c\uc778" } },
        { L"WHOLE SCREEN", { L"\u753b\u9762\u5168\u4f53", L"PANTALLA COMPLETA", L"\u00c9CRAN ENTIER", L"GANZER BILDSCHIRM", L"SCHERMO INTERO", L"ECR\u00c3 INTEIRO", L"\u6574\u4e2a\u5c4f\u5e55", L"\u6574\u500b\u87a2\u5e55", L"\uc804\uccb4 \ud654\uba74" } },
        { L"SUBTITLES", { L"\u5b57\u5e55", L"SUBT\u00cdTULOS", L"SOUS-TITRES", L"UNTERTITEL", L"SOTTOTITOLI", L"LEGENDAS", L"\u5b57\u5e55", L"\u5b57\u5e55", L"\uc790\ub9c9" } },
        { L"NOT INSTALLED", { L"\u672a\u30a4\u30f3\u30b9\u30c8\u30fc\u30eb", L"NO INSTALADO", L"NON INSTALL\u00c9", L"NICHT INSTALLIERT", L"NON INSTALLATO", L"N\u00c3O INSTALADO", L"\u672a\u5b89\u88c5", L"\u672a\u5b89\u88dd", L"\uc124\uce58 \uc548 \ub428" } },
        { L"NO KEY", { L"\u30ad\u30fc\u306a\u3057", L"SIN CLAVE", L"PAS DE CL\u00c9", L"KEIN SCHL\u00dcSSEL", L"NESSUNA CHIAVE", L"SEM CHAVE", L"\u65e0\u5bc6\u94a5", L"\u7121\u91d1\u9470", L"\ud0a4 \uc5c6\uc74c" } },
        { L"NO TEXT READER", { L"\u6587\u5b57\u8a8d\u8b58\u306a\u3057", L"SIN LECTOR DE TEXTO", L"PAS DE LECTEUR DE TEXTE", L"KEINE TEXTERKENNUNG", L"NESSUN LETTORE TESTO", L"SEM LEITOR DE TEXTO", L"\u65e0\u6587\u5b57\u8bc6\u522b", L"\u7121\u6587\u5b57\u8fa8\u8b58", L"\ubb38\uc790 \uc778\uc2dd \uc5c6\uc74c" } },
        { L"KEY REJECTED", { L"\u30ad\u30fc\u304c\u7121\u52b9", L"CLAVE RECHAZADA", L"CL\u00c9 REFUS\u00c9E", L"SCHL\u00dcSSEL ABGELEHNT", L"CHIAVE RIFIUTATA", L"CHAVE RECUSADA", L"\u5bc6\u94a5\u88ab\u62d2\u7edd", L"\u91d1\u9470\u906d\u62d2", L"\ud0a4 \uac70\ubd80\ub428" } },
        { L"NO INTERNET", { L"\u30cd\u30c3\u30c8\u63a5\u7d9a\u306a\u3057", L"SIN INTERNET", L"PAS D'INTERNET", L"KEIN INTERNET", L"NESSUNA CONNESSIONE", L"SEM INTERNET", L"\u65e0\u7f51\u7edc", L"\u7121\u7db2\u8def", L"\uc778\ud130\ub137 \uc5c6\uc74c" } },
        { L"LIMIT REACHED", { L"\u4e0a\u9650\u306b\u5230\u9054", L"L\u00cdMITE ALCANZADO", L"LIMITE ATTEINTE", L"LIMIT ERREICHT", L"LIMITE RAGGIUNTO", L"LIMITE ATINGIDO", L"\u5df2\u8fbe\u4e0a\u9650", L"\u5df2\u9054\u4e0a\u9650", L"\ud55c\ub3c4 \ub3c4\ub2ec" } },
        { L"Live translation", { L"\u30e9\u30a4\u30d6\u7ffb\u8a33", L"Traducci\u00f3n en vivo", L"Traduction en direct", L"Live-\u00dcbersetzung", L"Traduzione dal vivo", L"Tradu\u00e7\u00e3o ao vivo", L"\u5b9e\u65f6\u7ffb\u8bd1", L"\u5373\u6642\u7ffb\u8b6f", L"\uc2e4\uc2dc\uac04 \ubc88\uc5ed" } },
        { L"Translate into", { L"\u7ffb\u8a33\u5148", L"Traducir a", L"Traduire en", L"\u00dcbersetzen in", L"Traduci in", L"Traduzir para", L"\u7ffb\u8bd1\u4e3a", L"\u7ffb\u8b6f\u70ba", L"\ubc88\uc5ed\ud560 \uc5b8\uc5b4" } },
        { L"Translator", { L"\u7ffb\u8a33\u30a8\u30f3\u30b8\u30f3", L"Traductor", L"Traducteur", L"\u00dcbersetzer", L"Traduttore", L"Tradutor", L"\u7ffb\u8bd1\u5f15\u64ce", L"\u7ffb\u8b6f\u5f15\u64ce", L"\ubc88\uc5ed\uae30" } },
        { L"Read from", { L"\u8aad\u307f\u53d6\u308a\u7bc4\u56f2", L"Leer de", L"Lire depuis", L"Lesen aus", L"Leggi da", L"Ler de", L"\u8bfb\u53d6\u8303\u56f4", L"\u8b80\u53d6\u7bc4\u570d", L"\uc77d\uc744 \uc601\uc5ed" } },
        { L"Status", { L"\u72b6\u614b", L"Estado", L"\u00c9tat", L"Status", L"Stato", L"Estado", L"\u72b6\u6001", L"\u72c0\u614b", L"\uc0c1\ud0dc" } },
        { L"TRANSLATE", { L"\u7ffb\u8a33", L"TRADUCIR", L"TRADUIRE", L"\u00dcBERSETZEN", L"TRADURRE", L"TRADUZIR", L"\u7ffb\u8bd1", L"\u7ffb\u8b6f", L"\ubc88\uc5ed" } },
        { L"Paste key", { L"\u30ad\u30fc\u3092\u8cbc\u308a\u4ed8\u3051", L"Pegar clave", L"Coller la cl\u00e9", L"Schl\u00fcssel einf\u00fcgen", L"Incolla chiave", L"Colar chave", L"\u7c98\u8d34\u5bc6\u94a5", L"\u8cbc\u4e0a\u91d1\u9470", L"\ud0a4 \ubd99\uc5ec\ub123\uae30" } },
        { L"SAVED", { L"\u4fdd\u5b58\u6e08\u307f", L"GUARDADA", L"ENREGISTR\u00c9E", L"GESPEICHERT", L"SALVATA", L"GUARDADA", L"\u5df2\u4fdd\u5b58", L"\u5df2\u5132\u5b58", L"\uc800\uc7a5\ub428" } },
        { L"Translate from", { L"\u7ffb\u8a33\u5143", L"Traducir de", L"Traduire depuis", L"\u00dcbersetzen aus", L"Traduci da", L"Traduzir de", L"\u7ffb\u8bd1\u81ea", L"\u7ffb\u8b6f\u81ea", L"\uc6d0\ubcf8 \uc5b8\uc5b4" } },
        { L"Caption", { L"\u5b57\u5e55\u306e\u4f4d\u7f6e", L"Subt\u00edtulo", L"Sous-titre", L"Untertitel", L"Didascalia", L"Legenda", L"\u5b57\u5e55\u4f4d\u7f6e", L"\u5b57\u5e55\u4f4d\u7f6e", L"\uc790\ub9c9 \uc704\uce58" } },
        { L"BOTTOM", { L"\u4e0b", L"ABAJO", L"BAS", L"UNTEN", L"IN BASSO", L"EM BAIXO", L"\u5e95\u90e8", L"\u5e95\u90e8", L"\uc544\ub798" } },
        { L"TOP", { L"\u4e0a", L"ARRIBA", L"HAUT", L"OBEN", L"IN ALTO", L"EM CIMA", L"\u9876\u90e8", L"\u9802\u90e8", L"\uc704" } },
        { L"NO JAPANESE READER", { L"\u65e5\u672c\u8a9e\u8aad\u53d6\u306a\u3057", L"SIN LECTOR JAPON\u00c9S", L"PAS DE LECTEUR JAPONAIS", L"KEIN JAPANISCH-LESER", L"NESSUN LETTORE GIAPPONESE", L"SEM LEITOR JAPON\u00caS", L"\u65e0\u65e5\u8bed\u8bc6\u522b", L"\u7121\u65e5\u8a9e\u8fa8\u8b58", L"\uc77c\ubcf8\uc5b4 \uc778\uc2dd \uc5c6\uc74c" } },
        { L"NO ENGLISH READER", { L"\u82f1\u8a9e\u8aad\u53d6\u306a\u3057", L"SIN LECTOR INGL\u00c9S", L"PAS DE LECTEUR ANGLAIS", L"KEIN ENGLISCH-LESER", L"NESSUN LETTORE INGLESE", L"SEM LEITOR INGL\u00caS", L"\u65e0\u82f1\u8bed\u8bc6\u522b", L"\u7121\u82f1\u8a9e\u8fa8\u8b58", L"\uc601\uc5b4 \uc778\uc2dd \uc5c6\uc74c" } },
        { L"NO CHINESE READER", { L"\u4e2d\u56fd\u8a9e\u8aad\u53d6\u306a\u3057", L"SIN LECTOR CHINO", L"PAS DE LECTEUR CHINOIS", L"KEIN CHINESISCH-LESER", L"NESSUN LETTORE CINESE", L"SEM LEITOR CHIN\u00caS", L"\u65e0\u4e2d\u6587\u8bc6\u522b", L"\u7121\u4e2d\u6587\u8fa8\u8b58", L"\uc911\uad6d\uc5b4 \uc778\uc2dd \uc5c6\uc74c" } },
        { L"NO KOREAN READER", { L"\u97d3\u56fd\u8a9e\u8aad\u53d6\u306a\u3057", L"SIN LECTOR COREANO", L"PAS DE LECTEUR COR\u00c9EN", L"KEIN KOREANISCH-LESER", L"NESSUN LETTORE COREANO", L"SEM LEITOR COREANO", L"\u65e0\u97e9\u8bed\u8bc6\u522b", L"\u7121\u97d3\u8a9e\u8fa8\u8b58", L"\ud55c\uad6d\uc5b4 \uc778\uc2dd \uc5c6\uc74c" } },
        { L"UNDER TEXT", { L"\u6587\u5b57\u306e\u4e0b", L"BAJO EL TEXTO", L"SOUS LE TEXTE", L"UNTER DEM TEXT", L"SOTTO IL TESTO", L"SOB O TEXTO", L"\u6587\u5b57\u4e0b\u65b9", L"\u6587\u5b57\u4e0b\u65b9", L"\uae00\uc790 \uc544\ub798" } },
        { L"Reader", { L"\u8aad\u307f\u53d6\u308a", L"Lector", L"Lecteur", L"Leser", L"Lettore", L"Leitor", L"\u8bc6\u522b", L"\u8fa8\u8b58", L"\uc778\uc2dd" } },
        { L"WINDOWS", { L"WINDOWS", L"WINDOWS", L"WINDOWS", L"WINDOWS", L"WINDOWS", L"WINDOWS", L"WINDOWS", L"WINDOWS", L"WINDOWS" } },
        { L"CLOUD VISION", { L"CLOUD VISION", L"CLOUD VISION", L"CLOUD VISION", L"CLOUD VISION", L"CLOUD VISION", L"CLOUD VISION", L"CLOUD VISION", L"CLOUD VISION", L"CLOUD VISION" } },
        { L"AUTO (WINDOWS)", { L"\u81ea\u52d5 (WINDOWS)", L"AUTO (WINDOWS)", L"AUTO (WINDOWS)", L"AUTO (WINDOWS)", L"AUTO (WINDOWS)", L"AUTO (WINDOWS)", L"\u81ea\u52a8 (WINDOWS)", L"\u81ea\u52d5 (WINDOWS)", L"\uc790\ub3d9 (WINDOWS)" } },
        { L"AUTO (CLOUD VISION)", { L"\u81ea\u52d5 (CLOUD VISION)", L"AUTO (CLOUD VISION)", L"AUTO (CLOUD VISION)", L"AUTO (CLOUD VISION)", L"AUTO (CLOUD VISION)", L"AUTO (CLOUD VISION)", L"\u81ea\u52a8 (CLOUD VISION)", L"\u81ea\u52d5 (CLOUD VISION)", L"\uc790\ub3d9 (CLOUD VISION)" } },
        { L"NO GOOGLE KEY", { L"GOOGLE\u30ad\u30fc\u306a\u3057", L"SIN CLAVE DE GOOGLE", L"PAS DE CL\u00c9 GOOGLE", L"KEIN GOOGLE-SCHL\u00dcSSEL", L"NESSUNA CHIAVE GOOGLE", L"SEM CHAVE GOOGLE", L"\u65e0 GOOGLE \u5bc6\u94a5", L"\u7121 GOOGLE \u91d1\u9470", L"GOOGLE \ud0a4 \uc5c6\uc74c" } },
        { L"VISION NOT ENABLED", { L"VISION \u672a\u6709\u52b9", L"VISION NO ACTIVADO", L"VISION NON ACTIV\u00c9", L"VISION NICHT AKTIVIERT", L"VISION NON ATTIVO", L"VISION N\u00c3O ATIVADO", L"VISION \u672a\u542f\u7528", L"VISION \u672a\u555f\u7528", L"VISION \ubbf8\uc0ac\uc6a9" } },
        { L"VISION NEEDS BILLING", { L"VISION \u8981\u8acb\u6c42\u8a2d\u5b9a", L"VISION REQUIERE FACTURACI\u00d3N", L"VISION : FACTURATION REQUISE", L"VISION BRAUCHT ABRECHNUNG", L"VISION RICHIEDE FATTURAZIONE", L"VISION PRECISA DE FATURA\u00c7\u00c3O", L"VISION \u9700\u8981\u7ed3\u7b97", L"VISION \u9700\u8981\u5e33\u55ae", L"VISION \uacb0\uc81c \ud544\uc694" } },
        { L"TRANSLATE API NOT ENABLED", { L"\u7ffb\u8a33API\u672a\u6709\u52b9", L"API DE TRADUCCI\u00d3N NO ACTIVADA", L"API DE TRADUCTION NON ACTIV\u00c9E", L"\u00dcBERSETZUNGS-API NICHT AKTIV", L"API DI TRADUZIONE NON ATTIVA", L"API DE TRADU\u00c7\u00c3O N\u00c3O ATIVADA", L"\u7ffb\u8bd1 API \u672a\u542f\u7528", L"\u7ffb\u8b6f API \u672a\u555f\u7528", L"\ubc88\uc5ed API \ubbf8\uc0ac\uc6a9" } },
        { L"STARTING", { L"\u8d77\u52d5\u4e2d", L"INICIANDO", L"D\u00c9MARRAGE", L"STARTET", L"AVVIO", L"A INICIAR", L"\u542f\u52a8\u4e2d", L"\u555f\u52d5\u4e2d", L"\uc2dc\uc791 \uc911" } },
        { L"READER ERROR", { L"\u8aad\u307f\u53d6\u308a\u30a8\u30e9\u30fc", L"ERROR DEL LECTOR", L"ERREUR DU LECTEUR", L"LESEFEHLER", L"ERRORE LETTORE", L"ERRO DO LEITOR", L"\u8bc6\u522b\u9519\u8bef", L"\u8fa8\u8b58\u932f\u8aa4", L"\uc778\uc2dd \uc624\ub958" } },
        { L"TRANSLATOR NOT ANSWERING", { L"\u7ffb\u8a33\u304c\u5fdc\u7b54\u306a\u3057", L"EL TRADUCTOR NO RESPONDE", L"LE TRADUCTEUR NE R\u00c9POND PAS", L"\u00dcBERSETZER ANTWORTET NICHT", L"IL TRADUTTORE NON RISPONDE", L"O TRADUTOR N\u00c3O RESPONDE", L"\u7ffb\u8bd1\u65e0\u54cd\u5e94", L"\u7ffb\u8b6f\u7121\u56de\u61c9", L"\ubc88\uc5ed\uae30 \uc751\ub2f5 \uc5c6\uc74c" } },
        { L"Learning mode", { L"\u5b66\u7fd2\u30e2\u30fc\u30c9", L"Modo aprendizaje", L"Mode apprentissage", L"Lernmodus", L"Modalit\u00e0 studio", L"Modo de estudo", L"\u5b66\u4e60\u6a21\u5f0f", L"\u5b78\u7fd2\u6a21\u5f0f", L"\ud559\uc2b5 \ubaa8\ub4dc" } },
        { L"Word breakdown", { L"\u5358\u8a9e\u306e\u89e3\u8aac", L"Desglose de palabras", L"Mots un par un", L"Wort f\u00fcr Wort", L"Parola per parola", L"Palavra a palavra", L"\u9010\u8bcd\u89e3\u91ca", L"\u9010\u8a5e\u89e3\u91cb", L"\ub2e8\uc5b4 \ud480\uc774" } },
        { L"Area", { L"\u7bc4\u56f2", L"Zona", L"Zone", L"Bereich", L"Area", L"\u00c1rea", L"\u8303\u56f4", L"\u7bc4\u570d", L"\uc601\uc5ed" } },
        { L"PICKED", { L"\u6307\u5b9a", L"ELEGIDA", L"CHOISIE", L"GEW\u00c4HLT", L"SCELTA", L"ESCOLHIDA", L"\u5df2\u9009", L"\u5df2\u9078", L"\uc9c0\uc815\ub428" } },
        { L"GOOGLE (FREE)", { L"GOOGLE (\u7121\u6599)", L"GOOGLE (GRATIS)", L"GOOGLE (GRATUIT)", L"GOOGLE (GRATIS)", L"GOOGLE (GRATIS)", L"GOOGLE (GR\u00c1TIS)", L"GOOGLE (\u514d\u8d39)", L"GOOGLE (\u514d\u8cbb)", L"GOOGLE (\ubb34\ub8cc)" } },
        { L"GOOGLE BUSY (TRY LATER)", { L"GOOGLE\u6df7\u96d1\u4e2d", L"GOOGLE OCUPADO", L"GOOGLE OCCUP\u00c9", L"GOOGLE BESCH\u00c4FTIGT", L"GOOGLE OCCUPATO", L"GOOGLE OCUPADO", L"GOOGLE \u7e41\u5fd9", L"GOOGLE \u7e41\u5fd9", L"GOOGLE \ud63c\uc7a1" } },
        // Key guide
        { L"Select", { L"\u9078\u629e", L"Seleccionar", L"Choisir", L"W\u00e4hlen", L"Seleziona", L"Selecionar", L"\u9009\u62e9", L"\u9078\u64c7", L"\uc120\ud0dd" } },
        { L"Adjust", { L"\u8abf\u6574", L"Ajustar", L"R\u00e9gler", L"\u00c4ndern", L"Regola", L"Ajustar", L"\u8c03\u6574", L"\u8abf\u6574", L"\uc870\uc815" } },
        { L"Page", { L"\u30da\u30fc\u30b8", L"P\u00e1gina", L"Page", L"Seite", L"Pagina", L"P\u00e1gina", L"\u7ffb\u9875", L"\u7ffb\u9801", L"\ud398\uc774\uc9c0" } },
        { L"OK", { L"\u6c7a\u5b9a", L"Aceptar", L"OK", L"OK", L"OK", L"OK", L"\u786e\u5b9a", L"\u78ba\u5b9a", L"\ud655\uc778" } },
        { L"Close", { L"\u7d42\u4e86", L"Cerrar", L"Fermer", L"Schlie\u00dfen", L"Chiudi", L"Fechar", L"\u5173\u95ed", L"\u95dc\u9589", L"\ub2eb\uae30" } },
    };

    // Values made of a number and a word: the word part, by language.
    struct Suffix { const wchar_t* en; const wchar_t* t[9]; };
    const Suffix kSuffixes[] = {
        { L" A SEC", { L" \u56de/\u79d2", L" POR SEG", L" PAR SEC", L" PRO SEK", L" AL SEC", L" POR SEG", L" \u6b21/\u79d2", L" \u6b21/\u79d2", L" \ud68c/\ucd08" } },
    };

    const wchar_t* kLangNames[] = { L"AUTO", L"ENGLISH", L"\u65e5\u672c\u8a9e", L"ESPA\u00d1OL", L"FRAN\u00c7AIS", L"DEUTSCH", L"ITALIANO",
                                    L"PORTUGU\u00caS", L"\u7b80\u4f53\u4e2d\u6587", L"\u7e41\u9ad4\u4e2d\u6587", L"\ud55c\uad6d\uc5b4" };
}

int TvLanguageCount() { return (int)(sizeof(kLangNames) / sizeof(kLangNames[0])); }
const wchar_t* TvLanguageName(int i) { return kLangNames[i < 0 || i >= TvLanguageCount() ? 0 : i]; }

std::wstring TvTranslate(const std::wstring& en, int lang)
{
    // lang: 0 English, 1 Japanese, 2 Spanish, 3 French, 4 German, 5 Italian, 6 Portuguese,
    // 7 Simplified Chinese, 8 Traditional Chinese, 9 Korean.
    if (lang <= 0 || lang > 9 || en.empty()) return en;
    for (const Row& r : kRows)
        if (en == r.en) return r.t[lang - 1];
    for (const Suffix& s : kSuffixes)
    {
        const size_t n = wcslen(s.en);
        if (en.size() > n && en.compare(en.size() - n, n, s.en) == 0) return en.substr(0, en.size() - n) + s.t[lang - 1];
    }
    return en;
}
