// SPDX-License-Identifier: GPL-3.0-or-later
// AppCore.cpp — Interface du jeu d'échecs, commune à Windows et Linux
//
// Mise en page « logiciel de bureau », la même que celle du jeu de dames du même auteur :
//   barre de titre personnalisée avec menus intégrés (Partie, Édition, Affichage, Aide)
//   et boutons système ; barre de commandes à icônes ; échiquier à gauche ; panneau latéral
//   (joueurs, évaluation, liste des coups) ; barre d'état. Sous 1100 DIP de large, le panneau
//   passe en onglets et les commandes en icônes seules.
// Tout est dessiné en DIP à travers une toile abstraite (ui::Canvas) ; les services de la
// plateforme (fenêtre, minuteries, menus, presse-papiers, sons, transport HTTP) passent par
// ui::Host. Windows : windows/src/WinMain.cpp (Direct2D) ; Linux : linux/src/QtMain.cpp (Qt 6).
//
// Le moteur (core/engine) garde son état dans des variables globales : un seul fil peut y
// entrer. L'IA et l'analyse continue passent donc par UN fil de travail à la fois (worker_),
// toujours arrêté et rejoint avant d'en lancer un autre, et renvoient leur résultat par
// Host::post. Voir « Le moteur n'est pas réentrant » dans le README.
#include "AppCore.h"
// Adresse par défaut du serveur de jeu en ligne. Le dépôt public n'en contient qu'un exemple ;
// une installation la fixe dans core/net/serveur_local.h (hors de Git), par exemple :
//     #define ECHECS_SERVEUR_DEFAUT "https://mon-site.example/echecs/api.php"
#if __has_include("../../core/net/serveur_local.h")
#include "../../core/net/serveur_local.h"
#endif
#ifndef ECHECS_SERVEUR_DEFAUT
#define ECHECS_SERVEUR_DEFAUT "https://example.org/echecs/api.php"
#endif
#include "Lang.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "../../core/engine/board.h"
#include "../../core/engine/search.h"
#include "../../core/game/game.h"
#include "../../core/game/langue.h"
#include "../../core/net/online.h"
#include "../../core/net/reseau.h"
#include "../app/Settings.h"

#ifdef _WIN32
#define ECHECS_ABOUT_TITLE L"Échecs pour Windows 11"
#define ECHECS_ABOUT_UI L"Win32 + Direct2D"
#else
#define ECHECS_ABOUT_TITLE L"Échecs pour Linux"
#define ECHECS_ABOUT_UI L"Qt 6"
#endif

using namespace ui;
using Clock = std::chrono::steady_clock;

namespace {

// ===========================================================================
// Utilitaires
ColorF withAlpha(ColorF c, float a) { c.a = a; return c; }
ColorF brighten(ColorF c, float f) {
    c.r = std::min(1.f, c.r * f); c.g = std::min(1.f, c.g * f); c.b = std::min(1.f, c.b * f);
    return c;
}
RectF rect(float l, float t, float r, float b) { return RectF{ l, t, r, b }; }
PointF pt(float x, float y) { return PointF{ x, y }; }
RectF inflate(RectF r, float d) { return rect(r.left - d, r.top - d, r.right + d, r.bottom + d); }
bool contains(const RectF& r, float x, float y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }
float width(const RectF& r) { return r.right - r.left; }
float height(const RectF& r) { return r.bottom - r.top; }
Color other(Color c) { return c == WHITE ? BLACK : WHITE; }

// ===========================================================================
// Thème Windows 11 (Fluent) — mêmes valeurs que le jeu de dames
struct Tokens {
    ColorF mica, card, stroke, btnStroke, control, controlHover, text, text2, text3,
                 accent, onAccent, statusBg, rowSel, subtleHover, subtlePress, footer, overlay, cardAlt;
};
const Tokens DARK_TOKENS{ hex(0x202020), hex(0x2b2b2b), hex(0x383838), hex(0x454545), hex(0x2d2d2d), hex(0x353535),
                          hex(0xffffff), hex(0xc8c8c8), hex(0xa0a0a0), hex(0x60cdff), hex(0x00253a), hex(0x1b1b1b),
                          hex(0x60cdff, 0.16f), hex(0xffffff, 0.06f), hex(0xffffff, 0.04f), hex(0x202020),
                          hex(0x000000, 0.45f), hex(0x323232) };
const Tokens LIGHT_TOKENS{ hex(0xf3f3f3), hex(0xffffff), hex(0xe3e3e3), hex(0xd1d1d1), hex(0xffffff), hex(0xf6f6f6),
                           hex(0x1b1b1b), hex(0x5a5a5a), hex(0x6b6b6b), hex(0x005fb8), hex(0xffffff), hex(0xebebeb),
                           hex(0x005fb8, 0.10f), hex(0x000000, 0.045f), hex(0x000000, 0.03f), hex(0xf3f3f3),
                           hex(0x000000, 0.30f), hex(0xf7f7f7) };

struct BoardColors { ColorF light, dark, frame; };
struct BoardTheme  { const wchar_t* name; BoardColors mode[2]; };   // [0] clair, [1] sombre
// Les quatre premiers sont ceux de la version web et de l'ancienne interface (mêmes indices,
// donc un thème déjà choisi est conservé) ; « Brun » est le classique des sites d'échecs.
const BoardTheme BOARD_THEMES[] = {
    { L"Vert",  { { hex(0xeeeed2), hex(0x769656), hex(0x4a3a2a) }, { hex(0xc9c9ad), hex(0x5f7d45), hex(0x14100a) } } },
    { L"Bois",  { { hex(0xe8c99b), hex(0xa9703f), hex(0x5a3a22) }, { hex(0xc9ab80), hex(0x8a5a31), hex(0x1a120b) } } },
    { L"Bleu",  { { hex(0xdee3e6), hex(0x788a94), hex(0x4a5c68) }, { hex(0xb4bcc1), hex(0x5d6e78), hex(0x0f1a20) } } },
    { L"Gris",  { { hex(0xe6e6e6), hex(0x8f8f94), hex(0x5a5a5a) }, { hex(0xbdbdbd), hex(0x6f6f74), hex(0x1a1a1a) } } },
    { L"Brun",  { { hex(0xf0d9b5), hex(0xb58863), hex(0x6b4a2e) }, { hex(0xcbb594), hex(0x8f6a4b), hex(0x1d140c) } } },
};
constexpr int NUM_BOARD_THEMES = int(std::size(BOARD_THEMES));

const wchar_t* LEVEL_NAMES[] = { L"Débutant", L"Facile", L"Moyen", L"Avancé" };
constexpr int NUM_LEVELS = 4;
// Durée indicative de réflexion de l'IA par niveau (levelConfig dans core/game/game.cpp)
const wchar_t* LEVEL_HINTS[] = { L"0,1 s", L"0,2 s", L"1 s", L"≈ 3 s" };

constexpr int ANALYSIS_MAX_MS = 60000;   // l'analyse s'arrête d'elle-même après 1 minute
constexpr int ANALYSIS_MAX_DEPTH = 40;
constexpr int HINT_DEPTH = 8;            // profondeur minimale d'un indice

// Minuteries (identifiants transmis à Host::setTimer et rendus par AppCore::timer)
constexpr int TIMER_ANIM = 1;
constexpr int TIMER_HINT = 2;
constexpr int TIMER_CLOCK = 3;

constexpr float TITLE_H = 40, CMD_H = 48, STATUS_H = 30;
constexpr float MINI_H = 30;     // barre du mode mini

// Commandes (menus, raccourcis, boutons)
enum Cmd : unsigned {
    CMD_NONE = 0,
    CMD_NEW = 100, CMD_UNDO, CMD_MOVE_NOW, CMD_REDO, CMD_FLIP, CMD_HINT, CMD_SETTINGS, CMD_COPY_PGN, CMD_COPY_FEN, CMD_QUIT,
    CMD_FLIP_CONFIRMED, CMD_PASTE_FEN, CMD_ONLINE, CMD_ONLINE_LOBBY, CMD_ONLINE_DRAW_CLAIM, CMD_ONLINE_RESIGN, CMD_ONLINE_ACCEPT, CMD_ONLINE_DECLINE,
    CMD_ONLINE_RESIGN_CONFIRMED, CMD_NEW_CONFIRMED,
    CMD_LEVEL0 = 120,
    CMD_THEME0 = 130,          // Système, Clair, Sombre
    CMD_BOARD0 = 140,
    CMD_COORDS = 150, CMD_EVAL, CMD_BESTMOVE, CMD_ANIM, CMD_AUTOQUEEN, CMD_SOUND, CMD_MINI,
    CMD_RULES = 160, CMD_ABOUT,
};

// Zones cliquables
enum Hit : int {
    H_NONE = 0, H_CAPTION, H_MIN, H_MAX, H_CLOSE, H_MINI,
    H_MENU0 = 10,
    H_CMD_NEW = 20, H_CMD_UNDO, H_CMD_REDO, H_CMD_FLIP, H_CMD_HINT, H_CMD_LEVEL, H_CMD_SETTINGS, H_CMD_ONLINE,
    H_TAB0 = 30,
    H_MOVELIST = 40,
    H_SQUARE = 100,            // + case (0..63)
    H_PROMO = 180,             // + pièce proposée (0..3)
    H_DLG_RADIO = 200, H_DLG_SWATCH = 210, H_DLG_TOGGLE = 220, H_DLG_LEVEL = 230, H_DLG_LANGUAGE = 232,
    H_DLG_BTN0 = 240, H_DLG_INSIDE = 250, H_DLG_OUTSIDE = 251,
    H_ONL = 300,               // boutons du salon en ligne (+ index)
};

enum class Overlay { None, Settings, Message, Online, Promotion };
enum class JobKind { None, AiMove, Analysis };
enum class Icon { Plus, Undo, Redo, Flip, Bulb, Gear, Chevron, Draw, Flag, Globe };

const wchar_t* MENU_LABELS[4] = { L"Partie", L"Édition", L"Affichage", L"Aide" };
constexpr int NUM_TOGGLES = 6;

struct JobResult {
    uint64_t token;
    JobKind  kind;
    Move     best;
    int      scoreStm = 0;     // score du point de vue du camp au trait (analyse)
    int      depth = 0;
    uint64_t nodes = 0;
    uint64_t hash;
};

struct AnalysisInfo {
    bool     valid = false;
    uint64_t hash = 0;
    int      scoreWhite = 0;   // centipions, point de vue des Blancs
    int      mateWhite = 0;    // mat en N coups : > 0 les Blancs matent, < 0 les Noirs ; 0 sinon
    int      depth = 0;
    Move     best;
    uint64_t nodes = 0;
    int64_t  timeMs = 0;
};

struct InfoMsg {               // envoyé par le fil d'analyse à chaque profondeur terminée
    uint64_t token, hash;
    InfoRecherche info;
};

struct MessageBox2 {
    std::wstring title, body;
    std::wstring buttons[2];
    unsigned     actions[2] = { CMD_NONE, CMD_NONE };
};

// ===========================================================================
struct Layout {
    float W = 0, H = 0;
    bool  compact = false, flip = false;
    bool  cmdIconsOnly = false;      // barre d'outils sans libellés (fenêtre étroite ou langue longue)
    bool  showLevelLabel = true;     // « Niveau de l'IA » devant le sélecteur
    RectF title{}, appIcon{}, menus[4]{}, btnMin{}, btnMax{}, btnClose{};
    RectF cmdBar{}, cmd[8]{}, levelLabel{};   // cmd[7] : « Jouer en ligne » (entre Retourner et Indice)
    RectF boardArea{}, board{}, inner{};
    float sq = 0;
    RectF panel{}, players{}, eval{}, moves{}, tabs[3]{}, tabBody{};
    RectF status{};

    // Case (0 = a1 … 63 = h8) -> rectangle à l'écran ; Blancs en bas sauf si l'échiquier est retourné
    RectF squareRect(int s) const {
        const int f = fileOf(s), r = rankOf(s);
        const int col = flip ? 7 - f : f, row = flip ? r : 7 - r;
        const float x = inner.left + col * sq, y = inner.top + row * sq;
        return rect(x, y, x + sq, y + sq);
    }
    PointF center(int s) const {
        const RectF r = squareRect(s);
        return pt((r.left + r.right) / 2, (r.top + r.bottom) / 2);
    }
    int squareAtPoint(float x, float y) const {
        if (!contains(inner, x, y)) return -1;
        const int col = std::clamp(int((x - inner.left) / sq), 0, 7), row = std::clamp(int((y - inner.top) / sq), 0, 7);
        const int f = flip ? 7 - col : col, r = flip ? row : 7 - row;
        return square(f, r);
    }
};

struct DialogLayout {
    RectF box{}, radios[3]{}, swatches[NUM_BOARD_THEMES]{}, toggles[NUM_TOGGLES]{}, level{}, language{}, footer{}, btn[2]{};
    float y[5] = {};   // ordonnées des titres de section
};

struct Animation {
    bool       active = false;
    Board      before{};
    Move       move;
    Clock::time_point start;
    float      ms = 180.f;
};

// ---------------------------------------------------------------------------
// Petits sons générés en mémoire (WAV 16 bits mono)
std::vector<uint8_t> makeClickWav(std::initializer_list<float> startsMs, float freq) {
    const int rate = 22050, ms = 160;
    const int n = rate * ms / 1000;
    std::vector<int16_t> pcm(n, 0);
    for (float st : startsMs) {
        int s0 = int(st * rate / 1000);
        for (int i = 0; i < rate * 35 / 1000 && s0 + i < n; ++i) {
            float t = float(i) / rate;
            float v = std::sin(2 * 3.14159265f * freq * t) * std::exp(-t * 140.f) * 0.30f;
            pcm[s0 + i] = int16_t(std::clamp(pcm[s0 + i] + v * 32767.f, -32767.f, 32767.f));
        }
    }
    std::vector<uint8_t> wav(44 + n * 2);
    auto put32 = [&](size_t o, uint32_t v) { std::memcpy(&wav[o], &v, 4); };
    auto put16 = [&](size_t o, uint16_t v) { std::memcpy(&wav[o], &v, 2); };
    std::memcpy(&wav[0], "RIFF", 4); put32(4, uint32_t(36 + n * 2));
    std::memcpy(&wav[8], "WAVEfmt ", 8); put32(16, 16); put16(20, 1); put16(22, 1);
    put32(24, rate); put32(28, rate * 2); put16(32, 2); put16(34, 16);
    std::memcpy(&wav[36], "data", 4); put32(40, uint32_t(n * 2));
    std::memcpy(&wav[44], pcm.data(), n * 2);
    return wav;
}

// Même position (pièces et trait) : sert à reconnaître l'état du serveur en ligne, dont les
// compteurs de coups et la case de prise en passant ne suivent pas exactement les nôtres.
bool samePosition(const Board& a, const Board& b) {
    if (a.sideToMove != b.sideToMove) return false;
    for (int c = 0; c < COLOR_NB; ++c)
        for (int p = 0; p < PIECE_NB; ++p)
            if (a.pieces[c][p] != b.pieces[c][p]) return false;
    return true;
}

// Valeur matérielle classique, pour l'avantage affiché dans les cartes des joueurs
constexpr int PIECE_VALUE[PIECE_NB] = { 1, 3, 3, 5, 9, 0 };
int material(const Board& b, Color c) {
    int m = 0;
    for (int p = 0; p < PIECE_NB; ++p) m += PIECE_VALUE[p] * popCount(b.pieces[c][p]);
    return m;
}

// ===========================================================================
class App {
public:
    App(Host& host, Canvas& canvas);
    ~App();

    // Points d'entrée appelés par la plateforme (windows/src, linux/src)
    void start();                               // fenêtre créée
    void shutdown();                            // avant la destruction de la fenêtre
    void render();
    void mouseMove(float x, float y) { onMouseMove(x, y); }
    void mouseLeave();
    void mouseDown(float x, float y) { onClick(x, y); }
    void wheel(float notches);
    void key(int k, bool ctrl, bool shift) { onKey(k, ctrl, shift); }
    void character(wchar_t c);
    void timer(int id);
    void altMenu(int index) { if (overlay_ == Overlay::None) openMenu(index); }
    // Alt+lettre : chaque menu prend la première lettre de son libellé traduit qui n'est pas
    // déjà prise par un menu précédent (français : P, E, A, I ; anglais : G, E, V, H…)
    static wchar_t foldLetter(wchar_t c) {
        c = wchar_t(std::towlower(c));
        static const wchar_t* from = L"àâäáéèêëíìîïóòôöúùûüçñ";
        static const wchar_t* to   = L"aaaaeeeeiiiioooouuuucn";
        if (const wchar_t* f = std::wcschr(from, c)) c = to[f - from];
        return c;
    }
    bool altKey(wchar_t letter) {
        const wchar_t want = foldLetter(letter);
        std::wstring used;
        for (int i = 0; i < 4; ++i) {
            wchar_t mine = 0;
            for (const wchar_t* p = tr(MENU_LABELS[i]); *p && !mine; ++p) {
                const wchar_t c = foldLetter(*p);
                if (std::iswalpha(c) && used.find(c) == std::wstring::npos) mine = c;
            }
            used += mine;
            if (mine && mine == want) { altMenu(i); return true; }
        }
        return false;
    }
    // Mode mini (« incrustation ») : la fenêtre ne montre que l'échiquier sous une fine barre,
    // et reste au premier plan. Voir toggleMini().
    bool miniMode() const { return mini_; }
    void toggleMini();
    CaptionHit captionHit(float x, float y) const;
    void setCaptionHover(CaptionHit h);
    void setCaptionPressed(CaptionHit h);
    bool handCursor() const;
    void systemThemeChanged() { applyTheme(); }

private:
    Host&   host_;
    Canvas& cv_;
    bool    mini_ = false, miniExitPosted_ = false;
    // Fin de partie en mode mini : le résultat se lit dans la barre et la boîte de résultat
    // reste en attente ; elle s'affichera au retour à la fenêtre normale.
    bool    miniHoldsOverlay() const {
        return mini_ && overlay_ == Overlay::Message && (isOver() || online_.phase == OnlinePhase::Ended) &&
               !(online_.promptId && online_.promptSerial == msgSerial_);   // un défi reçu se montre tout de suite
    }
    void    drawMiniBar(const Layout& L);
    void    createFonts();
    void    onJobDone(const JobResult& res);
    void    onAnalysisInfo(const InfoMsg& info);

    // Camps : « Retourner l'échiquier » fait jouer les Noirs au joueur ; l'IA prend les Blancs.
    // En ligne : votre couleur est donnée par le serveur ; l'« IA » est alors l'adversaire distant.
    Color human() const { return onlineGame() ? online_.myColor : (settings_.flipped ? BLACK : WHITE); }
    Color ai() const { return other(human()); }
    bool  isOver() const { return estTermine(game_.etat()); }
    bool  humanWon() const {
        return (game_.etat() == GameState::MatBlancsGagnent && human() == WHITE) ||
               (game_.etat() == GameState::MatNoirsGagnent && human() == BLACK);
    }
    uint64_t posHash() const { return game_.board().hashKey; }

    // Thème
    bool isDark() const;
    const Tokens& tk() const { return isDark() ? DARK_TOKENS : LIGHT_TOKENS; }
    const BoardColors& boardColors() const { return BOARD_THEMES[settings_.boardTheme].mode[isDark() ? 1 : 0]; }
    void applyTheme();
    void applyLanguage();

    // Mise en page
    SizeF clientDip() const { return host_.clientSize(); }
    Layout computeLayout() const;
    DialogLayout dialogLayout() const;
    RectF messageBox() const;
    float measureText(const std::wstring& s, FontId f, float maxW) const;
    RectF promoRect(const Layout& L, int i) const;

    // Dessin
    void fill(const RectF& r, ColorF c);
    void fillRR(const RectF& r, float radius, ColorF c);
    void strokeRR(const RectF& r, float radius, ColorF c, float w = 1.f);
    void fillCircle(PointF p, float radius, ColorF c);
    void strokeCircle(PointF p, float radius, ColorF c, float w);
    void line(float x0, float y0, float x1, float y1, ColorF c, float w = 1.f);
    void text(const std::wstring& s, const RectF& r, FontId f, ColorF c,
              TextAlign align = TextAlign::Leading,
              ParaAlign palign = ParaAlign::Center, bool colorFont = false, bool wrap = false);
    void icon(Icon ic, float x, float y, ColorF c, float scale = 1.f);
    void shadow(const RectF& r, float radius, float spread, float alpha);

    void drawTitleBar(const Layout& L);
    void drawCommandBar(const Layout& L);
    void drawBoard(const Layout& L);
    void drawPiece(PointF c, float cell, PieceType p, Color col, float opacity = 1.f);
    void drawPromotion(const Layout& L);
    void drawPanel(const Layout& L);
    void drawPlayers(const RectF& r);
    void drawEval(const RectF& r);
    void drawMoves(const RectF& r, bool header);
    void drawStatus(const Layout& L);
    void drawSettings();
    void drawMessage();
    void drawToggle(PointF leftCenter, bool on, bool hover);
    void cmdButton(const RectF& r, Icon ic, const wchar_t* label, int id, bool enabled, bool primary, bool compact);

    // Saisie
    int  hitTest(float x, float y) const;
    void onMouseMove(float x, float y);
    void onClick(float x, float y);
    void onKey(int key, bool ctrl, bool shift);
    void onSquare(int sq);
    void tryMove(int from, int to);
    bool humanTurn() const;
    bool interactive() const;
    void openMenu(int index);
    unsigned popupLevelMenu(const RectF& anchor, int current);

    // Commandes
    void execute(unsigned cmd);
    bool enabled(unsigned cmd) const;
    void newGame(const std::string* fen = nullptr);
    void undo();
    void redo();
    void hint();

    // --- Jeu en ligne (serveur api.php de la version web, fil réseau de core/net) ---
    enum class OnlinePhase { Off, Connecting, Lobby, Waiting, Playing, Ended };
    struct OnlineState {
        OnlinePhase phase = OnlinePhase::Off;
        InstantaneReseau snap;                   // dernier instantané du fil réseau
        int gameId = 0;
        Color myColor = WHITE;
        bool synced = false;                     // première position de la partie reçue
        bool colorKnown = false;                 // couleur reçue du serveur (état de la partie lu)
        std::string opponent;
        bool sending = false;                    // coup envoyé, position du serveur attendue
        Clock::time_point sentAt{};
        std::string challengeTo;
        int declinedId = 0;                      // défi refusé, à ne plus afficher
        bool editing = false;                    // écran de connexion : saisie du pseudo et du serveur
        int focus = 0;                           // champ actif : 0 pseudo, 1 serveur (Tab pour changer)
        std::wstring edit, editServer, note, endText;
        bool endShown = false;
        bool promptAnswered = false;             // réponse déjà envoyée au serveur pour ce défi
        int promptId = 0;                        // défi déjà annoncé par une boîte pendant le jeu solo
        unsigned promptSerial = 0;               // numéro de cette boîte (voir msgSerial_)
    } online_;
    unsigned msgSerial_ = 0;                     // incrémenté à chaque boîte de message affichée
    // Inscrit au salon, fenêtre du salon fermée : on joue contre l'ordinateur en attendant un défi.
    bool onlineWaitingInBackground() const {
        return (online_.phase == OnlinePhase::Lobby || online_.phase == OnlinePhase::Waiting) && overlay_ != Overlay::Online;
    }
    void onlineChallengePrompt();
    void onlineBackground();
    std::unique_ptr<online::Transport> transport_;
    std::unique_ptr<Reseau> net_;
    std::string netUrl_;
    struct OnlineButton { RectF r; int kind; int index; };
    struct OnlineLayout {
        RectF box{}, footer{}, field{}, server{}, note{}, banner{}, listHead{};
        float listTop = 0, rowH = 40;
        int rows = 0;
        std::vector<OnlineButton> buttons;
    };
    bool onlineGame() const { return online_.phase == OnlinePhase::Playing || online_.phase == OnlinePhase::Ended; }
    bool onlinePlaying() const { return online_.phase == OnlinePhase::Playing; }
    void onlineOpen();
    void onlineConnect();
    void onlineClose();
    void onNetUpdate();
    void onlineEnterGame();
    void onlinePosition();
    void onlineEnd();
    void onlineClick(int h);
    void onlineChar(wchar_t c);
    void onlineValidatePseudo();
    void onlineStartEdit();
    std::wstring onlineServer() const {
        return settings_.onlineServer.empty() ? fromUtf8(urlServerDefault()) : settings_.onlineServer;
    }
    static std::string urlServerDefault() { return ECHECS_SERVEUR_DEFAUT; }
    std::wstring netErrorText(const std::string& why) const;
    OnlineLayout onlineLayout() const;
    void drawOnline();

    // Évaluation et meilleur coup : mêmes réglages en solo et en ligne (analyse pendant votre tour)
    bool analysisWanted() const { return settings_.showEval || settings_.showBestMove; }
    // Meilleur coup affiché en continu (option) : pas pendant une sélection, et plus du tout pour ce
    // tour dès que le joueur a sélectionné une pièce (il revient au tour suivant, ou avec Indice)
    bool bestMoveVisible() const {
        return settings_.showBestMove && analysis_.valid && analysis_.hash == posHash() && analysis_.best.from >= 0
            && selected_ < 0 && bestHiddenHash_ != posHash();
    }
    bool bestShown() const { return (hintShown_ || bestMoveVisible()) && selected_ < 0 && humanTurn(); }
    const Move& shownBest() const { return hintShown_ ? hintMove_ : analysis_.best; }
    // Sélection d'une pièce par le joueur : elle seule est mise en évidence (en vert)
    void selectPiece(int s) {
        selected_ = s;
        hintShown_ = false;
        bestHiddenHash_ = posHash();
    }
    void openSettings();
    void showMessage(const std::wstring& title, const std::wstring& body,
                     const std::wstring& b0, unsigned a0, const std::wstring& b1 = L"", unsigned a1 = CMD_NONE);
    void copyText(const std::wstring& s);
    void flash(const std::wstring& s, int ms = 2400) { hint_ = s; host_.setTimer(TIMER_HINT, ms); }
    std::wstring moveText(const Move& m) const;          // notation dans la position courante
    std::wstring pgn() const;
    std::wstring scoreText(int scoreWhite, int mateWhite) const;

    // Partie
    void playMove(const Move& m, bool send = true);
    void finishAnimation();
    void afterMove();
    void showResult();
    void startJob(JobKind kind);
    void cancelJob();
    void playSound(bool capture);
    std::wstring statusText(ColorF& dot) const;
    std::wstring clockText() const;

    FontId fCaption_ = 0, fMenu_ = 0, fBody_ = 0, fBodySemi_ = 0, fSmall_ = 0, fBig_ = 0, fDlgTitle_ = 0, fBadge_ = 0;
    FontId fCoord_ = 0, fCaptured_ = 0;

    Settings settings_;
    Settings draft_;          // copie éditée dans la boîte Paramètres
    Game     game_;
    std::thread worker_;
    std::shared_ptr<std::atomic<bool>> jobCancel_;   // arrêt de la recherche en cours (armé avant son lancement)
    uint64_t jobToken_ = 0;
    JobKind  jobKind_ = JobKind::None;
    bool     analysedSinceAi_ = false;   // l'analyse a rempli la table de transposition
    bool     boardFromOnline_ = false;   // l'échiquier montre (encore) une partie en ligne
    bool     hintPending_ = false;
    AnalysisInfo analysis_;
    bool     hintShown_ = false;
    Move     hintMove_;

    std::vector<std::vector<Move>> redo_;
    Animation anim_;
    int  selected_ = -1;
    int  promoFrom_ = -1, promoTo_ = -1;   // promotion en attente du choix de la pièce
    uint64_t bestHiddenHash_ = 0;   // position où le joueur a masqué le meilleur coup (en sélectionnant)
    int  hover_ = H_NONE;
    int  ncHover_ = H_NONE, ncPressed_ = H_NONE;
    Overlay overlay_ = Overlay::None;
    MessageBox2 msg_;
    bool resultShown_ = false;
    std::wstring hint_;
    int  tab_ = 0;
    float moveScroll_ = 0;
    bool  scrollToEnd_ = true;
    Clock::time_point gameStart_ = Clock::now(), gameEnd_{};
    std::vector<uint8_t> sndMove_, sndCapture_;
};

// ===========================================================================
// Ressources
App::App(Host& host, Canvas& canvas) : host_(host), cv_(canvas) {
    settings_.load();
    settings_.boardTheme = std::clamp(settings_.boardTheme, 0, NUM_BOARD_THEMES - 1);
    settings_.level = std::clamp(settings_.level, 0, NUM_LEVELS - 1);
    settings_.themeMode = std::clamp(settings_.themeMode, 0, 2);
    settings_.language = std::clamp(settings_.language, 0, 5);
    applyLanguage();
    game_.setNiveau(Level(settings_.level));
    game_.nouvellePartie(human());
    createFonts();
    sndMove_ = makeClickWav({ 0.f }, 700.f);
    sndCapture_ = makeClickWav({ 0.f, 70.f }, 520.f);
}

App::~App() {
    cancelJob();
}

void App::createFonts() {
    fCaption_  = cv_.font(12, FontWeight::Normal);
    fMenu_     = cv_.font(13, FontWeight::Normal);
    fBody_     = cv_.font(14, FontWeight::Normal);
    fBodySemi_ = cv_.font(14, FontWeight::SemiBold);
    fSmall_    = cv_.font(12, FontWeight::Normal);
    fBig_      = cv_.font(20, FontWeight::SemiBold);
    fDlgTitle_ = cv_.font(20, FontWeight::SemiBold);
    fBadge_    = cv_.font(11, FontWeight::SemiBold);
}

// Langue de l'interface, et lettres des pièces dans la notation (C, F, T, D, R en français ;
// N, B, R, Q, K en anglais…), qui viennent de core/game/langue.cpp
void App::applyLanguage() {
    setLanguagePreference(settings_.language);
    Langue l = Langue::EN;
    switch (currentLanguage()) {
    case Language::French:  l = Langue::FR; break;
    case Language::Spanish: l = Langue::ES; break;
    case Language::German:  l = Langue::DE; break;
    case Language::Italian: l = Langue::IT; break;
    default: break;
    }
    definirLangue(l);
}

// ===========================================================================
// Thème
bool App::isDark() const {
    if (settings_.themeMode == 1) return false;
    if (settings_.themeMode == 2) return true;
    return host_.systemDarkMode();
}

void App::applyTheme() {
    host_.themeChanged(isDark());
    host_.invalidate();
}

// ===========================================================================
// Primitives
void App::fill(const RectF& r, ColorF c) { cv_.fillRect(r, c); }
void App::fillRR(const RectF& r, float radius, ColorF c) { cv_.fillRoundRect(r, radius, c); }
void App::strokeRR(const RectF& r, float radius, ColorF c, float w) {
    cv_.strokeRoundRect(rect(r.left + w / 2, r.top + w / 2, r.right - w / 2, r.bottom - w / 2), radius, c, w);
}
void App::fillCircle(PointF p, float radius, ColorF c) { cv_.fillEllipse(p, radius, radius, c); }
void App::strokeCircle(PointF p, float radius, ColorF c, float w) { cv_.strokeEllipse(p, radius, radius, c, w); }
void App::line(float x0, float y0, float x1, float y1, ColorF c, float w) { cv_.line(pt(x0, y0), pt(x1, y1), c, w); }
void App::text(const std::wstring& s, const RectF& r, FontId f, ColorF c, TextAlign align, ParaAlign palign,
               bool colorFont, bool wrap) {
    if (s.empty()) return;
    cv_.text(s, r, f, c, align, palign, wrap, colorFont);
}
float App::measureText(const std::wstring& s, FontId f, float maxW) const {
    return cv_.measure(s, f, maxW, true).height;
}
void App::shadow(const RectF& r, float radius, float spread, float alpha) {
    const int layers = 8;
    for (int i = layers; i >= 1; --i) {
        float e = spread * i / layers;
        RectF s = rect(r.left - e, r.top - e + spread * 0.35f, r.right + e, r.bottom + e + spread * 0.35f);
        fillRR(s, radius + e, hex(0, alpha / layers));
    }
}

// Pièce : glyphe plein, mêmes couleurs que la version web (corps clair cerné de sombre pour les
// Blancs, corps noir cerné de gris clair pour les Noirs). 'cell' : côté de la case.
void App::drawPiece(PointF c, float cell, PieceType p, Color col, float opacity) {
    if (p == NO_PIECE) return;
    const float em = cell * 0.72f;
    const float sw = std::max(1.f, em / 32.f);
    if (col == WHITE) cv_.chessPiece(int(p), c, em, hex(0xf8fafc), hex(0x1f2937), sw, hex(0, 0.45f), opacity);
    else              cv_.chessPiece(int(p), c, em, hex(0x111827), hex(0xc2c7d0), sw, hex(0xffffff, 0.22f), opacity);
}

// Icônes au trait (grille 16×16), même dessin que le jeu de dames
void App::icon(Icon ic, float x, float y, ColorF c, float k) {
    const float w = 1.35f;
    auto P = [&](float px, float py) { return pt(x + px * k, y + py * k); };
    auto L = [&](float a, float b, float cc, float d) { cv_.line(P(a, b), P(cc, d), c, w); };
    auto thick = [&](float a, float b, float cc, float d) { cv_.line(P(a, b), P(cc, d), c, 1.6f); };
    // Arc de cercle en polyligne (angles en degrés, y vers le bas)
    auto arc = [&](float cx, float cy, float radius, float a0, float a1) {
        const int n = 16;
        PointF pts[n + 1];
        for (int i = 0; i <= n; ++i) {
            const float r = (a0 + (a1 - a0) * i / n) * 3.14159265f / 180.f;
            pts[i] = P(cx + radius * std::cos(r), cy + radius * std::sin(r));
        }
        cv_.polyline(pts, n + 1, c, w);
    };
    switch (ic) {
    case Icon::Plus:
        thick(8, 3, 8, 13);
        thick(3, 8, 13, 8);
        break;
    case Icon::Undo:
        L(2.5f, 6, 10, 6); arc(10, 9.5f, 3.5f, -90, 90);
        L(10, 13, 6.5f, 13); L(5.5f, 3, 2.5f, 6); L(2.5f, 6, 5.5f, 9);
        break;
    case Icon::Redo:
        L(13.5f, 6, 6, 6); arc(6, 9.5f, 3.5f, 270, 90);
        L(6, 13, 9.5f, 13); L(10.5f, 3, 13.5f, 6); L(13.5f, 6, 10.5f, 9);
        break;
    case Icon::Draw:   // « = » : nulle
        thick(3.5f, 6, 12.5f, 6);
        thick(3.5f, 10, 12.5f, 10);
        break;
    case Icon::Globe: {   // globe : jeu en ligne
        arc(8, 8, 6, 0, 360);
        L(2, 8, 14, 8);                          // équateur
        L(8, 2, 8, 14);                          // méridien central
        PointF pts[17];
        for (int side = -1; side <= 1; side += 2) {
            for (int i = 0; i <= 16; ++i) {
                const float t = (-90.f + 180.f * i / 16) * 3.14159265f / 180.f;
                pts[i] = P(8 + side * 3.f * std::cos(t), 8 + 6.f * std::sin(t));
            }
            cv_.polyline(pts, 17, c, w);
        }
        break;
    }
    case Icon::Flag:   // drapeau : abandon
        L(4, 2, 4, 14);
        L(4, 2.5f, 12.5f, 5.25f); L(12.5f, 5.25f, 4, 8);
        break;
    case Icon::Flip: {
        arc(8, 8, 5.5f, 190, 320);
        arc(8, 8, 5.5f, 10, 140);
        const float a = 190 * 3.14159265f / 180, b = 10 * 3.14159265f / 180;
        const float ax = 8 + 5.5f * std::cos(a), ay = 8 + 5.5f * std::sin(a);
        const float bx = 8 + 5.5f * std::cos(b), by = 8 + 5.5f * std::sin(b);
        L(ax, ay, ax - 2.2f, ay - 2.6f); L(ax, ay, ax + 2.6f, ay - 1.6f);
        L(bx, by, bx + 2.2f, by + 2.6f); L(bx, by, bx - 2.6f, by + 1.6f);
        break;
    }
    case Icon::Bulb:
        cv_.strokeEllipse(P(8, 6), 4.3f * k, 4.3f * k, c, w);
        L(6, 10, 6, 12); L(10, 10, 10, 12); L(6, 12.2f, 10, 12.2f); L(6.5f, 14.4f, 9.5f, 14.4f);
        break;
    case Icon::Gear:
        cv_.strokeEllipse(P(8, 8), 2.3f * k, 2.3f * k, c, w);
        cv_.strokeEllipse(P(8, 8), 4.6f * k, 4.6f * k, c, w);
        for (int i = 0; i < 8; ++i) {
            float a = i * 3.14159265f / 4;
            L(8 + std::cos(a) * 4.6f, 8 + std::sin(a) * 4.6f, 8 + std::cos(a) * 6.6f, 8 + std::sin(a) * 6.6f);
        }
        break;
    case Icon::Chevron:
        L(4, 6, 8, 10); L(8, 10, 12, 6);
        break;
    }
}

// ===========================================================================
// Mise en page
Layout App::computeLayout() const {
    Layout L;
    SizeF sz = clientDip();
    L.W = sz.width; L.H = sz.height;
    L.compact = L.W < 1100;
    L.flip = human() == BLACK;

    if (mini_) {
        // Mode mini : une fine barre (état de la partie, « agrandir », « fermer ») et l'échiquier
        // dans tout le reste de la fenêtre. Les autres zones restent vides : rien ne s'y dessine
        // et aucun clic ne peut les atteindre.
        L.compact = true;
        L.title = rect(0, 0, L.W, MINI_H);
        L.btnClose = rect(L.W - 34, 0, L.W, MINI_H);
        L.btnMax = rect(L.W - 68, 0, L.W - 34, MINI_H);      // « agrandir » : retour à la fenêtre normale
        L.boardArea = rect(0, MINI_H, L.W, L.H);
        const float mpad = 4.f;
        float mbs = std::max(120.f, std::min(width(L.boardArea), height(L.boardArea)) - 2 * mpad);
        const float mx = std::floor((L.W - mbs) / 2), my = std::floor(MINI_H + (height(L.boardArea) - mbs) / 2);
        L.board = rect(mx, my, mx + mbs, my + mbs);
        const float mfp = std::max(3.f, std::round(mbs * 0.012f));
        L.inner = rect(L.board.left + mfp, L.board.top + mfp, L.board.right - mfp, L.board.bottom - mfp);
        L.sq = width(L.inner) / 8.f;
        return L;
    }

    // Barre de titre
    L.title = rect(0, 0, L.W, TITLE_H);
    L.appIcon = rect(12, 8, 36, 32);
    float x = 104;
    // Largeur de chaque menu d'après son libellé traduit (« Bearbeiten » est plus long qu'« Édition »)
    for (int i = 0; i < 4; ++i) {
        const float mw = std::max(44.f, cv_.measure(tr(MENU_LABELS[i]), fMenu_, 400, false).width + 24.f);
        L.menus[i] = rect(x, 4, x + mw, TITLE_H - 4);
        x += mw + 2;
    }
    L.btnClose = rect(L.W - 46, 0, L.W, TITLE_H);
    L.btnMax = rect(L.W - 92, 0, L.W - 46, TITLE_H);
    L.btnMin = rect(L.W - 138, 0, L.W - 92, TITLE_H);

    // Barre de commandes
    L.cmdBar = rect(0, TITLE_H, L.W, TITLE_H + CMD_H);
    const float cy0 = TITLE_H + 6, cy1 = TITLE_H + 42;
    // Largeur des boutons d'après leur libellé traduit : icône (36) + texte + marge (16).
    // Ordre à l'écran : Nouvelle partie | Annuler, Rétablir | Retourner, Jouer en ligne, Indice
    const int order[6] = { 0, 1, 2, 3, 7, 4 };
    const wchar_t* cmdLabels[8] = { L"Nouvelle partie", onlineGame() ? L"Réclamer la nulle" : L"Annuler",
                                    onlineGame() ? L"Abandonner" : L"Rétablir", L"Retourner l'échiquier", L"Indice",
                                    nullptr, nullptr, L"Jouer en ligne" };
    // À droite d'abord : paramètres, sélecteur de niveau et son libellé
    L.cmd[6] = rect(L.W - 12 - 36, cy0, L.W - 12, cy1);                     // Paramètres
    const float lw = L.compact ? 130.f : 150.f;
    L.cmd[5] = rect(L.cmd[6].left - 6 - lw, cy0 + 2, L.cmd[6].left - 6, cy1 - 2);   // Niveau
    const float levelLabelW = cv_.measure(tr(L"Niveau de l'IA"), fMenu_, 300, false).width;
    L.levelLabel = rect(L.cmd[5].left - 8 - levelLabelW - 4, cy0, L.cmd[5].left - 8, cy1);

    // Puis les boutons, de gauche à droite. Si leurs libellés (selon la langue) ne tiennent pas
    // avant le niveau, on masque d'abord « Niveau de l'IA », puis on passe aux icônes seules.
    auto placeButtons = [&](bool iconsOnly) {
        float bx = 12;
        for (int k = 0; k < 6; ++k) {
            const int i = order[k];
            const float w = iconsOnly ? 40.f
                : std::max(i == 0 ? 120.f : 80.f, cv_.measure(tr(cmdLabels[i]), i == 0 ? fBodySemi_ : fBody_, 400, false).width + 52.f);
            L.cmd[i] = rect(bx, cy0, bx + w, cy1);
            bx += w + ((i == 0 || i == 2) ? 13.f : 4.f);   // séparateurs après « Nouvelle partie » et « Rétablir »
        }
        return L.cmd[4].right;   // « Indice » est le dernier bouton
    };
    L.cmdIconsOnly = L.compact;
    L.showLevelLabel = !L.compact;
    const float end = placeButtons(L.cmdIconsOnly);
    if (!L.cmdIconsOnly && end > L.levelLabel.left - 16) {
        L.showLevelLabel = false;
        if (end > L.cmd[5].left - 16) { L.cmdIconsOnly = true; placeButtons(true); }
    }

    // Barre d'état
    L.status = rect(0, L.H - STATUS_H, L.W, L.H);

    // Contenu
    const float top = TITLE_H + CMD_H, bottom = L.H - STATUS_H;
    const float panelW = L.compact ? 300.f : 360.f;
    L.boardArea = rect(0, top, L.W - panelW, bottom);
    const float pad = L.compact ? 14.f : 20.f;
    float bs = std::min(width(L.boardArea), height(L.boardArea)) - 2 * pad;
    bs = std::max(bs, 200.f);
    const float bx = std::floor(L.boardArea.left + (width(L.boardArea) - bs) / 2);
    const float by = std::floor(L.boardArea.top + (height(L.boardArea) - bs) / 2);
    L.board = rect(bx, by, bx + bs, by + bs);
    const float fp = std::max(6.f, std::round(bs * 0.0156f));
    L.inner = rect(L.board.left + fp, L.board.top + fp, L.board.right - fp, L.board.bottom - fp);
    L.sq = width(L.inner) / 8.f;

    const float pr = L.compact ? 14.f : 16.f;
    L.panel = rect(L.W - panelW, top + pr, L.W - pr, bottom - pr);
    if (!L.compact) {
        float y = L.panel.top;
        L.players = rect(L.panel.left, y, L.panel.right, y + 132);
        y = L.players.bottom + 12;
        if (analysisWanted()) {
            L.eval = rect(L.panel.left, y, L.panel.right, y + (settings_.showEval ? 96 : 68));
            y = L.eval.bottom + 12;
        }
        L.moves = rect(L.panel.left, y, L.panel.right, L.panel.bottom);
    } else {
        const float tw[3] = { 74, 74, 84 };
        float tx = L.panel.left + 8;
        for (int i = 0; i < 3; ++i) { L.tabs[i] = rect(tx, L.panel.top + 6, tx + tw[i], L.panel.top + 44); tx += tw[i] + 4; }
        L.tabBody = rect(L.panel.left, L.panel.top + 45, L.panel.right, L.panel.bottom);
        L.moves = L.tabBody;
    }
    return L;
}

// Choix de la pièce de promotion : colonne de quatre cases (dame, tour, fou, cavalier) qui part
// de la case d'arrivée vers le centre de l'échiquier, comme sur les sites d'échecs
RectF App::promoRect(const Layout& L, int i) const {
    const RectF t = L.squareRect(promoTo_);
    const bool down = t.top < (L.inner.top + L.inner.bottom) / 2;
    const float dy = (down ? 1.f : -1.f) * L.sq * float(i);
    return rect(t.left, t.top + dy, t.right, t.bottom + dy);
}

DialogLayout App::dialogLayout() const {
    DialogLayout D;
    SizeF sz = clientDip();
    const float w = std::min(560.f, sz.width - 32), h = std::min(698.f, sz.height - 24);
    const float x = std::floor((sz.width - w) / 2), y = std::floor((sz.height - h) / 2);
    D.box = rect(x, y, x + w, y + h);
    const float l = x + 24, r = x + w - 24;
    float cy = y + 24 + 28 + 16;
    D.y[0] = cy;                                          // Thème de l'application
    cy += 26;
    for (int i = 0; i < 3; ++i) D.radios[i] = rect(l + i * 120.f, cy, l + i * 120.f + 112, cy + 24);
    cy += 24 + 16;
    D.y[1] = cy;                                          // Couleur de l'échiquier
    cy += 26;
    const float sw = (r - l - (NUM_BOARD_THEMES - 1) * 8) / NUM_BOARD_THEMES;
    for (int i = 0; i < NUM_BOARD_THEMES; ++i) D.swatches[i] = rect(l + i * (sw + 8), cy, l + i * (sw + 8) + sw, cy + 76);
    cy += 76 + 16;
    D.y[2] = cy;                                          // Échiquier et aides
    cy += 26;
    for (int i = 0; i < NUM_TOGGLES; ++i) { D.toggles[i] = rect(l, cy, r, cy + 36); cy += 38; }
    cy += 14;
    D.y[3] = cy;                                          // Niveau
    D.level = rect(r - 160, cy + 4, r, cy + 36);
    cy += 46;
    D.y[4] = cy;                                          // Langue
    D.language = rect(r - 160, cy + 4, r, cy + 36);
    D.footer = rect(x, D.box.bottom - 70, x + w, D.box.bottom);
    D.btn[0] = rect(r - 248, D.footer.top + 18, r - 128, D.footer.top + 52);
    D.btn[1] = rect(r - 120, D.footer.top + 18, r, D.footer.top + 52);
    return D;
}

RectF App::messageBox() const {
    SizeF sz = clientDip();
    const float w = std::min(460.f, sz.width - 32);
    float bodyH = measureText(msg_.body, fBody_, w - 48);
    float h = 24 + 28 + 12 + bodyH + 28 + 70;
    float x = std::floor((sz.width - w) / 2), y = std::floor((sz.height - h) / 2);
    return rect(x, y, x + w, y + h);
}

// ===========================================================================
// Rendu
void App::render() {
    const Layout L = computeLayout();
    const Tokens& T = tk();
    cv_.clear(T.mica);
    if (mini_) {
        // Une boîte de dialogue (fin de partie, défi reçu, paramètres…) n'a pas la place de
        // s'afficher en mode mini : on revient à la fenêtre normale, où elle apparaîtra. Le
        // choix de la promotion, lui, se fait sur l'échiquier et reste en mode mini.
        // La boîte de fin de partie fait exception : le résultat est dans la barre, et elle
        // attendra le retour à la fenêtre normale (miniHoldsOverlay).
        if (overlay_ != Overlay::None && overlay_ != Overlay::Promotion && !miniHoldsOverlay() && !miniExitPosted_) {
            miniExitPosted_ = true;
            host_.post([this] { miniExitPosted_ = false; if (mini_) toggleMini(); });
        }
        drawMiniBar(L);
        drawBoard(L);
        if (overlay_ == Overlay::Promotion) drawPromotion(L);
        return;
    }
    drawTitleBar(L);
    drawCommandBar(L);
    drawBoard(L);
    drawPanel(L);
    drawStatus(L);
    if (overlay_ == Overlay::Promotion) drawPromotion(L);
    else if (overlay_ == Overlay::Settings) drawSettings();
    else if (overlay_ == Overlay::Message) drawMessage();
    else if (overlay_ == Overlay::Online) drawOnline();
}

void App::toggleMini() {
    mini_ = !mini_;
    hover_ = H_NONE;
    ncHover_ = ncPressed_ = H_NONE;
    host_.setMiniMode(mini_);      // taille réduite et premier plan, ou retour à la fenêtre normale
    host_.invalidate();
}

void App::drawMiniBar(const Layout& L) {
    const Tokens& T = tk();
    fill(L.title, T.statusBg);
    // État de la partie, comme dans la barre d'état (sans la parenthèse d'aide du niveau Avancé)
    ColorF dot;
    std::wstring st = statusText(dot);
    const size_t par = st.find(L" (");
    if (par != std::wstring::npos) st = st.substr(0, par);
    fillCircle(pt(13, MINI_H / 2), 4, dot);
    text(st, rect(24, 0, L.btnMax.left - 4, MINI_H), fSmall_, host_.isActive() ? T.text : T.text2);

    // « Agrandir » : retour à la fenêtre normale (un petit cadre dans un grand)
    {
        const bool hov = hover_ == H_MINI;
        if (hov) fill(L.btnMax, T.subtleHover);
        const float cx = (L.btnMax.left + L.btnMax.right) / 2, cy = MINI_H / 2;
        cv_.strokeRoundRect(rect(cx - 6, cy - 5, cx + 6, cy + 5), 1.5f, T.text, 1);
        fill(rect(cx - 6, cy, cx - 1, cy + 5), T.text);
    }
    // Fermer
    {
        const bool hov = ncHover_ == H_CLOSE, prs = ncPressed_ == H_CLOSE && hov;
        ColorF g = T.text;
        if (hov || prs) { fill(L.btnClose, prs ? hex(0xc42b1c, 0.9f) : hex(0xc42b1c)); g = hex(0xffffff); }
        const float cx = (L.btnClose.left + L.btnClose.right) / 2, cy = MINI_H / 2;
        line(cx - 4.5f, cy - 4.5f, cx + 4.5f, cy + 4.5f, g); line(cx + 4.5f, cy - 4.5f, cx - 4.5f, cy + 4.5f, g);
    }
}

void App::drawTitleBar(const Layout& L) {
    const Tokens& T = tk();
    const ColorF txt = host_.isActive() ? T.text : T.text3;
    // Icône de l'application : un cavalier
    const float ic = L.appIcon.bottom - L.appIcon.top;
    cv_.chessPiece(int(KNIGHT), pt((L.appIcon.left + L.appIcon.right) / 2, (L.appIcon.top + L.appIcon.bottom) / 2), ic * 0.95f,
                   isDark() ? hex(0xf8fafc) : hex(0x111827), isDark() ? hex(0x1f2937) : hex(0xc2c7d0), 1.f, hex(0, 0), 1.f);
    text(tr(L"Échecs"), rect(42, 0, 104, TITLE_H), fCaption_, txt);

    for (int i = 0; i < 4; ++i) {
        if (overlay_ == Overlay::None && hover_ == H_MENU0 + i) fillRR(L.menus[i], 4, T.subtleHover);
        text(tr(MENU_LABELS[i]), L.menus[i], fMenu_, txt, TextAlign::Center);
    }

    // Boutons système
    const int ids[3] = { H_MIN, H_MAX, H_CLOSE };
    const RectF rects[3] = { L.btnMin, L.btnMax, L.btnClose };
    for (int i = 0; i < 3; ++i) {
        bool hov = ncHover_ == ids[i], prs = ncPressed_ == ids[i] && hov;
        ColorF g = txt;
        if (ids[i] == H_CLOSE && (hov || prs)) { fill(rects[i], prs ? hex(0xc42b1c, 0.9f) : hex(0xc42b1c)); g = hex(0xffffff); }
        else if (prs) fill(rects[i], T.subtlePress);
        else if (hov) fill(rects[i], T.subtleHover);
        float cx = (rects[i].left + rects[i].right) / 2, cy = TITLE_H / 2;
        if (ids[i] == H_MIN) line(cx - 5, cy, cx + 5, cy, g);
        else if (ids[i] == H_MAX) {
            if (host_.isMaximized()) {
                cv_.strokeRoundRect(rect(cx - 5, cy - 3, cx + 3, cy + 5), 1, g, 1);
                line(cx - 3, cy - 5, cx + 5, cy - 5, g); line(cx + 5, cy - 5, cx + 5, cy + 3, g);
            } else {
                cv_.strokeRoundRect(rect(cx - 5, cy - 5, cx + 5, cy + 5), 1.5f, g, 1);
            }
        } else { line(cx - 5, cy - 5, cx + 5, cy + 5, g); line(cx + 5, cy - 5, cx - 5, cy + 5, g); }
    }
}

void App::cmdButton(const RectF& r, Icon ic, const wchar_t* label, int id, bool en, bool primary, bool compact) {
    const Tokens& T = tk();
    const bool hov = en && overlay_ == Overlay::None && hover_ == id;
    ColorF fg = en ? T.text : T.text3;
    if (primary) {
        fillRR(r, 4, hov ? brighten(T.accent, 1.08f) : T.accent);
        fg = T.onAccent;
    } else if (hov) {
        fillRR(r, 4, T.subtleHover);
    }
    const float cy = (r.top + r.bottom) / 2;
    if (compact) {
        icon(ic, (r.left + r.right) / 2 - 8, cy - 8, fg);
    } else {
        icon(ic, r.left + 12, cy - 8, fg);
        text(label, rect(r.left + 36, r.top, r.right - 4, r.bottom), primary ? fBodySemi_ : fBody_, fg);
    }
}

void App::drawCommandBar(const Layout& L) {
    const Tokens& T = tk();
    cmdButton(L.cmd[0], Icon::Plus, tr(L"Nouvelle partie"), H_CMD_NEW, true, true, L.cmdIconsOnly);
    line(L.cmd[0].right + 6.5f, L.cmdBar.top + 12, L.cmd[0].right + 6.5f, L.cmdBar.bottom - 12, T.stroke);
    if (onlineGame()) {   // partie en ligne : pas d'annulation ; nulle (si réclamable) et abandon à la place
        cmdButton(L.cmd[1], Icon::Draw, tr(L"Réclamer la nulle"), H_CMD_UNDO, enabled(CMD_ONLINE_DRAW_CLAIM), false, L.cmdIconsOnly);
        cmdButton(L.cmd[2], Icon::Flag, tr(L"Abandonner"), H_CMD_REDO, enabled(CMD_ONLINE_RESIGN), false, L.cmdIconsOnly);
    } else {
        cmdButton(L.cmd[1], Icon::Undo, tr(L"Annuler"), H_CMD_UNDO, enabled(CMD_UNDO), false, L.cmdIconsOnly);
        cmdButton(L.cmd[2], Icon::Redo, tr(L"Rétablir"), H_CMD_REDO, enabled(CMD_REDO), false, L.cmdIconsOnly);
    }
    line(L.cmd[2].right + 6.5f, L.cmdBar.top + 12, L.cmd[2].right + 6.5f, L.cmdBar.bottom - 12, T.stroke);
    cmdButton(L.cmd[3], Icon::Flip, tr(L"Retourner l'échiquier"), H_CMD_FLIP, enabled(CMD_FLIP), false, L.cmdIconsOnly);
    cmdButton(L.cmd[7], Icon::Globe, tr(L"Jouer en ligne"), H_CMD_ONLINE, enabled(CMD_ONLINE), false, L.cmdIconsOnly);
    cmdButton(L.cmd[4], Icon::Bulb, tr(L"Indice"), H_CMD_HINT, enabled(CMD_HINT), false, L.cmdIconsOnly);

    // Niveau (liste déroulante)
    if (L.showLevelLabel) text(tr(L"Niveau de l'IA"), L.levelLabel, fMenu_, T.text2, TextAlign::Trailing);
    const bool hov = overlay_ == Overlay::None && hover_ == H_CMD_LEVEL;
    fillRR(L.cmd[5], 4, hov ? T.controlHover : T.control);
    strokeRR(L.cmd[5], 4, T.btnStroke);
    text(tr(LEVEL_NAMES[settings_.level]), rect(L.cmd[5].left + 12, L.cmd[5].top, L.cmd[5].right - 30, L.cmd[5].bottom),
         fBody_, T.text);
    icon(Icon::Chevron, L.cmd[5].right - 26, (L.cmd[5].top + L.cmd[5].bottom) / 2 - 8, T.text2, 0.85f);

    cmdButton(L.cmd[6], Icon::Gear, L"", H_CMD_SETTINGS, true, false, true);
    line(0, L.cmdBar.bottom - 0.5f, L.W, L.cmdBar.bottom - 0.5f, T.stroke);
}

void App::drawBoard(const Layout& L) {
    const Tokens& T = tk();
    const BoardColors& B = boardColors();
    shadow(L.board, 6, 14, 0.35f);
    fillRR(L.board, 6, B.frame);

    const bool live = interactive();
    const Board& pos = anim_.active ? anim_.before : game_.board();
    const auto& hist = game_.historique();

    // Cases, dernier coup, case du roi en échec
    const float cs = std::clamp(std::round(L.sq * 0.16f), 9.f, 13.f);
    if (settings_.showCoords) fCoord_ = cv_.font(cs, FontWeight::SemiBold);
    int lastFrom = -1, lastTo = -1;
    if (!anim_.active && !hist.empty()) { lastFrom = hist.back().move.from; lastTo = hist.back().move.to; }
    const bool best = bestShown() && !anim_.active && overlay_ != Overlay::Promotion;
    const int bestFrom = best ? shownBest().from : -1;
    for (int s = 0; s < 64; ++s) {
        const RectF cr = L.squareRect(s);
        const bool dark = ((fileOf(s) + rankOf(s)) & 1) == 0;
        const ColorF base = dark ? B.dark : B.light;
        fill(rect(cr.left, cr.top, cr.right + 0.5f, cr.bottom + 0.5f), base);
        if (s == lastFrom || s == lastTo) fill(cr, hex(0xffd84d, isDark() ? 0.30f : 0.42f));
        if (s == selected_ && !anim_.active) fill(cr, hex(0x4ade80, 0.45f));
        else if (s == bestFrom) fill(cr, withAlpha(T.accent, 0.30f));
        else if (live && hover_ == H_SQUARE + s && pos.pieceOn[s] != NO_PIECE && pos.colorOn[s] == human())
            fill(cr, hex(0xffffff, 0.14f));
        if (settings_.showCoords) {
            const ColorF cc = dark ? withAlpha(B.light, 0.95f) : withAlpha(B.dark, 0.95f);
            const bool leftCol = cr.left < L.inner.left + 1, bottomRow = cr.bottom > L.inner.bottom - 1;
            if (leftCol) {
                const wchar_t rk[2] = { wchar_t(L'1' + rankOf(s)), 0 };
                text(rk, rect(cr.left + 3, cr.top + 2, cr.right, cr.top + cs + 4), fCoord_, cc, TextAlign::Leading, ParaAlign::Near);
            }
            if (bottomRow) {
                const wchar_t fl[2] = { wchar_t(L'a' + fileOf(s)), 0 };
                text(fl, rect(cr.left, cr.bottom - cs - 5, cr.right - 4, cr.bottom - 2), fCoord_, cc, TextAlign::Trailing, ParaAlign::Far);
            }
        }
    }
    if (!anim_.active) {
        const int k = game_.caseEchec();
        if (k >= 0) {
            const PointF c = L.center(k);
            cv_.fillRadialDisc(c, L.sq * 0.5f, c, L.sq * 0.5f, hex(0xff2d20, 0.85f), hex(0xff2d20, 0.f), 1.f);
        }
    }

    float animT = 0;
    if (anim_.active) {
        float ms = std::chrono::duration<float, std::milli>(Clock::now() - anim_.start).count();
        animT = anim_.ms > 0 ? std::clamp(ms / anim_.ms, 0.f, 1.f) : 1.f;
    }
    // Roque : la tour se déplace aussi
    int rookFrom = -1, rookTo = -1;
    if (anim_.active && (anim_.move.isCastleKingside || anim_.move.isCastleQueenside)) {
        const int r = rankOf(anim_.move.from);
        rookFrom = anim_.move.isCastleKingside ? square(7, r) : square(0, r);
        rookTo = anim_.move.isCastleKingside ? square(5, r) : square(3, r);
    }
    int capSq = -1;
    if (anim_.active && anim_.move.captured != NO_PIECE)
        capSq = anim_.move.isEnPassant ? square(fileOf(anim_.move.to), rankOf(anim_.move.from)) : anim_.move.to;

    for (int s = 0; s < 64; ++s) {
        if (pos.pieceOn[s] == NO_PIECE) continue;
        if (anim_.active && (s == anim_.move.from || s == rookFrom)) continue;
        float op = 1.f;
        if (s == capSq) op = animT < 0.6f ? 1.f : std::max(0.f, 1.f - (animT - 0.6f) / 0.4f);
        drawPiece(L.center(s), L.sq, pos.pieceOn[s], pos.colorOn[s], op);
    }

    // Code couleur commun avec le jeu de dames : VERT pour la pièce sélectionnée et ses
    // destinations, BLEU pour le meilleur coup / l'indice. Point sur une case libre, anneau sur
    // une prise. Un clic sur une destination (verte ou bleue) joue le coup.
    const ColorF green = hex(0x22c55e, 0.85f);
    if (selected_ >= 0 && !anim_.active) {
        for (const Move& m : game_.coupsLegaux()) {
            if (m.from != selected_) continue;
            const PointF c = L.center(m.to);
            if (m.captured != NO_PIECE) strokeCircle(c, L.sq * 0.44f, green, std::max(3.f, L.sq * 0.075f));
            else fillCircle(c, L.sq * 0.15f, green);
        }
    }
    if (best) {
        const Move& bm = shownBest();
        const ColorF blue = withAlpha(T.accent, 0.9f);
        strokeRR(inflate(L.squareRect(bm.from), -1.5f), 2, blue, 3);
        const PointF c = L.center(bm.to);
        if (bm.captured != NO_PIECE) strokeCircle(c, L.sq * 0.44f, blue, std::max(3.f, L.sq * 0.075f));
        else fillCircle(c, L.sq * 0.15f, blue);
    }

    // Pièce(s) en mouvement
    if (anim_.active) {
        float f = animT * animT * (3 - 2 * animT);
        auto slide = [&](int from, int to, PieceType p, Color col) {
            const PointF a = L.center(from), b = L.center(to);
            drawPiece(pt(a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f), L.sq, p, col);
        };
        const Color mover = anim_.before.colorOn[anim_.move.from];
        if (rookFrom >= 0) slide(rookFrom, rookTo, ROOK, mover);
        slide(anim_.move.from, anim_.move.to, anim_.before.pieceOn[anim_.move.from], mover);
    }
}

void App::drawPromotion(const Layout& L) {
    const Tokens& T = tk();
    fill(L.board, hex(0, 0.35f));
    const PieceType choices[4] = { QUEEN, ROOK, BISHOP, KNIGHT };
    const RectF col = rect(promoRect(L, 0).left, std::min(promoRect(L, 0).top, promoRect(L, 3).top),
                           promoRect(L, 0).right, std::max(promoRect(L, 0).bottom, promoRect(L, 3).bottom));
    shadow(col, 6, 12, 0.45f);
    fillRR(col, 6, T.card);
    for (int i = 0; i < 4; ++i) {
        const RectF r = promoRect(L, i);
        if (hover_ == H_PROMO + i) fillRR(inflate(r, -3), 6, T.subtleHover);
        drawPiece(pt((r.left + r.right) / 2, (r.top + r.bottom) / 2), L.sq, choices[i], human());
    }
    strokeRR(col, 6, T.stroke);
}

void App::drawPlayers(const RectF& r) {
    const Tokens& T = tk();
    const Board& pos = anim_.active ? anim_.before : game_.board();
    // Pièces prises : comparaison avec la position de départ de la partie
    Board start;
    if (!start.loadFEN(game_.fenDepart())) start.setStartPos();
    auto row = [&](float y, Color c, const std::wstring& name, const std::wstring& sub, const wchar_t* badge, bool accentBadge) {
        drawPiece(pt(r.left + 16 + 14, y + 21), 34, KING, c);
        // Nom puis badge juste après ; le tout tient avant la colonne de droite (nom abrégé « … » sinon)
        const float nameLeft = r.left + 58, maxRight = r.right - 104;
        const float badgeW = badge ? cv_.measure(badge, fBadge_, 300, false).width + 16 : 0.f;
        const float nameMax = maxRight - nameLeft - (badge ? badgeW + 8 : 0.f);
        std::wstring shown = name;
        auto nameW = [&](const std::wstring& s) { return cv_.measure(s, fBodySemi_, 2000, false).width; };
        if (nameW(shown) > nameMax) {
            while (!shown.empty() && nameW(shown + L"…") > nameMax) shown.pop_back();
            while (!shown.empty() && shown.back() == L' ') shown.pop_back();
            shown += L"…";
        }
        const float nw = std::min(nameW(shown), std::max(nameMax, 0.f));
        text(shown, rect(nameLeft, y + 2, nameLeft + nameMax + 4, y + 24), fBodySemi_, T.text);
        if (badge) {
            float nx = nameLeft + nw + 8;
            RectF br = rect(nx, y + 5, nx + badgeW, y + 21);
            fillRR(br, 8, accentBadge ? T.accent : T.subtleHover);
            text(badge, br, fBadge_, accentBadge ? T.onAccent : T.text2, TextAlign::Center);
        }
        text(sub, rect(r.left + 58, y + 24, r.right - 100, y + 42), fSmall_, T.text2);
        // À droite : avantage matériel (« +3 ») et pièces adverses capturées
        const int adv = material(pos, c) - material(pos, other(c));
        if (adv > 0) text(L"+" + std::to_wstring(adv), rect(r.right - 120, y + 0, r.right - 16, y + 26), fBig_, T.text, TextAlign::Trailing);
        const Color opp = other(c);
        float cx = r.right - 16 - 7;
        for (int p = QUEEN; p >= PAWN; --p) {
            const int n = std::max(0, popCount(start.pieces[opp][p]) - popCount(pos.pieces[opp][p]));
            for (int i = 0; i < n && cx > r.left + 150; ++i) {
                drawPiece(pt(cx, y + 33), 19, PieceType(p), opp, 0.9f);
                cx -= p == PAWN ? 8.f : 11.f;
            }
            if (n) cx -= 3;
        }
    };
    const bool aiTurn = !isOver() && game_.sideToMove() == ai();
    const wchar_t* aiBadge = (jobKind_ == JobKind::AiMove || (aiTurn && !anim_.active)) ? (onlineGame() ? tr(L"Au trait") : tr(L"Réfléchit…")) : nullptr;
    std::wstring aiSub = std::wstring(ai() == WHITE ? tr(L"Blancs") : tr(L"Noirs")) + tr(L" · niveau ") + tr(LEVEL_NAMES[settings_.level]);
    std::wstring aiName = tr(L"Ordinateur");
    if (onlineGame()) {
        aiName = online_.opponent.empty() ? tr(L"Adversaire") : fromUtf8(online_.opponent);
        aiSub = std::wstring(ai() == WHITE ? tr(L"Blancs") : tr(L"Noirs")) + tr(L" · en ligne");
    }
    row(r.top + 14, ai(), aiName, aiSub, aiBadge, false);
    line(r.left + 16, r.top + 66, r.right - 16, r.top + 66, T.stroke);
    const std::wstring me = onlineGame() && !online_.snap.pseudo.empty() ? fromUtf8(online_.snap.pseudo) : std::wstring(tr(L"Vous"));
    row(r.top + 76, human(), me, human() == WHITE ? tr(L"Blancs") : tr(L"Noirs"), humanTurn() ? tr(L"Au trait") : nullptr, true);
}

// « 1,4 en faveur des Blancs », « Mat en 3 pour les Noirs », « Égalité »
std::wstring App::scoreText(int s, int mate) const {
    if (mate > 0) return tr(L"Mat en ") + std::to_wstring(mate) + tr(L" pour les Blancs");
    if (mate < 0) return tr(L"Mat en ") + std::to_wstring(-mate) + tr(L" pour les Noirs");
    if (std::abs(s) < 10) return tr(L"Égalité");
    wchar_t buf[32];
    swprintf(buf, 32, L"%.1f", std::abs(s) / 100.0);   // le camp est dit en toutes lettres : pas de signe
    std::wstring v = buf;
    if (currentLanguage() != Language::English) std::replace(v.begin(), v.end(), L'.', L',');
    return v + (s > 0 ? tr(L" en faveur des Blancs") : tr(L" en faveur des Noirs"));
}

void App::drawEval(const RectF& r) {
    // Deux réglages indépendants : « évaluation » (score + barre) et « meilleur coup ».
    const Tokens& T = tk();
    const bool current = analysis_.valid && analysis_.hash == posHash();
    const bool running = jobKind_ == JobKind::Analysis;
    const bool showScore = settings_.showEval, showBest = settings_.showBestMove;
    text(showScore ? tr(L"Évaluation") : tr(L"Meilleur coup"), rect(r.left + 16, r.top + 10, r.left + 150, r.top + 32),
         fBodySemi_, T.text);
    std::wstring verdict;
    if (showScore) {
        if (isOver()) verdict = game_.etat() == GameState::MatBlancsGagnent ? tr(L"Les Blancs ont gagné")
                              : game_.etat() == GameState::MatNoirsGagnent ? tr(L"Les Noirs ont gagné") : tr(L"Partie nulle");
        else if (!current) verdict = running ? tr(L"Analyse en cours…") : L"—";
        else verdict = scoreText(analysis_.scoreWhite, analysis_.mateWhite);
    } else if (current && humanTurn()) {
        verdict = moveText(analysis_.best);
    } else if (running) {
        verdict = tr(L"Recherche…");
    }
    text(verdict, rect(r.left + 120, r.top + 10, r.right - 16, r.top + 32), showScore ? fMenu_ : fBodySemi_,
         showScore ? T.text2 : T.accent, TextAlign::Trailing);
    float rowTop = r.top + 36;
    if (showScore) {
        // Barre d'avantage
        RectF bar = rect(r.left + 16, r.top + 42, r.right - 16, r.top + 50);
        float share = 0.5f;
        if (game_.etat() == GameState::MatBlancsGagnent) share = 1.f;
        else if (game_.etat() == GameState::MatNoirsGagnent) share = 0.f;
        else if (current) share = analysis_.mateWhite ? (analysis_.mateWhite > 0 ? 0.97f : 0.03f)
                                                      : 0.5f + 0.45f * std::tanh(analysis_.scoreWhite / 400.f);
        fillRR(bar, 4, hex(0x1e293b));
        fillRR(rect(bar.left, bar.top, bar.left + width(bar) * share, bar.bottom), 4, hex(0xe2e8f0));
        strokeRR(bar, 4, T.stroke);
        rowTop = r.top + 58;
    }

    std::wstring left, right;
    if (current && !isOver()) {
        left = tr(L"Prof. ") + std::to_wstring(analysis_.depth);
        if (showBest && showScore && humanTurn()) left += tr(L" · meilleur coup ") + moveText(analysis_.best);
        if (analysis_.timeMs > 0 || analysis_.nodes > 0) {
            wchar_t buf[48];
            const double mn = analysis_.nodes / 1e6;
            if (running) swprintf(buf, 48, L"%.0f s · %.1f M pos.", analysis_.timeMs / 1000.0, mn);
            else swprintf(buf, 48, tr(L"terminée · %.1f M pos."), mn);
            right = buf;
            if (currentLanguage() != Language::English) {
                std::replace(right.begin(), right.end(), L'.', L',');
                if (!right.empty() && right.back() == L',') right.back() = L'.';
            }
        }
    } else if (running) {
        left = tr(L"Le moteur analyse la position…");
    } else if (!isOver() && game_.sideToMove() == ai()) {
        left = onlineGame() ? tr(L"En attente du coup de ") + (online_.opponent.empty() ? std::wstring(tr(L"l'adversaire")) : fromUtf8(online_.opponent))
                            : std::wstring(tr(L"En attente du coup de l'ordinateur"));
    }
    text(left, rect(r.left + 16, rowTop, r.right - 110, rowTop + 24), fSmall_, T.text2);
    text(right, rect(r.right - 150, rowTop, r.right - 16, rowTop + 24), fSmall_, T.text3, TextAlign::Trailing);
    if (running && current) fillCircle(pt(r.left + (showScore ? 108 : 132), r.top + 21), 3.5f, T.accent);
}

void App::drawMoves(const RectF& r, bool header) {
    const Tokens& T = tk();
    float y = r.top;
    if (header) {
        text(tr(L"Coups"), rect(r.left + 16, y + 10, r.left + 120, y + 32), fBodySemi_, T.text);
        text(tr(L"notation algébrique"), rect(r.left + 120, y + 10, r.right - 16, y + 32), fSmall_, T.text2, TextAlign::Trailing);
        y += 36;
    } else {
        y += 8;
    }
    const float c0 = r.left + 24, c1 = r.left + 24 + 44, c2 = c1 + (r.right - 16 - c1) / 2;
    text(tr(L"N°"), rect(c0, y, c1, y + 20), fSmall_, T.text2);
    text(tr(L"Blancs"), rect(c1, y, c2, y + 20), fSmall_, T.text2);
    text(tr(L"Noirs"), rect(c2, y, r.right - 16, y + 20), fSmall_, T.text2);
    y += 24;

    // Partie commencée par les Noirs (position collée) : « 1. … e5 »
    const auto& mv = game_.historique();
    Board start;
    if (!start.loadFEN(game_.fenDepart())) start.setStartPos();
    const size_t shift = start.sideToMove == BLACK ? 1 : 0;
    const int firstNo = std::max(1, start.fullmoveNumber);
    const size_t total = mv.size() + shift;
    const RectF view = rect(r.left + 8, y, r.right - 8, r.bottom - 8);
    const int rows = int((total + 1) / 2);
    const float rowH = 26, contentH = rows * rowH;
    const float maxScroll = std::max(0.f, contentH - height(view));
    if (scrollToEnd_) { moveScroll_ = maxScroll; scrollToEnd_ = false; }
    moveScroll_ = std::clamp(moveScroll_, 0.f, maxScroll);

    cv_.pushClip(view);
    for (int i = 0; i < rows; ++i) {
        float ry = view.top + i * rowH - moveScroll_;
        if (ry + rowH < view.top || ry > view.bottom) continue;
        const size_t wk = size_t(i) * 2, bk = wk + 1;   // indices dans la suite décalée
        const bool lastRow = !mv.empty() && size_t(i) == (total - 1) / 2;
        RectF rr = rect(view.left, ry, view.right, ry + rowH - 2);
        if (lastRow) fillRR(rr, 4, T.rowSel);
        text(std::to_wstring(firstNo + i) + L".", rect(c0, ry, c1, ry + rowH - 2), fBody_, T.text3);
        auto cell = [&](size_t k, float xl, float xr) {
            if (k >= total) return;
            if (k < shift) { text(L"…", rect(xl, ry, xr, ry + rowH - 2), fBody_, T.text3); return; }
            const size_t idx = k - shift;
            text(fromUtf8(mv[idx].notation), rect(xl, ry, xr, ry + rowH - 2), (idx + 1 == mv.size()) ? fBodySemi_ : fBody_, T.text);
        };
        cell(wk, c1, c2);
        cell(bk, c2, view.right);
    }
    cv_.popClip();
    if (mv.empty())
        text(tr(L"Aucun coup joué"), rect(view.left + 16, view.top + 30, view.right, view.top + 54), fSmall_, T.text3);
}

void App::drawPanel(const Layout& L) {
    const Tokens& T = tk();
    if (!L.compact) {
        fillRR(L.players, 8, T.card); strokeRR(L.players, 8, T.stroke);
        drawPlayers(L.players);
        if (analysisWanted()) {
            fillRR(L.eval, 8, T.card); strokeRR(L.eval, 8, T.stroke);
            drawEval(L.eval);
        }
        fillRR(L.moves, 8, T.card); strokeRR(L.moves, 8, T.stroke);
        drawMoves(L.moves, true);
        return;
    }
    // Mode compact : onglets
    fillRR(L.panel, 8, T.card); strokeRR(L.panel, 8, T.stroke);
    const wchar_t* names[3] = { tr(L"Partie"), tr(L"Coups"), tr(L"Analyse") };
    for (int i = 0; i < 3; ++i) {
        bool sel = tab_ == i;
        if (!sel && hover_ == H_TAB0 + i && overlay_ == Overlay::None) fillRR(inflate(L.tabs[i], -2), 4, T.subtleHover);
        text(names[i], L.tabs[i], sel ? fBodySemi_ : fBody_, sel ? T.text : T.text2, TextAlign::Center);
        if (sel) fillRR(rect(L.tabs[i].left + 18, L.tabs[i].bottom - 3, L.tabs[i].right - 18, L.tabs[i].bottom), 1.5f, T.accent);
    }
    line(L.panel.left + 1, L.tabBody.top - 0.5f, L.panel.right - 1, L.tabBody.top - 0.5f, T.stroke);
    if (tab_ == 0) {
        drawPlayers(rect(L.tabBody.left, L.tabBody.top, L.tabBody.right, L.tabBody.top + 132));
        const auto& h = game_.historique();
        if (!h.empty()) {
            const bool aiLast = game_.sideToMove() == human();
            text((aiLast ? (onlineGame() ? tr(L"Dernier coup de l'adversaire : ") : tr(L"Dernier coup de l'ordinateur : "))
                         : tr(L"Votre dernier coup : ")) + fromUtf8(h.back().notation),
                 rect(L.tabBody.left + 16, L.tabBody.top + 140, L.tabBody.right - 16, L.tabBody.top + 164), fMenu_, T.text2);
        }
    } else if (tab_ == 1) {
        drawMoves(L.tabBody, false);
    } else if (!analysisWanted()) {
        text(tr(L"Activez l'évaluation ou le meilleur coup dans les paramètres."),
             rect(L.tabBody.left + 16, L.tabBody.top + 16, L.tabBody.right - 16, L.tabBody.top + 60), fSmall_, T.text2,
             TextAlign::Leading, ParaAlign::Near, false, true);
    } else {
        drawEval(rect(L.tabBody.left, L.tabBody.top + 4, L.tabBody.right, L.tabBody.top + 100));
    }
}

std::wstring App::clockText() const {
    auto end = isOver() && gameEnd_.time_since_epoch().count() ? gameEnd_ : Clock::now();
    long long s = std::chrono::duration_cast<std::chrono::seconds>(end - gameStart_).count();
    wchar_t buf[32];
    swprintf(buf, 32, tr(L"Durée %02lld:%02lld:%02lld"), s / 3600, (s / 60) % 60, s % 60);
    return buf;
}

std::wstring App::statusText(ColorF& dot) const {
    const Tokens& T = tk();
    dot = hex(0x6ccb5f);
    if (!hint_.empty()) { dot = T.accent; return hint_; }
    if (onlineGame()) {
        const std::wstring opp = online_.opponent.empty() ? tr(L"l'adversaire") : fromUtf8(online_.opponent);
        if (online_.phase == OnlinePhase::Ended) { dot = T.text3; return online_.endText; }
        if (!online_.synced) { dot = T.accent; return tr(L"Connexion à la partie en ligne…"); }
        if (online_.sending) { dot = T.accent; return tr(L"Envoi du coup…"); }
        if (game_.sideToMove() == ai() || anim_.active) { dot = T.accent; return tr(L"Au tour de ") + opp + L"…"; }
        if (online_.snap.nulleReclamable) { dot = hex(0xfbbf24); return tr(L"À vous de jouer — vous pouvez réclamer la nulle"); }
    }
    switch (game_.etat()) {
    case GameState::MatBlancsGagnent:
    case GameState::MatNoirsGagnent:
        if (humanWon()) { dot = hex(0x6ccb5f); return tr(L"Échec et mat ! Vous avez gagné la partie"); }
        dot = hex(0xf87171);
        return onlineGame() ? tr(L"Échec et mat : vous avez perdu") : tr(L"Échec et mat : l'ordinateur a gagné");
    case GameState::Pat:                     dot = T.text3; return tr(L"Pat : partie nulle");
    case GameState::NulleRepetition:         dot = T.text3; return tr(L"Nulle par triple répétition");
    case GameState::NulleCinquanteCoups:     dot = T.text3; return tr(L"Nulle par la règle des 50 coups");
    case GameState::NulleMaterielInsuffisant: dot = T.text3; return tr(L"Nulle : matériel insuffisant");
    default: break;
    }
    if (jobKind_ == JobKind::AiMove || (game_.sideToMove() == ai() && !anim_.active)) {
        dot = T.accent;
        if (settings_.level == NUM_LEVELS - 1)
            return tr(L"L'ordinateur réfléchit… (Avancé : environ 3 s, jusqu'à 10 s — Ctrl+Entrée pour le faire jouer tout de suite)");
        return tr(L"L'ordinateur réfléchit…");
    }
    if (anim_.active) { dot = T.accent; return tr(L"L'ordinateur joue"); }
    if (hintPending_) { dot = T.accent; return tr(L"Recherche d'un indice…"); }
    if (game_.caseEchec() >= 0) { dot = hex(0xf87171); return tr(L"Échec ! À vous de jouer"); }
    return tr(L"À vous de jouer");
}

void App::drawStatus(const Layout& L) {
    const Tokens& T = tk();
    fill(L.status, T.statusBg);
    line(0, L.status.top + 0.5f, L.W, L.status.top + 0.5f, T.stroke);
    ColorF dot;
    std::wstring st = statusText(dot);
    fillCircle(pt(18, (L.status.top + L.status.bottom) / 2), 4, dot);
    text(st, rect(30, L.status.top, L.W * 0.62f, L.status.bottom), fSmall_, T.text);
    std::wstring right;
    if (onlineWaitingInBackground()) right = tr(L"Salon en ligne : ") + settings_.onlinePseudo + L"      ";
    right += tr(L"Coup ") + std::to_wstring(game_.board().fullmoveNumber) + L"      " + clockText();
    if (!L.compact) right += L"      " + std::wstring(tr(BOARD_THEMES[settings_.boardTheme].name));
    text(right, rect(L.W * 0.5f, L.status.top, L.W - 14, L.status.bottom), fSmall_, T.text2, TextAlign::Trailing);
}

void App::drawToggle(PointF lc, bool on, bool hov) {
    const Tokens& T = tk();
    RectF pill = rect(lc.x, lc.y - 10, lc.x + 40, lc.y + 10);
    if (on) {
        fillRR(pill, 10, hov ? brighten(T.accent, 1.08f) : T.accent);
        fillCircle(pt(pill.right - 10, lc.y), 6, T.onAccent);
    } else {
        fillRR(pill, 10, hov ? T.subtleHover : withAlpha(T.card, 0));
        strokeRR(pill, 10, T.text2, 1);
        fillCircle(pt(pill.left + 10, lc.y), 5, T.text2);
    }
}

void App::drawSettings() {
    const Tokens& T = tk();
    const DialogLayout D = dialogLayout();
    SizeF sz = clientDip();
    fill(rect(0, 0, sz.width, sz.height), T.overlay);
    shadow(D.box, 8, 24, 0.45f);
    fillRR(D.box, 8, T.card);
    // pied de dialogue
    cv_.pushClip(D.footer);
    fillRR(D.box, 8, T.footer);
    cv_.popClip();
    line(D.box.left, D.footer.top + 0.5f, D.box.right, D.footer.top + 0.5f, T.stroke);
    strokeRR(D.box, 8, T.stroke);

    const float l = D.box.left + 24, r = D.box.right - 24;
    text(tr(L"Paramètres"), rect(l, D.box.top + 22, r, D.box.top + 52), fDlgTitle_, T.text);

    text(tr(L"Thème de l'application"), rect(l, D.y[0], r, D.y[0] + 22), fBodySemi_, T.text);
    const wchar_t* themes[3] = { tr(L"Système"), tr(L"Clair"), tr(L"Sombre") };
    for (int i = 0; i < 3; ++i) {
        PointF c = pt(D.radios[i].left + 10, (D.radios[i].top + D.radios[i].bottom) / 2);
        bool on = draft_.themeMode == i, hov = hover_ == H_DLG_RADIO + i;
        if (on) { fillCircle(c, 10, T.accent); fillCircle(c, hov ? 5.f : 4.f, T.onAccent); }
        else { strokeCircle(c, 9.5f, T.text2, 1); if (hov) fillCircle(c, 9, T.subtleHover); }
        text(themes[i], rect(D.radios[i].left + 28, D.radios[i].top, D.radios[i].right, D.radios[i].bottom), fBody_, T.text);
    }

    text(tr(L"Couleur de l'échiquier"), rect(l, D.y[1], r, D.y[1] + 22), fBodySemi_, T.text);
    for (int i = 0; i < NUM_BOARD_THEMES; ++i) {
        const RectF& s = D.swatches[i];
        fillRR(s, 6, hover_ == H_DLG_SWATCH + i ? brighten(T.cardAlt, 1.05f) : T.cardAlt);
        if (draft_.boardTheme == i) strokeRR(s, 6, T.accent, 2);
        const BoardColors& bc = BOARD_THEMES[i].mode[isDark() ? 1 : 0];
        float cx = (s.left + s.right) / 2;
        RectF pv = rect(cx - 22, s.top + 8, cx + 22, s.top + 52);
        cv_.pushRoundClip(pv, 4);
        float hx = cx, hy = (pv.top + pv.bottom) / 2;
        fill(rect(pv.left, pv.top, hx, hy), bc.light);
        fill(rect(hx, pv.top, pv.right, hy), bc.dark);
        fill(rect(pv.left, hy, hx, pv.bottom), bc.dark);
        fill(rect(hx, hy, pv.right, pv.bottom), bc.light);
        cv_.popClip();
        text(tr(BOARD_THEMES[i].name), rect(s.left, s.top + 54, s.right, s.bottom - 4), fSmall_, T.text, TextAlign::Center);
    }

    text(tr(L"Échiquier et aides"), rect(l, D.y[2], r, D.y[2] + 22), fBodySemi_, T.text);
    const wchar_t* labels[NUM_TOGGLES] = { tr(L"Afficher les coordonnées"), tr(L"Animer les coups"),
                                           tr(L"Promotion automatique en dame"), tr(L"Afficher l'évaluation (score)"),
                                           tr(L"Afficher le meilleur coup"), tr(L"Sons") };
    const bool vals[NUM_TOGGLES] = { draft_.showCoords, draft_.animate, draft_.autoQueen, draft_.showEval,
                                     draft_.showBestMove, draft_.sounds };
    for (int i = 0; i < NUM_TOGGLES; ++i) {
        const RectF& t = D.toggles[i];
        bool hov = hover_ == H_DLG_TOGGLE + i;
        fillRR(t, 6, hov ? brighten(T.cardAlt, 1.04f) : T.cardAlt);
        text(labels[i], rect(t.left + 14, t.top, t.right - 130, t.bottom), fBody_, T.text);
        text(vals[i] ? tr(L"Activé") : tr(L"Désactivé"), rect(t.right - 140, t.top, t.right - 62, t.bottom), fMenu_, T.text2,
             TextAlign::Trailing);
        drawToggle(pt(t.right - 54, (t.top + t.bottom) / 2), vals[i], hov);
    }

    text(tr(L"Niveau de l'IA"), rect(l, D.y[3] + 2, r - 170, D.y[3] + 22), fBodySemi_, T.text);
    text(tr(L"De Débutant à Avancé (environ 3 s par coup, jusqu'à 10 s)"), rect(l, D.y[3] + 22, r - 170, D.y[3] + 40), fSmall_, T.text2);
    fillRR(D.level, 4, hover_ == H_DLG_LEVEL ? T.controlHover : T.control);
    strokeRR(D.level, 4, T.btnStroke);
    text(tr(LEVEL_NAMES[draft_.level]), rect(D.level.left + 12, D.level.top, D.level.right - 30, D.level.bottom), fBody_, T.text);
    icon(Icon::Chevron, D.level.right - 26, (D.level.top + D.level.bottom) / 2 - 8, T.text2, 0.85f);

    text(tr(L"Langue de l'interface"), rect(l, D.y[4] + 2, r - 170, D.y[4] + 22), fBodySemi_, T.text);
    text(tr(L"Système : langue de l'ordinateur (sinon anglais)"),
         rect(l, D.y[4] + 22, r - 170, D.y[4] + 40), fSmall_, T.text2);
    fillRR(D.language, 4, hover_ == H_DLG_LANGUAGE ? T.controlHover : T.control);
    strokeRR(D.language, 4, T.btnStroke);
    text(languageDisplayName(Language(draft_.language)),
         rect(D.language.left + 12, D.language.top, D.language.right - 30, D.language.bottom), fBody_, T.text);
    icon(Icon::Chevron, D.language.right - 26, (D.language.top + D.language.bottom) / 2 - 8, T.text2, 0.85f);

    // Boutons
    for (int i = 0; i < 2; ++i) {
        bool hov = hover_ == H_DLG_BTN0 + i;
        if (i == 0) fillRR(D.btn[i], 4, hov ? brighten(T.accent, 1.08f) : T.accent);
        else { fillRR(D.btn[i], 4, hov ? T.controlHover : T.control); strokeRR(D.btn[i], 4, T.btnStroke); }
        text(i == 0 ? tr(L"Enregistrer") : tr(L"Annuler#dialogue"), D.btn[i], i == 0 ? fBodySemi_ : fBody_,
             i == 0 ? T.onAccent : T.text, TextAlign::Center);
    }
}

void App::drawMessage() {
    const Tokens& T = tk();
    SizeF sz = clientDip();
    fill(rect(0, 0, sz.width, sz.height), T.overlay);
    const RectF b = messageBox();
    shadow(b, 8, 24, 0.45f);
    fillRR(b, 8, T.card);
    RectF footer = rect(b.left, b.bottom - 70, b.right, b.bottom);
    cv_.pushClip(footer);
    fillRR(b, 8, T.footer);
    cv_.popClip();
    line(b.left, footer.top + 0.5f, b.right, footer.top + 0.5f, T.stroke);
    strokeRR(b, 8, T.stroke);
    text(msg_.title, rect(b.left + 24, b.top + 22, b.right - 24, b.top + 52), fDlgTitle_, T.text,
         TextAlign::Leading, ParaAlign::Center, true);
    text(msg_.body, rect(b.left + 24, b.top + 64, b.right - 24, footer.top - 16), fBody_, T.text2,
         TextAlign::Leading, ParaAlign::Near, false, true);
    const bool two = !msg_.buttons[1].empty();
    for (int i = 0; i < (two ? 2 : 1); ++i) {
        RectF br = two ? rect(b.right - 24 - 130 * (2 - i) - 8 * (1 - i), footer.top + 18,
                                    b.right - 24 - 130 * (1 - i) - 8 * (1 - i), footer.top + 52)
                             : rect(b.right - 24 - 130, footer.top + 18, b.right - 24, footer.top + 52);
        bool hov = hover_ == H_DLG_BTN0 + i;
        if (i == 0) fillRR(br, 4, hov ? brighten(T.accent, 1.08f) : T.accent);
        else { fillRR(br, 4, hov ? T.controlHover : T.control); strokeRR(br, 4, T.btnStroke); }
        text(msg_.buttons[i], br, i == 0 ? fBodySemi_ : fBody_, i == 0 ? T.onAccent : T.text,
             TextAlign::Center);
    }
}

// ===========================================================================
// Saisie
bool App::humanTurn() const {
    if (online_.phase == OnlinePhase::Ended) return false;   // le serveur a clos la partie
    return !isOver() && game_.sideToMove() == human() && jobKind_ != JobKind::AiMove && !anim_.active;
}
bool App::interactive() const {
    return overlay_ == Overlay::None && humanTurn() && (!onlineGame() || (onlinePlaying() && online_.synced && !online_.sending));
}

int App::hitTest(float x, float y) const {
    if (miniHoldsOverlay()) {
        // Boîte de résultat en attente, invisible : seule la barre du mode mini réagit.
        const Layout M = computeLayout();
        if (y < MINI_H) return contains(M.btnClose, x, y) ? H_CLOSE : contains(M.btnMax, x, y) ? H_MINI : H_CAPTION;
        return H_NONE;
    }
    if (overlay_ == Overlay::Promotion) {
        const Layout L = computeLayout();
        for (int i = 0; i < 4; ++i) if (contains(promoRect(L, i), x, y)) return H_PROMO + i;
        return H_DLG_OUTSIDE;
    }
    if (overlay_ == Overlay::Online) {
        const OnlineLayout O = onlineLayout();
        for (size_t i = 0; i < O.buttons.size(); ++i) if (contains(O.buttons[i].r, x, y)) return H_ONL + int(i);
        return contains(O.box, x, y) ? H_DLG_INSIDE : H_DLG_OUTSIDE;
    }
    if (overlay_ == Overlay::Settings) {
        const DialogLayout D = dialogLayout();
        for (int i = 0; i < 3; ++i) if (contains(D.radios[i], x, y)) return H_DLG_RADIO + i;
        for (int i = 0; i < NUM_BOARD_THEMES; ++i) if (contains(D.swatches[i], x, y)) return H_DLG_SWATCH + i;
        for (int i = 0; i < NUM_TOGGLES; ++i) if (contains(D.toggles[i], x, y)) return H_DLG_TOGGLE + i;
        if (contains(D.level, x, y)) return H_DLG_LEVEL;
        if (contains(D.language, x, y)) return H_DLG_LANGUAGE;
        for (int i = 0; i < 2; ++i) if (contains(D.btn[i], x, y)) return H_DLG_BTN0 + i;
        return contains(D.box, x, y) ? H_DLG_INSIDE : H_DLG_OUTSIDE;
    }
    if (overlay_ == Overlay::Message) {
        const RectF b = messageBox();
        const bool two = !msg_.buttons[1].empty();
        for (int i = 0; i < (two ? 2 : 1); ++i) {
            RectF br = two ? rect(b.right - 24 - 130 * (2 - i) - 8 * (1 - i), b.bottom - 52,
                                        b.right - 24 - 130 * (1 - i) - 8 * (1 - i), b.bottom - 18)
                                 : rect(b.right - 24 - 130, b.bottom - 52, b.right - 24, b.bottom - 18);
            if (contains(br, x, y)) return H_DLG_BTN0 + i;
        }
        return contains(b, x, y) ? H_DLG_INSIDE : H_DLG_OUTSIDE;
    }
    const Layout L = computeLayout();
    if (mini_) {
        if (y < MINI_H) {
            if (contains(L.btnClose, x, y)) return H_CLOSE;
            if (contains(L.btnMax, x, y)) return H_MINI;
            return H_CAPTION;
        }
        const int ms = L.squareAtPoint(x, y);
        return ms >= 0 ? H_SQUARE + ms : H_NONE;
    }
    if (y < TITLE_H) {
        for (int i = 0; i < 4; ++i) if (contains(L.menus[i], x, y)) return H_MENU0 + i;
        if (contains(L.btnClose, x, y)) return H_CLOSE;
        if (contains(L.btnMax, x, y)) return H_MAX;
        if (contains(L.btnMin, x, y)) return H_MIN;
        return H_CAPTION;
    }
    const int ids[8] = { H_CMD_NEW, H_CMD_UNDO, H_CMD_REDO, H_CMD_FLIP, H_CMD_HINT, H_CMD_LEVEL, H_CMD_SETTINGS, H_CMD_ONLINE };
    for (int i = 0; i < 8; ++i) if (contains(L.cmd[i], x, y)) return ids[i];
    if (L.compact) for (int i = 0; i < 3; ++i) if (contains(L.tabs[i], x, y)) return H_TAB0 + i;
    if ((!L.compact || tab_ == 1) && contains(L.moves, x, y)) return H_MOVELIST;
    int s = L.squareAtPoint(x, y);
    if (s >= 0) return H_SQUARE + s;
    return H_NONE;
}

void App::onMouseMove(float x, float y) {
    int h = hitTest(x, y);
    if (ncHover_ != H_NONE) { ncHover_ = H_NONE; host_.invalidate(); }
    if (h != hover_) { hover_ = h; host_.invalidate(); }
}

unsigned App::popupLevelMenu(const RectF& anchor, int current) {
    std::vector<MenuItem> items;
    for (int i = 0; i < NUM_LEVELS; ++i) {
        MenuItem it;
        it.id = CMD_LEVEL0 + i;
        it.label = std::wstring(tr(LEVEL_NAMES[i])) + L"\t" + LEVEL_HINTS[i];
        it.checked = i == current;
        items.push_back(it);
    }
    return host_.popupMenu(items, anchor.left, anchor.bottom + 2);
}

void App::openMenu(int index) {
    const Layout L = computeLayout();
    std::vector<MenuItem> m;
    auto make = [&](unsigned id, const wchar_t* label, bool checked = false, bool radio = false) {
        MenuItem it;
        it.id = id;
        it.label = label;
        it.enabled = enabled(id);
        it.checked = checked;
        it.radio = radio;
        return it;
    };
    auto item = [&](unsigned id, const wchar_t* label, bool checked = false) { m.push_back(make(id, label, checked)); };
    auto sep = [&] { m.push_back(MenuItem::separator()); };
    auto sub = [&](const wchar_t* label) -> std::vector<MenuItem>& {
        MenuItem it;
        it.label = label;
        m.push_back(it);
        return m.back().sub;
    };
    switch (index) {
    case 0: {
        item(CMD_NEW, tr(L"&Nouvelle partie\tCtrl+N"));
        if (!onlineGame()) item(CMD_FLIP, tr(L"&Retourner l'échiquier (nouvelle partie)\tCtrl+R"), settings_.flipped);
        item(CMD_ONLINE, tr(L"Jouer en &ligne…\tCtrl+L"));
        if (onlineGame()) {
            item(CMD_ONLINE_DRAW_CLAIM, tr(L"Réclamer la nu&lle"));
            item(CMD_ONLINE_RESIGN, tr(L"&Abandonner la partie"));
        }
        auto& lv = sub(tr(L"&Niveau de l'IA"));
        for (int i = 0; i < NUM_LEVELS; ++i) lv.push_back(make(CMD_LEVEL0 + i, tr(LEVEL_NAMES[i]), i == settings_.level, true));
        sep();
        item(CMD_COPY_PGN, tr(L"&Copier la partie (PGN)\tCtrl+Maj+C"));
        item(CMD_COPY_FEN, tr(L"Copier la &position (FEN)"));
        item(CMD_PASTE_FEN, tr(L"C&oller une position (FEN)\tCtrl+V"));
        sep();
        item(CMD_QUIT, tr(L"&Quitter\tAlt+F4"));
        break;
    }
    case 1:
        item(CMD_UNDO, tr(L"&Annuler le dernier coup\tCtrl+Z"));
        item(CMD_REDO, tr(L"&Rétablir\tCtrl+Y"));
        sep();
        item(CMD_HINT, tr(L"&Indice\tCtrl+I"));
        item(CMD_MOVE_NOW, tr(L"Faire jouer l'ordinateur &maintenant\tCtrl+Entrée"));
        break;
    case 2: {
        auto& th = sub(tr(L"&Thème"));
        const wchar_t* tn[3] = { tr(L"Système"), tr(L"Clair"), tr(L"Sombre") };
        for (int i = 0; i < 3; ++i) th.push_back(make(CMD_THEME0 + i, tn[i], i == settings_.themeMode, true));
        auto& bd = sub(tr(L"&Couleur de l'échiquier"));
        for (int i = 0; i < NUM_BOARD_THEMES; ++i) bd.push_back(make(CMD_BOARD0 + i, tr(BOARD_THEMES[i].name), i == settings_.boardTheme, true));
        sep();
        item(CMD_COORDS, tr(L"Afficher les &coordonnées"), settings_.showCoords);
        item(CMD_EVAL, tr(L"Afficher l'é&valuation (score)"), settings_.showEval);
        item(CMD_BESTMOVE, tr(L"Afficher le &meilleur coup"), settings_.showBestMove);
        item(CMD_ANIM, tr(L"&Animer les coups"), settings_.animate);
        item(CMD_AUTOQUEEN, tr(L"&Promotion automatique en dame"), settings_.autoQueen);
        item(CMD_SOUND, tr(L"&Sons"), settings_.sounds);
        sep();
        item(CMD_MINI, tr(L"Mode m&ini (échiquier seul)\tCtrl+M"));
        item(CMD_SETTINGS, tr(L"Para&mètres…\tCtrl+,"));
        break;
    }
    default:
        item(CMD_RULES, tr(L"&Règles du jeu\tF1"));
        sep();
        item(CMD_ABOUT, tr(L"À &propos d'Échecs"));
        break;
    }
    hover_ = H_MENU0 + index;
    host_.invalidate();
    const unsigned cmd = host_.popupMenu(m, L.menus[index].left, L.menus[index].bottom + 2);
    hover_ = H_NONE;
    if (cmd) execute(cmd);
    host_.invalidate();
}

void App::onClick(float x, float y) {
    const int h = hitTest(x, y);
    if (overlay_ == Overlay::Promotion) {
        const PieceType choices[4] = { QUEEN, ROOK, BISHOP, KNIGHT };
        overlay_ = Overlay::None;
        Move m;
        if (h >= H_PROMO && h < H_PROMO + 4 && game_.trouverCoup(promoFrom_, promoTo_, choices[h - H_PROMO], m)) playMove(m);
        promoFrom_ = promoTo_ = -1;
        hover_ = hitTest(x, y);
        host_.invalidate();
        return;
    }
    if (overlay_ == Overlay::Online) { onlineClick(h); host_.invalidate(); return; }
    if (overlay_ == Overlay::Settings) {
        if (h >= H_DLG_RADIO && h < H_DLG_RADIO + 3) draft_.themeMode = h - H_DLG_RADIO;
        else if (h >= H_DLG_SWATCH && h < H_DLG_SWATCH + NUM_BOARD_THEMES) draft_.boardTheme = h - H_DLG_SWATCH;
        else if (h >= H_DLG_TOGGLE && h < H_DLG_TOGGLE + NUM_TOGGLES) {
            bool* v[NUM_TOGGLES] = { &draft_.showCoords, &draft_.animate, &draft_.autoQueen, &draft_.showEval,
                                     &draft_.showBestMove, &draft_.sounds };
            *v[h - H_DLG_TOGGLE] = !*v[h - H_DLG_TOGGLE];
        } else if (h == H_DLG_LEVEL) {
            unsigned c = popupLevelMenu(dialogLayout().level, draft_.level);
            if (c >= CMD_LEVEL0 && c < CMD_LEVEL0 + NUM_LEVELS) draft_.level = int(c - CMD_LEVEL0);
        } else if (h == H_DLG_LANGUAGE) {
            std::vector<MenuItem> m;
            for (int i = 0; i < 6; ++i) {
                MenuItem it;
                it.id = unsigned(1100 + i);
                it.label = languageDisplayName(Language(i));
                it.checked = draft_.language == i;
                m.push_back(it);
            }
            const RectF a = dialogLayout().language;
            const unsigned c = host_.popupMenu(m, a.left, a.bottom + 2);
            if (c >= 1100 && c < 1106) draft_.language = int(c - 1100);
        } else if (h == H_DLG_BTN0) {
            const bool evalWas = analysisWanted();
            draft_.flipped = settings_.flipped;
            settings_ = draft_;
            settings_.save();
            game_.setNiveau(Level(settings_.level));
            applyLanguage();
            overlay_ = Overlay::None;
            applyTheme();
            if (!evalWas && analysisWanted() && humanTurn() && jobKind_ == JobKind::None) startJob(JobKind::Analysis);
            if (evalWas && !analysisWanted() && jobKind_ == JobKind::Analysis && !hintShown_ && !hintPending_) cancelJob();
        } else if (h == H_DLG_BTN0 + 1 || h == H_DLG_OUTSIDE) {
            overlay_ = Overlay::None;
        }
    } else if (miniHoldsOverlay()) {
        if (h == H_MINI) toggleMini();
    } else if (overlay_ == Overlay::Message) {
        if (h == H_DLG_BTN0 || h == H_DLG_BTN0 + 1) {
            unsigned a = msg_.actions[h - H_DLG_BTN0];
            overlay_ = Overlay::None;
            if (a) execute(a);
        } else if (h == H_DLG_OUTSIDE) {
            overlay_ = Overlay::None;
        }
    } else {
        switch (h) {
        case H_MINI:         toggleMini(); break;
        case H_CMD_NEW:      execute(CMD_NEW); break;
        case H_CMD_UNDO:     execute(onlineGame() ? CMD_ONLINE_DRAW_CLAIM : CMD_UNDO); break;
        case H_CMD_REDO:     execute(onlineGame() ? CMD_ONLINE_RESIGN : CMD_REDO); break;
        case H_CMD_FLIP:     execute(CMD_FLIP); break;
        case H_CMD_HINT:     execute(CMD_HINT); break;
        case H_CMD_ONLINE:   execute(CMD_ONLINE); break;
        case H_CMD_SETTINGS: execute(CMD_SETTINGS); break;
        case H_CMD_LEVEL: {
            unsigned c = popupLevelMenu(computeLayout().cmd[5], settings_.level);
            if (c) execute(c);
            break;
        }
        default:
            if (h >= H_MENU0 && h < H_MENU0 + 4) openMenu(h - H_MENU0);
            else if (h >= H_TAB0 && h < H_TAB0 + 3) { tab_ = h - H_TAB0; scrollToEnd_ = true; }
            else if (h >= H_SQUARE && h < H_SQUARE + 64) onSquare(h - H_SQUARE);
            else selected_ = -1;
        }
    }
    hover_ = hitTest(x, y);
    host_.invalidate();
}

void App::onKey(int key, bool ctrl, bool shift) {
    if (miniHoldsOverlay()) {
        // Entrée ou Échap agiraient sur une boîte qu'on ne voit pas : seul Ctrl+M répond.
        if (ctrl && key == 'M') toggleMini();
        return;
    }
    if (overlay_ == Overlay::Online) {   // salon en ligne : Échap ferme, Entrée valide le pseudo
        if (key == key::Escape) {
            if (online_.editing && online_.phase != OnlinePhase::Off) online_.editing = false;
            else if (online_.phase == OnlinePhase::Lobby || online_.phase == OnlinePhase::Waiting) onlineBackground();   // on reste inscrit
            else onlineClose();
        }
        else if (key == key::Return && online_.editing) onlineValidatePseudo();
        else if (online_.editing && key == 'V' && ctrl) {   // coller dans le champ actif
            for (wchar_t c : host_.clipboardText()) if (c >= 32) onlineChar(c);
        }
        host_.invalidate();
        return;
    }
    if (key == key::Escape) {
        if (overlay_ == Overlay::Promotion) { promoFrom_ = promoTo_ = -1; }
        if (overlay_ != Overlay::None) overlay_ = Overlay::None;
        else { selected_ = -1; hintShown_ = false; }
    } else if (key == key::Return && overlay_ == Overlay::Message) {
        unsigned a = msg_.actions[0];
        overlay_ = Overlay::None;
        if (a) execute(a);
    } else if (overlay_ != Overlay::None) {
        return;
    } else if (ctrl && key == 'N') execute(CMD_NEW);
    else if (key == key::F2) execute(CMD_NEW);
    else if (ctrl && key == 'Z') execute(CMD_UNDO);
    else if (ctrl && key == 'Y') execute(CMD_REDO);
    else if (ctrl && key == 'R') execute(CMD_FLIP);
    else if (ctrl && key == 'I') execute(CMD_HINT);
    else if (ctrl && key == 'M') execute(CMD_MINI);
    else if (ctrl && key == 'V') execute(CMD_PASTE_FEN);
    else if (ctrl && key == 'L') execute(CMD_ONLINE);
    else if (ctrl && key == key::Return) execute(CMD_MOVE_NOW);
    else if (ctrl && shift && key == 'C') execute(CMD_COPY_PGN);
    else if (ctrl && key == key::Comma) execute(CMD_SETTINGS);
    else if (key == key::F1) execute(CMD_RULES);
    host_.invalidate();
}

// Clic sur une case : sélection de la pièce, puis clic sur une destination (point ou anneau vert).
// Le meilleur coup affiché (bleu) se joue d'un clic sur sa case d'arrivée.
void App::onSquare(int s) {
    if (!interactive()) return;
    const Board& b = game_.board();
    if (selected_ < 0 && bestShown() && s == shownBest().to) {
        const Move bm = shownBest();
        for (const Move& m : game_.coupsLegaux())
            if (m.from == bm.from && m.to == bm.to && m.promotion == bm.promotion) { playMove(m); return; }
    }
    if (selected_ >= 0 && s != selected_) {
        for (const Move& m : game_.coupsLegaux())
            if (m.from == selected_ && m.to == s) { tryMove(selected_, s); return; }
    }
    const bool own = b.pieceOn[s] != NO_PIECE && b.colorOn[s] == human();
    if (own) {
        if (s == selected_) { selected_ = -1; return; }   // second clic : désélection
        if (!game_.coupsDepuis(s).empty()) { selectPiece(s); hint_.clear(); }
        else {
            selected_ = -1;
            flash(game_.caseEchec() >= 0 ? tr(L"Votre roi est en échec : parez l'échec") : tr(L"Cette pièce ne peut pas bouger"), 2200);
        }
        return;
    }
    selected_ = -1;
}

void App::tryMove(int from, int to) {
    Move m;
    if (game_.estPromotion(from, to)) {
        if (settings_.autoQueen) {
            if (game_.trouverCoup(from, to, QUEEN, m)) playMove(m);
            return;
        }
        promoFrom_ = from;
        promoTo_ = to;
        selected_ = -1;
        overlay_ = Overlay::Promotion;
        host_.invalidate();
        return;
    }
    if (game_.trouverCoup(from, to, NO_PIECE, m)) playMove(m);
}

// ===========================================================================
// Commandes
bool App::enabled(unsigned cmd) const {
    if (onlineGame()) {   // partie en ligne : pas d'annulation ni d'IA
        switch (cmd) {
        case CMD_UNDO: case CMD_REDO: case CMD_MOVE_NOW: case CMD_PASTE_FEN: return false;
        case CMD_HINT: return onlinePlaying() && online_.synced && humanTurn();
        case CMD_ONLINE_DRAW_CLAIM: return onlinePlaying() && online_.synced && online_.snap.nulleReclamable;
        case CMD_ONLINE_RESIGN: return onlinePlaying() && online_.synced;
        case CMD_FLIP: return false;   // les couleurs sont attribuées par le serveur
        case CMD_ONLINE: return !onlinePlaying();
        default: return true;
        }
    }
    switch (cmd) {
    case CMD_UNDO: return game_.peutAnnuler() || (jobKind_ == JobKind::AiMove && !game_.historique().empty());
    case CMD_REDO: return !redo_.empty() && jobKind_ != JobKind::AiMove;
    case CMD_HINT: return humanTurn();
    case CMD_MOVE_NOW: return jobKind_ == JobKind::AiMove;
    case CMD_ONLINE_DRAW_CLAIM: case CMD_ONLINE_RESIGN: return false;
    default: return true;
    }
}

void App::execute(unsigned cmd) {
    if (cmd >= CMD_LEVEL0 && cmd < CMD_LEVEL0 + NUM_LEVELS) {
        settings_.level = int(cmd - CMD_LEVEL0);
        game_.setNiveau(Level(settings_.level));
        settings_.save();
    }
    else if (cmd >= CMD_THEME0 && cmd < CMD_THEME0 + 3) { settings_.themeMode = int(cmd - CMD_THEME0); settings_.save(); applyTheme(); }
    else if (cmd >= CMD_BOARD0 && cmd < CMD_BOARD0 + NUM_BOARD_THEMES) { settings_.boardTheme = int(cmd - CMD_BOARD0); settings_.save(); }
    else switch (cmd) {
    case CMD_NEW:
        if (onlinePlaying()) { execute(CMD_ONLINE_RESIGN); break; }
        // Partie contre l'ordinateur en cours, où vous avez déjà joué : confirmation (bouton,
        // Ctrl+N ou F2 pressés par mégarde). Rien à demander en début de partie ni une fois finie.
        if (!onlineGame() && !isOver() && game_.peutAnnuler()) {
            showMessage(tr(L"Nouvelle partie ?"), tr(L"La partie en cours sera perdue."),
                        tr(L"Nouvelle partie"), CMD_NEW_CONFIRMED, tr(L"Continuer"), CMD_NONE);
            break;
        }
        execute(CMD_NEW_CONFIRMED);
        break;
    case CMD_NEW_CONFIRMED:
        if (onlineGame()) onlineClose();   // partie en ligne terminée : retour au jeu contre l'ordinateur
        newGame();
        break;
    case CMD_ONLINE:
        if (online_.phase == OnlinePhase::Ended) execute(CMD_ONLINE_LOBBY);
        else if (!onlinePlaying()) onlineOpen();
        break;
    case CMD_ONLINE_LOBBY:
        // Fin de partie en ligne : retour au salon (le serveur nous y a déjà remis)
        if (net_) net_->quitterLaPartie();
        online_.phase = OnlinePhase::Lobby;
        online_.gameId = 0;
        online_.note.clear();
        overlay_ = Overlay::Online;
        break;
    case CMD_ONLINE_ACCEPT:
    case CMD_ONLINE_DECLINE:
        // Réponse à la boîte « Défi reçu » (le défi a pu être annulé entre-temps : sans effet)
        if (net_ && online_.promptId && online_.snap.idDefiRecu == online_.promptId) {
            net_->repondreAuDefi(online_.promptId, cmd == CMD_ONLINE_ACCEPT);
            online_.promptAnswered = true;
            if (cmd == CMD_ONLINE_DECLINE) online_.declinedId = online_.promptId;
        }
        break;
    case CMD_ONLINE_DRAW_CLAIM:
        if (enabled(CMD_ONLINE_DRAW_CLAIM) && net_) { net_->reclamerNulle(); flash(tr(L"Nulle réclamée…")); }
        break;
    case CMD_ONLINE_RESIGN:
        if (enabled(CMD_ONLINE_RESIGN))
            showMessage(tr(L"Abandonner la partie ?"), tr(L"Vous quitterez la partie en ligne, qui sera comptée perdue."),
                        tr(L"Abandonner"), CMD_ONLINE_RESIGN_CONFIRMED, tr(L"Continuer"), CMD_NONE);
        break;
    case CMD_ONLINE_RESIGN_CONFIRMED:
        if (onlinePlaying() && net_) {
            net_->quitterLaPartie();
            online_.phase = OnlinePhase::Ended;
            online_.endShown = true;
            online_.endText = tr(L"Vous avez abandonné la partie");
            if (jobKind_ == JobKind::Analysis) cancelJob();
            gameEnd_ = Clock::now();
            showMessage(tr(L"Partie abandonnée"), tr(L"Vous avez quitté la partie en ligne."),
                        tr(L"Retour au salon"), CMD_ONLINE_LOBBY, tr(L"Fermer"), CMD_NONE);
        }
        break;
    case CMD_UNDO:     if (enabled(CMD_UNDO)) undo(); break;
    case CMD_REDO:     if (enabled(CMD_REDO)) redo(); break;
    case CMD_FLIP:
        if (onlineGame()) break;   // en ligne, les couleurs sont attribuées par le serveur
        // Changer de camp démarre une nouvelle partie (sinon l'ordinateur jouerait contre
        // lui-même). Partie en cours : on demande confirmation.
        if (!game_.historique().empty() && !isOver())
            showMessage(tr(L"Retourner l'échiquier"),
                        settings_.flipped ? tr(L"Vous allez reprendre les Blancs. La partie en cours sera abandonnée et une nouvelle partie commencera.")
                                          : tr(L"Vous allez jouer les Noirs : l'ordinateur prend les Blancs et joue le premier coup. La partie en cours sera abandonnée."),
                        tr(L"Nouvelle partie"), CMD_FLIP_CONFIRMED, tr(L"Annuler#dialogue"), CMD_NONE);
        else
            execute(CMD_FLIP_CONFIRMED);
        break;
    case CMD_FLIP_CONFIRMED:
        settings_.flipped = !settings_.flipped;
        settings_.save();
        newGame();   // l'ordinateur joue le premier coup s'il a les Blancs
        if (game_.sideToMove() == human()) flash(settings_.flipped ? tr(L"Vous jouez les Noirs") : tr(L"Vous jouez les Blancs"), 2500);
        break;
    case CMD_HINT:     if (enabled(CMD_HINT)) hint(); break;
    case CMD_MOVE_NOW:
        // Interrompt la réflexion : le moteur renvoie le meilleur coup trouvé jusque-là
        if (enabled(CMD_MOVE_NOW) && jobCancel_) *jobCancel_ = true;
        break;
    case CMD_SETTINGS: openSettings(); break;
    case CMD_COPY_PGN: copyText(pgn()); flash(tr(L"Partie copiée dans le presse-papiers (PGN)"), 2000); break;
    case CMD_COPY_FEN:
        copyText(fromUtf8(game_.board().toFEN()));
        flash(tr(L"Position copiée dans le presse-papiers (FEN)"), 2000);
        break;
    case CMD_PASTE_FEN: {
        if (onlineGame()) break;   // pas pendant une partie en ligne
        // Position FEN : nouvelle partie depuis cette position, vous gardez votre couleur ;
        // si c'est à l'ordinateur de jouer, il joue.
        std::string f = toUtf8(host_.clipboardText());
        while (!f.empty() && std::isspace(static_cast<unsigned char>(f.back()))) f.pop_back();
        while (!f.empty() && std::isspace(static_cast<unsigned char>(f.front()))) f.erase(f.begin());
        if (f.size() >= 2 && f.front() == '[') {   // en-tête PGN : [FEN "…"]
            const size_t k = f.find("[FEN \"");
            const size_t q1 = k == std::string::npos ? std::string::npos : k + 5;
            const size_t q2 = q1 == std::string::npos ? std::string::npos : f.find('"', q1 + 1);
            f = (q2 != std::string::npos) ? f.substr(q1 + 1, q2 - q1 - 1) : std::string();
        }
        // Vérification sans toucher au moteur (un Game neuf réinitialiserait la table de
        // transposition, peut-être en pleine recherche) : mêmes conditions que nouvellePartieDepuisFEN
        Board probe;
        const bool ok = !f.empty() && probe.loadFEN(f) && popCount(probe.pieces[WHITE][KING]) == 1 &&
                        popCount(probe.pieces[BLACK][KING]) == 1 && !probe.inCheck(other(probe.sideToMove));
        if (ok) {
            newGame(&f);
            flash(tr(L"Position collée : nouvelle partie"), 2500);
        } else {
            flash(tr(L"Le presse-papiers ne contient pas de position FEN valide"), 2500);
        }
        break;
    }
    case CMD_QUIT:     host_.close(); break;
    case CMD_COORDS:   settings_.showCoords = !settings_.showCoords; settings_.save(); break;
    case CMD_EVAL:
    case CMD_BESTMOVE:
        if (cmd == CMD_EVAL) settings_.showEval = !settings_.showEval;
        else settings_.showBestMove = !settings_.showBestMove;
        settings_.save();
        if (analysisWanted() && humanTurn() && jobKind_ == JobKind::None) startJob(JobKind::Analysis);
        if (!analysisWanted() && jobKind_ == JobKind::Analysis && !hintShown_ && !hintPending_) cancelJob();
        break;
    case CMD_ANIM:      settings_.animate = !settings_.animate; settings_.save(); break;
    case CMD_AUTOQUEEN: settings_.autoQueen = !settings_.autoQueen; settings_.save(); break;
    case CMD_SOUND:     settings_.sounds = !settings_.sounds; settings_.save(); break;
    case CMD_MINI:      toggleMini(); break;
    case CMD_RULES:
        showMessage(tr(L"Règles du jeu"),
                    std::wstring(tr(L"Échecs (règles de la FIDE). Les Blancs commencent. Vous jouez les Blancs ; « Retourner l'échiquier » (Ctrl+R) lance une nouvelle partie avec les Noirs.\n\n"))
                    + tr(L"• Cliquez une pièce, puis l'une des cases marquées en vert (un anneau signale une prise).\n")
                    + tr(L"• Roque : déplacez le roi de deux cases vers la tour. Prise en passant et promotion sont prises en charge.\n")
                    + tr(L"• Le mat gagne la partie. Pat, triple répétition, règle des 50 coups et matériel insuffisant donnent la nulle.\n")
                    + tr(L"• En ligne, le serveur arbitre la partie ; la triple répétition et les 50 coups se réclament avec « Réclamer la nulle »."),
                    tr(L"Fermer"), CMD_NONE);
        break;
    case CMD_ABOUT:
        showMessage(tr(L"À propos d'Échecs"),
                    std::wstring(tr(ECHECS_ABOUT_TITLE)) + L"\n\n"
                    + tr(L"Moteur C++ : bitboards magiques, recherche alpha-bêta avec table de transposition, quiescence, ")
                    + tr(L"évaluation par réseau de neurones NNUE, bibliothèque d'ouvertures. Interface ")
                    + tr(ECHECS_ABOUT_UI) + L".\n\n"
                    + tr(L"Jeu en ligne : même serveur que la version web et l'application Android."),
                    tr(L"Fermer"), CMD_NONE);
        break;
    default: break;
    }
    host_.invalidate();
}

void App::openSettings() {
    draft_ = settings_;
    overlay_ = Overlay::Settings;
    host_.invalidate();
}

void App::showMessage(const std::wstring& title, const std::wstring& body,
                      const std::wstring& b0, unsigned a0, const std::wstring& b1, unsigned a1) {
    msg_.title = title; msg_.body = body;
    msg_.buttons[0] = b0; msg_.actions[0] = a0;
    msg_.buttons[1] = b1; msg_.actions[1] = a1;
    overlay_ = Overlay::Message;
    ++msgSerial_;
    host_.invalidate();
}

void App::copyText(const std::wstring& s) { host_.setClipboardText(s); }

// Notation algébrique du coup m dans la position courante (« Cf3 », « exd5 », « O-O », « Dh4# »)
std::wstring App::moveText(const Move& m) const {
    if (m.from < 0) return L"";
    Board b = game_.board();
    return fromUtf8(notationCoup(b, game_.coupsLegaux(), m));
}

// Partie au format PGN (notation anglaise, comme l'exige le format)
std::wstring App::pgn() const {
    std::string res = "*";
    switch (game_.etat()) {
    case GameState::MatBlancsGagnent: res = "1-0"; break;
    case GameState::MatNoirsGagnent:  res = "0-1"; break;
    case GameState::EnCours: break;
    default: res = "1/2-1/2"; break;
    }
    std::string me = toUtf8(tr(L"Vous")), bot = toUtf8(tr(L"Ordinateur")) + " (" + toUtf8(tr(LEVEL_NAMES[settings_.level])) + ")";
    if (onlineGame()) { me = online_.snap.pseudo; bot = online_.opponent; }
    std::string s = "[Event \"" + std::string(onlineGame() ? "Partie en ligne" : "Partie contre l'ordinateur") + "\"]\r\n";
    s += "[White \"" + (human() == WHITE ? me : bot) + "\"]\r\n[Black \"" + (human() == WHITE ? bot : me) + "\"]\r\n";
    s += "[Result \"" + res + "\"]\r\n";
    Board b;
    b.setStartPos();
    const std::string startFen = game_.fenDepart();
    if (startFen != b.toFEN()) {
        s += "[SetUp \"1\"]\r\n[FEN \"" + startFen + "\"]\r\n";
        b.loadFEN(startFen);
    }
    s += "\r\n";
    const Langue keep = langueCourante();
    definirLangue(Langue::EN);
    int col = 0;
    auto add = [&](const std::string& t) {
        if (col + t.size() > 78) { s += "\r\n"; col = 0; }
        else if (col) { s += " "; ++col; }
        s += t; col += int(t.size());
    };
    const auto& mv = game_.historique();
    for (size_t i = 0; i < mv.size(); ++i) {
        if (b.sideToMove == WHITE) add(std::to_string(b.fullmoveNumber) + ".");
        else if (i == 0) add(std::to_string(b.fullmoveNumber) + "...");
        std::vector<Move> legal;
        generateLegalMoves(b, legal);
        add(notationCoup(b, legal, mv[i].move));
        Undo u;
        b.makeMove(mv[i].move, u);
    }
    definirLangue(keep);
    add(res);
    return fromUtf8(s + "\r\n");
}

// ===========================================================================
// Déroulement de la partie
void App::playSound(bool capture) {
    if (!settings_.sounds) return;
    host_.playSound(capture ? sndCapture_ : sndMove_);
}

// 'send' : en ligne, le coup du joueur part au serveur ; ceux de l'adversaire, reçus du
// serveur, sont rejoués ici avec send = false.
void App::playMove(const Move& move, bool send) {
    // Copie indispensable : 'move' désigne souvent un élément de game_.coupsLegaux() (meilleur
    // coup, coup de secours), que game_.jouer() régénère. Sans elle, le coup envoyé au serveur
    // était lu dans la liste des coups de l'ADVERSAIRE : refusé, puis annulé à la resynchronisation.
    const Move m = move;
    if (jobKind_ == JobKind::Analysis) cancelJob();
    hintPending_ = false;
    hintShown_ = false;
    const Color mover = game_.sideToMove();
    if (!onlineGame() && mover == human()) redo_.clear();
    anim_.before = game_.board();
    anim_.move = m;
    anim_.start = Clock::now();
    anim_.ms = settings_.animate ? (m.isCastleKingside || m.isCastleQueenside ? 260.f : 200.f) : 0.f;
    anim_.active = settings_.animate;
    selected_ = -1;
    hint_.clear();
    game_.jouer(m);
    if (onlinePlaying() && send && mover == human() && net_) {
        online_.sending = true;
        online_.sentAt = Clock::now();
        net_->jouerCoup(m);
    }
    scrollToEnd_ = true;
    playSound(m.captured != NO_PIECE);
    if (anim_.active) host_.setTimer(TIMER_ANIM, 10);
    else afterMove();
    host_.invalidate();
}

void App::finishAnimation() {
    if (!anim_.active) return;
    anim_.active = false;
    host_.killTimer(TIMER_ANIM);
    afterMove();
}

void App::afterMove() {
    if (onlineGame()) {   // le serveur arbitre la fin de partie ; l'adversaire joue à distance
        if (onlinePlaying() && online_.synced && !isOver() && game_.sideToMove() == human() && analysisWanted())
            startJob(JobKind::Analysis);   // évaluation / meilleur coup, si activés
        host_.invalidate();
        return;
    }
    if (isOver()) {
        if (!resultShown_) showResult();
    } else if (game_.sideToMove() == ai()) {
        startJob(JobKind::AiMove);
    } else if (analysisWanted()) {
        startJob(JobKind::Analysis);
    }
    host_.invalidate();
}

void App::showResult() {
    resultShown_ = true;
    gameEnd_ = Clock::now();
    std::wstring title, body;
    switch (game_.etat()) {
    case GameState::MatBlancsGagnent:
    case GameState::MatNoirsGagnent:
        title = humanWon() ? tr(L"Échec et mat, vous avez gagné ! \U0001F389") : tr(L"Échec et mat");
        body = humanWon() ? tr(L"Le roi adverse ne peut plus échapper à l'échec.") : tr(L"Votre roi ne peut plus échapper à l'échec : l'ordinateur a gagné.");
        break;
    case GameState::Pat:
        title = tr(L"Pat : partie nulle");
        body = tr(L"Le camp au trait n'a aucun coup légal mais n'est pas en échec.");
        break;
    case GameState::NulleRepetition:
        title = tr(L"Partie nulle");
        body = tr(L"La même position est apparue trois fois.");
        break;
    case GameState::NulleCinquanteCoups:
        title = tr(L"Partie nulle");
        body = tr(L"50 coups de chaque côté sans prise ni mouvement de pion.");
        break;
    default:
        title = tr(L"Partie nulle");
        body = tr(L"Matériel insuffisant : aucun camp ne peut plus mater.");
        break;
    }
    body += tr(L"\nPartie jouée en ") + std::to_wstring(game_.historique().size()) + tr(L" demi-coups.");
    host_.beep(humanWon());
    showMessage(title, body, tr(L"Nouvelle partie"), CMD_NEW_CONFIRMED, tr(L"Fermer"), CMD_NONE);
}

// Un seul fil de travail à la fois : le moteur n'est pas réentrant (état global dans search.cpp).
void App::startJob(JobKind kind) {
    cancelJob();
    jobKind_ = kind;
    const uint64_t token = ++jobToken_;
    const Board pos = game_.board();
    const std::vector<uint64_t> hist = game_.hashHistory();
    Host* host = &host_;
    App* self = this;
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    jobCancel_ = cancel;
    if (kind == JobKind::AiMove) {
        const Level level = Level(settings_.level);
        // L'analyse continue partage la table de transposition du moteur : ses entrées profondes
        // donneraient aux niveaux bridés (Débutant : profondeur 2) une vue bien plus lointaine que
        // la leur. On la vide donc avant le coup de l'ordinateur si l'analyse a tourné.
        const bool clearTT = analysedSinceAi_;
        analysedSinceAi_ = false;
        worker_ = std::thread([host, self, token, pos, hist, level, cancel, clearTT] {
            definirDrapeauArret(cancel.get());
            const auto t0 = Clock::now();
            if (clearTT) initTranspositionTable(64);
            int depth = 0, score = 0;
            uint64_t nodes = 0;
            const Move m = choisirCoupMoteur(pos, hist, level, &depth, &nodes, &score);
            // Comme la version web : au moins 400 ms, pour que la réponse ne paraisse pas instantanée
            while (Clock::now() - t0 < std::chrono::milliseconds(400) && !cancel->load())
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            definirDrapeauArret(nullptr);
            JobResult res{ token, JobKind::AiMove, m, score, depth, nodes, pos.hashKey };
            host->post([self, res] { self->onJobDone(res); });
        });
    } else {
        // Analyse continue, pleine force ; la carte s'actualise à chaque profondeur terminée
        analysedSinceAi_ = true;
        if (analysis_.hash != pos.hashKey) analysis_ = AnalysisInfo{};
        const uint64_t hash = pos.hashKey;
        worker_ = std::thread([host, self, token, pos, hist, cancel, hash] {
            definirDrapeauArret(cancel.get());
            Board b = pos;
            SearchResult r = searchBestMove(b, ANALYSIS_MAX_DEPTH, ANALYSIS_MAX_MS, hist, [host, self, token, hash](const InfoRecherche& i) {
                const InfoMsg msg{ token, hash, i };
                host->post([self, msg] { self->onAnalysisInfo(msg); });
            });
            definirDrapeauArret(nullptr);
            JobResult res{ token, JobKind::Analysis, r.bestMove, r.score, r.depthReached, r.nodes, hash };
            host->post([self, res] { self->onJobDone(res); });
        });
    }
    host_.invalidate();
}

void App::cancelJob() {
    if (worker_.joinable()) {
        // Le drapeau propre au job est armé avant le lancement du fil et ne peut pas être effacé
        // par le début de la recherche (contrairement à requestStop seul) : l'arrêt est immédiat.
        if (jobCancel_) *jobCancel_ = true;
        requestStop();
        worker_.join();
    }
    ++jobToken_;
    jobKind_ = JobKind::None;
}

void App::newGame(const std::string* fen) {
    cancelJob();
    anim_.active = false;
    host_.killTimer(TIMER_ANIM);
    overlay_ = overlay_ == Overlay::Promotion ? Overlay::None : overlay_;
    game_.setNiveau(Level(settings_.level));
    if (!fen || !game_.nouvellePartieDepuisFEN(*fen, human())) game_.nouvellePartie(human());
    analysedSinceAi_ = false;   // nouvellePartie vide la table de transposition
    boardFromOnline_ = false;
    redo_.clear();
    selected_ = -1;
    promoFrom_ = promoTo_ = -1;
    hint_.clear();
    hintPending_ = hintShown_ = false;
    // Le masquage du meilleur coup (sélection d'une pièce) vaut pour un tour de LA partie en
    // cours : une nouvelle partie repasse par la position initiale, de même hachage
    bestHiddenHash_ = 0;
    analysis_ = AnalysisInfo{};
    resultShown_ = false;
    gameStart_ = Clock::now();
    gameEnd_ = Clock::time_point{};
    scrollToEnd_ = true;
    if (overlay_ == Overlay::Message) overlay_ = Overlay::None;
    afterMove();   // l'ordinateur joue le premier coup s'il a les Blancs
}

void App::undo() {
    cancelJob();
    anim_.active = false;
    host_.killTimer(TIMER_ANIM);
    const std::vector<PlayedMove> before = game_.historique();
    bool done = game_.annulerCoupJoueur();
    // Ordinateur en pleine réflexion sur votre premier coup (peutAnnuler est alors faux quand il a
    // les Blancs) : on reprend au moins votre dernier coup
    if (!done && !before.empty() && game_.sideToMove() == ai()) done = game_.annulerDemiCoup();
    if (!done) { afterMove(); return; }
    std::vector<Move> group;
    for (size_t i = game_.historique().size(); i < before.size(); ++i) group.push_back(before[i].move);
    if (!group.empty()) redo_.push_back(group);
    selected_ = -1;
    hint_.clear();
    hintPending_ = hintShown_ = false;
    // Le masquage du meilleur coup (sélection d'une pièce) vaut pour un tour de LA partie en
    // cours : une nouvelle partie repasse par la position initiale, de même hachage
    bestHiddenHash_ = 0;
    if (resultShown_) { resultShown_ = false; gameEnd_ = Clock::time_point{}; }
    if (overlay_ == Overlay::Message) overlay_ = Overlay::None;
    scrollToEnd_ = true;
    afterMove();
}

void App::redo() {
    if (redo_.empty()) return;
    cancelJob();
    anim_.active = false;
    host_.killTimer(TIMER_ANIM);
    std::vector<Move> group = std::move(redo_.back());
    redo_.pop_back();
    for (const Move& m : group) game_.jouer(m);
    selected_ = -1;
    hintPending_ = hintShown_ = false;
    // Le masquage du meilleur coup (sélection d'une pièce) vaut pour un tour de LA partie en
    // cours : une nouvelle partie repasse par la position initiale, de même hachage
    bestHiddenHash_ = 0;
    scrollToEnd_ = true;
    afterMove();
}

void App::hint() {
    selected_ = -1;
    bestHiddenHash_ = 0;
    const bool current = analysis_.valid && analysis_.hash == posHash() && analysis_.best.from >= 0;
    if (current && (analysis_.depth >= HINT_DEPTH || analysis_.mateWhite != 0 || jobKind_ != JobKind::Analysis)) {
        hintMove_ = analysis_.best;
        hintShown_ = true;
    } else {
        hintPending_ = true;
        if (jobKind_ != JobKind::Analysis) startJob(JobKind::Analysis);
    }
    host_.invalidate();
}

// ===========================================================================
// Points d'entrée de la plateforme
void App::start() {
    applyTheme();
    host_.setTimer(TIMER_CLOCK, 1000);
    afterMove();
}

void App::shutdown() {
    if (net_) {
        // Quitter proprement la partie et le salon : le fil réseau traite les commandes dans
        // l'ordre ; on lui laisse au plus deux secondes avant de l'arrêter.
        if (onlinePlaying()) net_->quitterLaPartie();
        net_->seDeconnecter();
        const auto t0 = Clock::now();
        while (net_->instantane().phase != online::Phase::Deconnecte && Clock::now() - t0 < std::chrono::seconds(2))
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        net_->arreter();
        net_.reset();
    }
    cancelJob();
    settings_.save();
}

void App::mouseLeave() {
    hover_ = H_NONE;
    host_.invalidate();
}

void App::wheel(float notches) {
    if (hover_ == H_MOVELIST) {
        moveScroll_ -= notches * 3 * 26;
        host_.invalidate();
    }
}

void App::character(wchar_t c) {
    if (overlay_ == Overlay::Online && online_.editing) {
        onlineChar(c);
        host_.invalidate();
    }
}

void App::timer(int id) {
    if (id == TIMER_ANIM) {
        if (anim_.active &&
            std::chrono::duration<float, std::milli>(Clock::now() - anim_.start).count() >= anim_.ms)
            finishAnimation();
        host_.invalidate();
    } else if (id == TIMER_HINT) {
        host_.killTimer(TIMER_HINT);
        hint_.clear();
        host_.invalidate();
    } else if (id == TIMER_CLOCK) {
        if (!isOver()) host_.invalidate();
    }
}

// Barre de titre personnalisée : zones de déplacement et boutons système
CaptionHit App::captionHit(float x, float y) const {
    if (mini_) {
        // Toute la barre déplace la fenêtre, sauf « agrandir » (traité comme un clic ordinaire)
        if (y >= MINI_H) return CaptionHit::Client;
        const Layout M = computeLayout();
        if (contains(M.btnClose, x, y)) return CaptionHit::Close;
        if (contains(M.btnMax, x, y)) return CaptionHit::Client;
        return CaptionHit::Caption;
    }
    if (y >= TITLE_H) return CaptionHit::Client;
    const Layout L = computeLayout();
    if (contains(L.btnClose, x, y)) return CaptionHit::Close;
    if (contains(L.btnMax, x, y)) return CaptionHit::Maximize;
    if (contains(L.btnMin, x, y)) return CaptionHit::Minimize;
    if (overlay_ == Overlay::None)
        for (int i = 0; i < 4; ++i) if (contains(L.menus[i], x, y)) return CaptionHit::Client;
    return CaptionHit::Caption;
}

int captionToHit(CaptionHit h) {
    return h == CaptionHit::Minimize ? H_MIN : h == CaptionHit::Maximize ? H_MAX : h == CaptionHit::Close ? H_CLOSE : H_NONE;
}

void App::setCaptionHover(CaptionHit h) {
    const int v = captionToHit(h);
    if (v == ncHover_) return;
    ncHover_ = v;
    if (v != H_NONE) hover_ = H_NONE;
    else ncPressed_ = H_NONE;
    host_.invalidate();
}

void App::setCaptionPressed(CaptionHit h) {
    const int v = captionToHit(h);
    if (v == ncPressed_) return;
    ncPressed_ = v;
    host_.invalidate();
}

bool App::handCursor() const {
    if (overlay_ == Overlay::Promotion) return hover_ >= H_PROMO && hover_ < H_PROMO + 4;
    if (!(hover_ >= H_SQUARE && hover_ < H_SQUARE + 64) || !interactive()) return false;
    const int s = hover_ - H_SQUARE;
    const Board& b = game_.board();
    if (b.pieceOn[s] != NO_PIECE && b.colorOn[s] == human()) return true;
    if (bestShown() && s == shownBest().to) return true;
    if (selected_ >= 0)
        for (const Move& m : game_.coupsLegaux()) if (m.from == selected_ && m.to == s) return true;
    return false;
}

void App::onAnalysisInfo(const InfoMsg& msg) {
    if (msg.token != jobToken_ || msg.hash != posHash()) return;
    const InfoRecherche& i = msg.info;
    const bool white = game_.sideToMove() == WHITE;
    analysis_.valid = true;
    analysis_.hash = msg.hash;
    analysis_.depth = i.profondeur;
    analysis_.scoreWhite = white ? i.scoreCp : -i.scoreCp;
    analysis_.mateWhite = i.estMat ? (white ? i.matEnCoups : -i.matEnCoups) : 0;
    if (i.estMat) analysis_.scoreWhite = analysis_.mateWhite > 0 ? 10000 : -10000;
    analysis_.best = i.meilleurCoup;
    analysis_.nodes = i.noeuds;
    analysis_.timeMs = i.tempsMs;
    if (hintPending_ && (i.profondeur >= HINT_DEPTH || i.estMat)) { hintPending_ = false; hintShown_ = true; selected_ = -1; }
    if (hintShown_) hintMove_ = analysis_.best;   // l'indice suit l'analyse qui s'approfondit
    host_.invalidate();
}

void App::onJobDone(const JobResult& res) {
    if (res.token != jobToken_) return;   // résultat périmé
    if (worker_.joinable()) worker_.join();
    jobKind_ = JobKind::None;
    if (res.kind == JobKind::AiMove) {
        if (!isOver() && game_.sideToMove() == ai() && res.hash == posHash()) {
            Move m;
            if (res.best.from >= 0 && game_.trouverCoup(res.best.from, res.best.to, res.best.promotion, m)) playMove(m);
            else if (!game_.coupsLegaux().empty()) playMove(game_.coupsLegaux().front());
        }
    } else if (res.hash == posHash()) {
        // Fin de l'analyse (temps écoulé, mat trouvé ou profondeur maximale)
        if (!analysis_.valid && res.best.from >= 0) {
            analysis_.valid = true;
            analysis_.hash = res.hash;
            analysis_.best = res.best;
            analysis_.depth = res.depth;
            analysis_.scoreWhite = game_.sideToMove() == WHITE ? res.scoreStm : -res.scoreStm;
        }
        if (res.nodes) analysis_.nodes = res.nodes;
        if (hintPending_ && analysis_.valid) {
            hintPending_ = false;
            hintMove_ = analysis_.best;
            hintShown_ = true;
            selected_ = -1;
        }
    }
    host_.invalidate();
}

// ===========================================================================
// Jeu en ligne : même serveur que la version web et l'application Android (api.php).
// Le protocole et la boucle de sondage vivent dans core/net (Reseau, online::Client) : ils
// tournent sur leur propre fil et publient un instantané, que l'on recopie ici à chaque
// notification. Le serveur vérifie chaque coup et arbitre la fin de partie ; l'historique des
// coups est reconstruit localement à partir des positions reçues (deduireCoups).
void App::onlineOpen() {
    overlay_ = Overlay::Online;
    online_.note.clear();
    if (online_.phase == OnlinePhase::Off) {
        if (settings_.onlinePseudo.empty()) onlineStartEdit();
        else onlineConnect();
    }
    host_.invalidate();
}

void App::onlineConnect() {
    const std::string url = toUtf8(onlineServer());
    if (!net_ || netUrl_ != url) {
        // Le fil réseau est lié à une adresse : nouveau serveur, nouveau fil (et nouveau transport,
        // que le fil utilise : détruit après lui)
        if (net_) { net_->seDeconnecter(); net_->arreter(); net_.reset(); }
        transport_ = host_.makeTransport();
        Host* host = &host_;
        App* self = this;
        net_ = std::make_unique<Reseau>(*transport_, url, [host, self] {
            host->post([self] { self->onNetUpdate(); });   // appelé depuis le fil réseau
        });
        netUrl_ = url;
        net_->demarrer();
    }
    online_.phase = OnlinePhase::Connecting;
    online_.note = tr(L"Connexion au serveur…");
    net_->seConnecter(toUtf8(settings_.onlinePseudo));
}

void App::onlineClose() {
    if (net_) {
        if (onlinePlaying()) net_->quitterLaPartie();
        net_->seDeconnecter();
    }
    online_ = OnlineState{};
    if (overlay_ == Overlay::Online) overlay_ = Overlay::None;
    // Retour au jeu contre l'ordinateur : l'échiquier ne doit pas garder la partie en ligne, que
    // l'ordinateur reprendrait à son compte
    if (boardFromOnline_) newGame();
    host_.invalidate();
}

// Ferme la fenêtre du salon SANS se déconnecter : on joue contre l'ordinateur en attendant, et
// un défi reçu s'annonce par une boîte (onlineChallengePrompt).
void App::onlineBackground() {
    overlay_ = Overlay::None;
    online_.editing = false;
    // L'échiquier montre encore la partie en ligne qui vient de finir : l'ordinateur ne doit pas
    // la reprendre à son compte.
    if (boardFromOnline_ || isOver()) newGame();
    flash(tr(L"Inscrit au salon : un défi reçu s'affichera ici"), 4000);
    host_.invalidate();
}

// Défi reçu pendant le jeu solo : boîte « Accepter / Refuser ». Appelée à chaque instantané du
// réseau ; elle attend qu'aucune autre fenêtre ne soit ouverte, et se referme d'elle-même si le
// défi est annulé ou expire.
void App::onlineChallengePrompt() {
    const int id = online_.snap.idDefiRecu;
    const bool promptOpen = overlay_ == Overlay::Message && online_.promptSerial == msgSerial_ && online_.promptId != 0;
    if (promptOpen && id != online_.promptId) { overlay_ = Overlay::None; online_.promptId = 0; }
    // Boîte fermée sans réponse (Échap, clic à côté) : c'est un refus, pour ne pas laisser l'autre attendre.
    if (!promptOpen && online_.promptId && id == online_.promptId && !online_.promptAnswered && net_) {
        net_->repondreAuDefi(id, false);
        online_.declinedId = id;
        online_.promptAnswered = true;
    }
    if (online_.phase != OnlinePhase::Lobby || overlay_ != Overlay::None) return;
    if (!id || id == online_.declinedId || id == online_.promptId) return;
    online_.promptId = id;
    online_.promptAnswered = false;
    host_.beep(true);
    std::wstring body = fromUtf8(online_.snap.defiDe) + tr(L" vous propose une partie en ligne.");
    if (!game_.historique().empty() && !isOver()) body += tr(L"\nSi vous acceptez, la partie en cours contre l'ordinateur sera abandonnée.");
    showMessage(tr(L"Défi reçu"), body, tr(L"Accepter"), CMD_ONLINE_ACCEPT, tr(L"Refuser"), CMD_ONLINE_DECLINE);
    online_.promptSerial = msgSerial_;
}

void App::onlineStartEdit() {
    online_.editing = true;
    online_.focus = 0;
    online_.edit = settings_.onlinePseudo;
    online_.editServer = onlineServer();
    online_.note.clear();
}

// Écran de connexion validé : pseudo obligatoire ; serveur vide = adresse par défaut, et
// « https:// » ajouté s'il manque. Nouvelle session sur le serveur choisi.
void App::onlineValidatePseudo() {
    auto trim = [](std::wstring v) {
        while (!v.empty() && iswspace(v.back())) v.pop_back();
        while (!v.empty() && iswspace(v.front())) v.erase(v.begin());
        return v;
    };
    const std::wstring p = trim(online_.edit);
    if (p.empty()) { online_.focus = 0; online_.note = tr(L"Choisissez un pseudo."); return; }
    std::wstring srv = trim(online_.editServer);
    if (!srv.empty() && srv.rfind(L"http://", 0) != 0 && srv.rfind(L"https://", 0) != 0) srv = L"https://" + srv;
    if (srv == fromUtf8(urlServerDefault())) srv.clear();   // suit l'adresse par défaut des versions futures
    online_.editing = false;
    settings_.onlinePseudo = p;
    settings_.onlineServer = srv;
    settings_.save();
    if (net_ && online_.phase != OnlinePhase::Off) net_->seDeconnecter();   // nouvelle session
    online_.challengeTo.clear();
    onlineConnect();
}

void App::onlineChar(wchar_t c) {
    std::wstring& field = online_.focus == 1 ? online_.editServer : online_.edit;
    const size_t maxLen = online_.focus == 1 ? 400 : 20;
    if (c == L'\t') online_.focus = 1 - online_.focus;
    else if (c == L'\b') { if (!field.empty()) field.pop_back(); }
    else if (c == L'\r' || c == L'\n' || c == 27 || c == 22) {}   // Entrée, Échap, Ctrl+V : gérés ailleurs
    else if (c >= 32 && field.size() < maxLen) field += c;
}

// Nouvel instantané du fil réseau
void App::onNetUpdate() {
    if (!net_ || online_.phase == OnlinePhase::Off) return;   // notification tardive après fermeture
    const std::string lastMessage = online_.snap.message;
    online_.snap = net_->instantane();
    const InstantaneReseau& s = online_.snap;
    switch (s.phase) {
    case online::Phase::Deconnecte:
        if (online_.phase == OnlinePhase::Connecting && !s.message.empty()) {
            online_.phase = OnlinePhase::Off;
            online_.note = tr(L"Connexion impossible : ") + netErrorText(s.message) + tr(L"\nServeur : ") + onlineServer();
        } else if (onlinePlaying()) {
            online_.snap.issue = online::Issue::Abandonnee;
            onlineEnd();
        }
        break;
    case online::Phase::Lobby:
    case online::Phase::DefiEnvoye:
        if (online_.phase == OnlinePhase::Connecting) { online_.phase = OnlinePhase::Lobby; online_.note.clear(); }
        if (online_.phase == OnlinePhase::Lobby && s.phase == online::Phase::DefiEnvoye) online_.phase = OnlinePhase::Waiting;
        else if (online_.phase == OnlinePhase::Waiting && s.phase == online::Phase::Lobby) {
            online_.phase = OnlinePhase::Lobby;
            online_.note = tr(L"Pas de réponse de ") + fromUtf8(online_.challengeTo) + tr(L" (défi refusé ou expiré).");
        } else if (online_.phase == OnlinePhase::Lobby && !online_.challengeTo.empty() && !s.message.empty() &&
                   s.message != lastMessage) {
            online_.note = tr(L"Défi impossible : ") + netErrorText(s.message);
            online_.challengeTo.clear();
        }
        if (onlinePlaying()) onlineEnd();   // la partie a disparu du serveur
        break;
    case online::Phase::EnPartie:
        if (s.idPartie != 0 && (online_.gameId != s.idPartie || !onlineGame())) onlineEnterGame();
        if (onlinePlaying()) onlinePosition();
        break;
    case online::Phase::PartieFinie:
        if (onlinePlaying()) { onlinePosition(); onlineEnd(); }
        break;
    }
    onlineChallengePrompt();
    host_.invalidate();
}

void App::onlineEnterGame() {
    const InstantaneReseau& s = online_.snap;
    cancelJob();
    anim_.active = false;
    host_.killTimer(TIMER_ANIM);
    online_.phase = OnlinePhase::Playing;
    online_.gameId = s.idPartie;
    // La couleur n'est connue qu'avec le premier état de la partie (partieValide) : un sondage du
    // salon peut annoncer la partie avant. Voir onlinePosition.
    online_.colorKnown = s.partieValide;
    online_.myColor = s.jeSuisBlanc ? WHITE : BLACK;
    online_.opponent = s.adversaire;
    online_.synced = false;
    online_.sending = false;
    online_.endShown = false;
    online_.endText.clear();
    online_.challengeTo.clear();
    online_.note.clear();
    if (overlay_ == Overlay::Online || overlay_ == Overlay::Promotion) overlay_ = Overlay::None;
    game_.nouvellePartie(human());
    analysedSinceAi_ = false;
    boardFromOnline_ = true;
    redo_.clear();
    selected_ = -1;
    promoFrom_ = promoTo_ = -1;
    hint_.clear();
    hintPending_ = hintShown_ = false;
    // Le masquage du meilleur coup (sélection d'une pièce) vaut pour un tour de LA partie en
    // cours : une nouvelle partie repasse par la position initiale, de même hachage
    bestHiddenHash_ = 0;
    analysis_ = AnalysisInfo{};
    resultShown_ = false;
    gameStart_ = Clock::now();
    gameEnd_ = Clock::time_point{};
    scrollToEnd_ = true;
    host_.beep(false);
    if (online_.colorKnown)
        flash(human() == WHITE ? tr(L"Partie en ligne : vous avez les Blancs") : tr(L"Partie en ligne : vous avez les Noirs"), 3000);
}

// Position reçue du serveur : coup(s) de l'adversaire, confirmation du nôtre, ou désaccord
void App::onlinePosition() {
    const InstantaneReseau& s = online_.snap;
    if (!s.partieValide || s.fen.empty()) return;
    if (!s.adversaire.empty()) online_.opponent = s.adversaire;
    if (!online_.colorKnown) {
        online_.colorKnown = true;
        online_.myColor = s.jeSuisBlanc ? WHITE : BLACK;
        game_.nouvellePartie(human());
        bestHiddenHash_ = 0;
        flash(human() == WHITE ? tr(L"Partie en ligne : vous avez les Blancs") : tr(L"Partie en ligne : vous avez les Noirs"), 3000);
    }
    Board srv;
    if (!srv.loadFEN(s.fen)) return;
    if (samePosition(game_.board(), srv)) {
        online_.sending = false;   // notre coup est enregistré (ou rien de neuf)
        if (!online_.synced) { online_.synced = true; afterMove(); }
        return;
    }
    // Coup(s) joué(s) depuis notre position : on les rejoue, le dernier animé
    std::vector<Move> coups;
    if (deduireCoups(game_.board(), s.fen, coups) && !coups.empty()) {
        online_.sending = false;
        online_.synced = true;
        if (anim_.active) finishAnimation();
        for (size_t i = 0; i + 1 < coups.size(); ++i) game_.jouer(coups[i]);
        playMove(coups.back(), false);
        return;
    }
    // Notre coup est parti mais le serveur ne l'a pas encore pris en compte : un sondage antérieur
    // à son traitement montre encore la position d'avant. On patiente quelques secondes.
    if (online_.sending && !game_.historique().empty()) {
        Board before = game_.board();
        before.unmakeMove(game_.historique().back().move, game_.historique().back().undo);
        if (samePosition(before, srv) && Clock::now() - online_.sentAt < std::chrono::seconds(6)) return;
    }
    // Désaccord (coup refusé, reprise de partie, sondages manqués) : la position du serveur fait foi
    if (game_.nouvellePartieDepuisFEN(s.fen, human())) {
        if (online_.synced && !online_.sending) flash(tr(L"Partie resynchronisée avec le serveur"), 2500);
        else if (online_.sending) flash(tr(L"Coup refusé par le serveur"), 2500);
        online_.sending = false;
        online_.synced = true;
        selected_ = -1;
        anim_.active = false;
        bestHiddenHash_ = 0;
        scrollToEnd_ = true;
        afterMove();
    }
}

void App::onlineEnd() {
    if (online_.endShown) return;
    online_.endShown = true;
    online_.phase = OnlinePhase::Ended;
    if (jobKind_ == JobKind::Analysis) cancelJob();
    hintShown_ = hintPending_ = false;
    gameEnd_ = Clock::now();
    const InstantaneReseau& s = online_.snap;
    const std::wstring opp = online_.opponent.empty() ? tr(L"L'adversaire") : fromUtf8(online_.opponent);
    std::wstring title, body;
    bool won = false;
    switch (s.issue) {
    case online::Issue::VictoireP1:
    case online::Issue::VictoireP2: {
        won = (s.issue == online::Issue::VictoireP1) == (human() == WHITE);
        const bool mate = causeDeFin(game_.board(), game_.coupsLegaux()) != CauseFin::Aucune;
        title = won ? tr(L"Victoire ! \U0001F389") : tr(L"Défaite");
        body = mate ? (won ? tr(L"Échec et mat : vous avez gagné.") : tr(L"Échec et mat : ") + opp + tr(L" a gagné."))
                    : (won ? opp + tr(L" a perdu la partie.") : tr(L"Vous avez perdu la partie."));
        online_.endText = (won ? tr(L"Victoire contre ") : tr(L"Défaite contre ")) + opp;
        break;
    }
    case online::Issue::Nulle: {
        const std::string& r = s.raisonNulle;
        title = r == "pat" ? tr(L"Pat : partie nulle") : tr(L"Partie nulle");
        body = r == "pat" ? tr(L"Le camp au trait n'a aucun coup légal mais n'est pas en échec.")
             : (r == "repetition" || r == "auto-repetition") ? tr(L"La même position est apparue plusieurs fois.")
             : (r == "50coups" || r == "auto-50coups") ? tr(L"50 coups de chaque côté sans prise ni mouvement de pion.")
                                                        : tr(L"Partie nulle.");
        online_.endText = tr(L"Partie nulle contre ") + opp;
        break;
    }
    case online::Issue::Abandonnee:
        title = tr(L"Partie interrompue");
        body = opp + tr(L" a quitté la partie, ou la connexion a été perdue.");
        online_.endText = tr(L"Partie interrompue");
        won = true;
        break;
    default:
        title = tr(L"Partie terminée");
        body = tr(L"La partie n'existe plus sur le serveur.");
        online_.endText = tr(L"Partie terminée");
        break;
    }
    body += tr(L"\nPartie jouée en ") + std::to_wstring(game_.historique().size()) + tr(L" demi-coups.");
    host_.beep(won);
    showMessage(title, body, tr(L"Retour au salon"), CMD_ONLINE_LOBBY, tr(L"Fermer"), CMD_NONE);
}

// --- Fenêtre « Jouer en ligne » (salon) --------------------------------------
// Types de boutons : 0 Fermer, 1 Modifier / Connexion (pseudo et serveur), 2 Défier, 3 Accepter,
// 4 Refuser, 5 Annuler le défi, 6 Réessayer, 8 et 9 champs de saisie (pseudo, serveur)
// Erreur réseau (transports Windows/Linux) ou message d'erreur du serveur -> texte affiché
std::wstring App::netErrorText(const std::string& why) const {
    static const std::pair<const char*, const wchar_t*> codes[] = {
        { "forbidden", L"accès refusé" }, { "not_found", L"introuvable" },
        { "not_registered", L"session inconnue" }, { "not_your_turn", L"ce n'est pas votre tour" },
        { "illegal_move", L"coup illégal" }, { "invalid_move", L"coup illégal" },
        { "player_unavailable", L"joueur indisponible" }, { "unknown_action", L"requête invalide" },
    };
    for (const auto& [code, fr] : codes) if (why == code) return tr(fr);
    return fromUtf8(why);
}

App::OnlineLayout App::onlineLayout() const {
    OnlineLayout O;
    const SizeF sz = clientDip();
    const float w = std::min(500.f, sz.width - 32), h = std::min(560.f, sz.height - 24);
    const float x = std::floor((sz.width - w) / 2), y = std::floor((sz.height - h) / 2);
    O.box = rect(x, y, x + w, y + h);
    O.footer = rect(x, O.box.bottom - 70, x + w, O.box.bottom);
    const float l = x + 24, r = x + w - 24;
    auto btn = [&](float bx0, float by0, float bx1, float by1, int kind, int index = 0) { O.buttons.push_back({ rect(bx0, by0, bx1, by1), kind, index }); };
    // Pied : « Fermer » hors connexion ; une fois inscrit au salon, « Se déconnecter » et
    // « Jouer en solo » (on reste inscrit et un défi reçu s'annoncera pendant la partie solo).
    if (online_.phase == OnlinePhase::Lobby || online_.phase == OnlinePhase::Waiting) {
        const float wq = std::max(120.f, cv_.measure(tr(L"Se déconnecter"), fBody_, 400, false).width + 28.f);
        const float ws = std::max(120.f, cv_.measure(tr(L"Jouer en solo en attendant"), fBodySemi_, 400, false).width + 28.f);
        btn(r - wq, O.footer.top + 18, r, O.footer.top + 52, 0);
        btn(r - wq - 8 - ws, O.footer.top + 18, r - wq - 8, O.footer.top + 52, 7);
    } else {
        btn(r - 120, O.footer.top + 18, r, O.footer.top + 52, 0);
    }
    float cy = y + 66;
    // Colonne des libellés : « Pseudo » / « Spitzname », « Serveur » / « Servidor »… selon la langue
    const float labelW = std::max({ 60.f, cv_.measure(tr(L"Pseudo"), fBody_, 300, false).width,
                                    cv_.measure(tr(L"Serveur"), fBody_, 300, false).width }) + 12.f;
    O.field = rect(l + labelW, cy, r - 118, cy + 34);
    if (online_.phase != OnlinePhase::Connecting) btn(r - 108, cy, r, cy + 34, 1);
    cy += 42;
    O.server = rect(l + labelW, cy, r, cy + 34);
    if (online_.editing) { btn(O.field.left, O.field.top, O.field.right, O.field.bottom, 8); btn(O.server.left, O.server.top, O.server.right, O.server.bottom, 9); }
    cy += 46;
    O.note = rect(l, cy, r, cy + 24);
    if (online_.phase == OnlinePhase::Waiting) { O.note.right = r - 150; btn(r - 140, cy - 4, r, cy + 28, 5); }
    if (online_.phase == OnlinePhase::Off && !online_.editing) {
        O.note.right = r - 130;
        O.note.bottom = cy + 84;   // message d'erreur détaillé, sur plusieurs lignes
        btn(r - 120, cy - 4, r, cy + 28, 6);
        cy += 60;
    }
    cy += 36;
    const bool incoming = online_.snap.idDefiRecu && online_.snap.idDefiRecu != online_.declinedId;
    if (incoming && online_.phase == OnlinePhase::Lobby) {
        O.banner = rect(l, cy, r, cy + 52);
        btn(r - 214, cy + 10, r - 112, cy + 42, 3);
        btn(r - 104, cy + 10, r - 10, cy + 42, 4);
        cy += 64;
    }
    O.listHead = rect(l, cy, r, cy + 24);
    O.listTop = cy + 30;
    O.rows = std::max(0, int((O.footer.top - 12 - O.listTop) / O.rowH));
    const int n = std::min<int>(O.rows, int(online_.snap.joueurs.size()));
    for (int i = 0; i < n && online_.phase == OnlinePhase::Lobby; ++i) {
        const float ry = O.listTop + i * O.rowH;
        btn(r - 96, ry + 4, r - 8, ry + O.rowH - 6, 2, i);
    }
    return O;
}

void App::drawOnline() {
    const Tokens& T = tk();
    const OnlineLayout O = onlineLayout();
    const SizeF sz = clientDip();
    fill(rect(0, 0, sz.width, sz.height), T.overlay);
    shadow(O.box, 8, 24, 0.45f);
    fillRR(O.box, 8, T.card);
    cv_.pushClip(O.footer);
    fillRR(O.box, 8, T.footer);
    cv_.popClip();
    line(O.box.left, O.footer.top + 0.5f, O.box.right, O.footer.top + 0.5f, T.stroke);
    strokeRR(O.box, 8, T.stroke);
    const float l = O.box.left + 24, r = O.box.right - 24;
    text(tr(L"Jouer en ligne"), rect(l, O.box.top + 20, r, O.box.top + 50), fDlgTitle_, T.text);

    // Pseudo et serveur : affichés, ou en cours de saisie (écran de connexion)
    text(tr(L"Pseudo"), rect(l, O.field.top, O.field.left - 6, O.field.bottom), fBody_, T.text2);
    text(tr(L"Serveur"), rect(l, O.server.top, O.server.left - 6, O.server.bottom), fBody_, T.text2);
    if (online_.editing) {
        auto field = [&](const RectF& f, const std::wstring& v, const std::wstring& placeholder, bool active) {
            fillRR(f, 4, T.control);
            strokeRR(f, 4, active ? T.accent : T.btnStroke);
            const RectF in = rect(f.left + 10, f.top, f.right - 10, f.bottom);
            cv_.pushClip(in);
            std::wstring shown = v + (active ? L"|" : L"");
            if (v.size() > 46) shown = L"…" + shown.substr(shown.size() - 46);   // longue adresse : on montre la fin
            text(v.empty() && !active ? placeholder : shown, in, fBody_, v.empty() && !active ? T.text3 : T.text);
            cv_.popClip();
        };
        field(O.field, online_.edit, tr(L"Choisissez un pseudo…"), online_.focus == 0);
        field(O.server, online_.editServer, fromUtf8(urlServerDefault()), online_.focus == 1);
    } else {
        const std::wstring who = online_.snap.pseudo.empty() ? settings_.onlinePseudo : fromUtf8(online_.snap.pseudo);
        text(who, O.field, fBodySemi_, T.text);
        text(onlineServer(), O.server, fSmall_, T.text2);
    }
    // Ligne d'état
    std::wstring note = online_.note;
    if (note.empty()) {
        if (online_.phase == OnlinePhase::Waiting) note = tr(L"Défi envoyé à ") + fromUtf8(online_.challengeTo) + tr(L", en attente…");
        else if (online_.phase == OnlinePhase::Lobby && !online_.challengeTo.empty()) note = tr(L"Envoi du défi à ") + fromUtf8(online_.challengeTo) + L"…";
        else if (online_.phase == OnlinePhase::Lobby) note = tr(L"Connecté. Défiez un joueur ou attendez un défi.");
        else if (online_.editing) note = tr(L"Pseudo visible des autres joueurs (20 caractères). Serveur vide : adresse par défaut. Tab : changer de champ.");
    }
    text(note, O.note, fMenu_, online_.phase == OnlinePhase::Off && !online_.note.empty() ? hex(0xf87171) : T.text2,
         TextAlign::Leading, ParaAlign::Near, false, true);
    // Défi reçu
    const bool incoming = online_.snap.idDefiRecu && online_.snap.idDefiRecu != online_.declinedId;
    if (incoming && online_.phase == OnlinePhase::Lobby) {
        fillRR(O.banner, 6, T.subtleHover);
        strokeRR(O.banner, 6, T.accent);
        text(fromUtf8(online_.snap.defiDe) + tr(L" vous défie !"), rect(O.banner.left + 14, O.banner.top, O.banner.right - 220, O.banner.bottom),
             fBodySemi_, T.text);
    }
    // Joueurs en ligne
    if (online_.phase == OnlinePhase::Lobby || online_.phase == OnlinePhase::Waiting) {
        text(tr(L"Joueurs en ligne"), O.listHead, fBodySemi_, T.text);
        if (online_.snap.joueurs.empty())
            text(tr(L"Aucun autre joueur pour l'instant. Les versions web et Android jouent aussi sur ce serveur."),
                 rect(l, O.listTop + 4, r, O.listTop + 44), fSmall_, T.text3, TextAlign::Leading, ParaAlign::Near, false, true);
        const int n = std::min<int>(O.rows, int(online_.snap.joueurs.size()));
        for (int i = 0; i < n; ++i) {
            const float ry = O.listTop + i * O.rowH;
            if (i) line(l, ry + 0.5f, r, ry + 0.5f, T.stroke);
            text(fromUtf8(online_.snap.joueurs[size_t(i)].pseudo), rect(l + 4, ry, r - 110, ry + O.rowH), fBody_, T.text);
        }
    }
    // Inscrit au salon : le pied est occupé par les deux boutons
    if (online_.phase != OnlinePhase::Lobby && online_.phase != OnlinePhase::Waiting)
        text(tr(L"Serveur de la version web · règles de la FIDE"), rect(l, O.footer.top, r - 130, O.footer.bottom), fSmall_, T.text3);

    // Boutons
    for (size_t i = 0; i < O.buttons.size(); ++i) {
        const OnlineButton& b = O.buttons[i];
        if (b.kind == 8 || b.kind == 9) continue;   // zones cliquables des champs de saisie
        const bool primary = b.kind == 2 || b.kind == 3 || b.kind == 6 || b.kind == 7 || (b.kind == 1 && online_.editing);
        const bool hov = hover_ == H_ONL + int(i);
        if (primary) fillRR(b.r, 4, hov ? brighten(T.accent, 1.08f) : T.accent);
        else { fillRR(b.r, 4, hov ? T.controlHover : T.control); strokeRR(b.r, 4, T.btnStroke); }
        const bool inscrit = online_.phase == OnlinePhase::Lobby || online_.phase == OnlinePhase::Waiting;
        const wchar_t* label = b.kind == 7 ? tr(L"Jouer en solo en attendant") : b.kind == 0 ? (inscrit ? tr(L"Se déconnecter") : tr(L"Fermer")) : b.kind == 1 ? (online_.editing ? tr(L"Connexion") : tr(L"Modifier"))
                             : b.kind == 2 ? tr(L"Défier") : b.kind == 3 ? tr(L"Accepter") : b.kind == 4 ? tr(L"Refuser")
                             : b.kind == 5 ? tr(L"Annuler le défi") : tr(L"Réessayer");
        text(label, b.r, primary ? fBodySemi_ : fBody_, primary ? T.onAccent : T.text, TextAlign::Center);
    }
}

void App::onlineClick(int h) {
    if (h == H_DLG_OUTSIDE || h == H_DLG_INSIDE || h < H_ONL) return;
    const OnlineLayout O = onlineLayout();
    const size_t i = size_t(h - H_ONL);
    if (i >= O.buttons.size()) return;
    const OnlineButton b = O.buttons[i];
    switch (b.kind) {
    case 0:    // Fermer : quitte le salon et revient au jeu contre l'ordinateur
        onlineClose();
        if (game_.historique().empty() || isOver()) newGame();
        break;
    case 7:    // Jouer en solo en restant inscrit au salon
        onlineBackground();
        break;
    case 1:
        if (online_.editing) onlineValidatePseudo();
        else onlineStartEdit();
        break;
    case 8: online_.focus = 0; break;
    case 9: online_.focus = 1; break;
    case 2:
        if (online_.phase == OnlinePhase::Lobby && size_t(b.index) < online_.snap.joueurs.size() && net_) {
            const auto& pl = online_.snap.joueurs[size_t(b.index)];
            online_.challengeTo = pl.pseudo;
            online_.note.clear();
            net_->defier(pl.token);
        }
        break;
    case 3:
    case 4:
        if (online_.snap.idDefiRecu && net_) net_->repondreAuDefi(online_.snap.idDefiRecu, b.kind == 3);
        if (b.kind == 4) online_.declinedId = online_.snap.idDefiRecu;
        break;
    case 5:
        if (net_) net_->annulerDefi();
        online_.challengeTo.clear();
        online_.phase = OnlinePhase::Lobby;
        online_.note.clear();
        break;
    case 6:
        onlineConnect();
        break;
    }
}

} // namespace

// ===========================================================================
// Façade publique (AppCore.h)
namespace ui {

struct AppCore::Impl {
    App app;
    Impl(Host& h, Canvas& c) : app(h, c) {}
};

AppCore::AppCore(Host& host, Canvas& canvas) : d_(std::make_unique<Impl>(host, canvas)) {}
AppCore::~AppCore() = default;
void AppCore::start() { d_->app.start(); }
void AppCore::shutdown() { d_->app.shutdown(); }
void AppCore::render() { d_->app.render(); }
void AppCore::mouseMove(float x, float y) { d_->app.mouseMove(x, y); }
void AppCore::mouseLeave() { d_->app.mouseLeave(); }
void AppCore::mouseDown(float x, float y) { d_->app.mouseDown(x, y); }
void AppCore::wheel(float notches) { d_->app.wheel(notches); }
void AppCore::key(int k, bool ctrl, bool shift) { d_->app.key(k, ctrl, shift); }
void AppCore::character(wchar_t c) { d_->app.character(c); }
void AppCore::timer(int id) { d_->app.timer(id); }
void AppCore::altMenu(int index) { d_->app.altMenu(index); }
bool AppCore::altKey(wchar_t letter) { return d_->app.altKey(letter); }
CaptionHit AppCore::captionHit(float x, float y) const { return d_->app.captionHit(x, y); }
bool AppCore::miniMode() const { return d_->app.miniMode(); }
void AppCore::toggleMini() { d_->app.toggleMini(); }
void AppCore::setCaptionHover(CaptionHit h) { d_->app.setCaptionHover(h); }
void AppCore::setCaptionPressed(CaptionHit h) { d_->app.setCaptionPressed(h); }
bool AppCore::handCursor() const { return d_->app.handCursor(); }
void AppCore::systemThemeChanged() { d_->app.systemThemeChanged(); }

// Conversions UTF-8 <-> std::wstring (UTF-16 si wchar_t fait 16 bits, UTF-32 sinon)
std::wstring fromUtf8(const std::string& s) {
    std::wstring w;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp;
        int n;
        if (c < 0x80) { cp = c; n = 1; }
        else if ((c >> 5) == 6) { cp = c & 0x1f; n = 2; }
        else if ((c >> 4) == 14) { cp = c & 0x0f; n = 3; }
        else if ((c >> 3) == 30) { cp = c & 0x07; n = 4; }
        else { ++i; w += L'\xFFFD'; continue; }
        if (i + n > s.size()) { w += L'\xFFFD'; break; }
        for (int k = 1; k < n; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3f);
        i += size_t(n);
        if constexpr (sizeof(wchar_t) == 2) {
            if (cp >= 0x10000) { cp -= 0x10000; w += wchar_t(0xD800 + (cp >> 10)); w += wchar_t(0xDC00 + (cp & 0x3ff)); continue; }
        }
        w += wchar_t(cp);
    }
    return w;
}

std::string toUtf8(const std::wstring& w) {
    std::string s;
    for (size_t i = 0; i < w.size(); ++i) {
        uint32_t cp = uint32_t(w[i]);
        if (sizeof(wchar_t) == 2 && cp >= 0xD800 && cp < 0xDC00 && i + 1 < w.size()) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (uint32_t(w[i + 1]) - 0xDC00);
            ++i;
        }
        if (cp < 0x80) s += char(cp);
        else if (cp < 0x800) { s += char(0xC0 | (cp >> 6)); s += char(0x80 | (cp & 63)); }
        else if (cp < 0x10000) { s += char(0xE0 | (cp >> 12)); s += char(0x80 | ((cp >> 6) & 63)); s += char(0x80 | (cp & 63)); }
        else { s += char(0xF0 | (cp >> 18)); s += char(0x80 | ((cp >> 12) & 63)); s += char(0x80 | ((cp >> 6) & 63)); s += char(0x80 | (cp & 63)); }
    }
    return s;
}

}  // namespace ui
