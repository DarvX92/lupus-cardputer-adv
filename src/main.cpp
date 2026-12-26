#include <M5Cardputer.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <esp_system.h>
#include <vector>
#include <algorithm>
#include <strings.h>
#include <cstdio>
#include <cstring>

// ===================== COSTANTI =====================
static constexpr char AP_SSID[] = "Lupus-CardputerADV";
static constexpr uint8_t LED_PIN = 21;
static constexpr int MAX_AP_CONNS = 15;
static constexpr size_t MAX_PLAYERS = 20;
static constexpr size_t MAX_CUSTOM = 8;
static constexpr size_t NAME_LEN = 16;
static constexpr size_t TOKEN_LEN = 9;
static constexpr uint32_t SAVE_MAGIC = 0x4C555031UL;
static constexpr uint16_t SAVE_VERSION = 6;
static constexpr unsigned long STATUS_CHECK_MS = 500UL;
static constexpr unsigned long BATT_CHECK_MS = 15000UL;
static constexpr int ICON_GRID_COLS = 6;

// Colori RGB565
static constexpr uint16_t COL_HDR_SETUP = 0x096B;
static constexpr uint16_t COL_HDR_LOBBY = 0x03E8;
static constexpr uint16_t COL_HDR_LIST  = 0x10B2;
static constexpr uint16_t COL_HDR_ALERT = 0x8800;
static constexpr uint16_t COL_HDR_WIN   = 0x580C;
static constexpr uint16_t COL_SELECT    = 0x1B8F;
static constexpr uint16_t COL_INFO_BAR  = 0x10A2;
static constexpr uint16_t COL_GOLD      = 0xFEA0;
static constexpr uint16_t COL_PINK      = 0xF8B2;
static constexpr uint16_t COL_SKY       = 0x867F;
static constexpr uint16_t COL_CORK      = 0xCA00;
static constexpr uint16_t COL_BG_WOLF   = 0x2800;
static constexpr uint16_t COL_BG_VIL    = 0x0182;
static constexpr uint16_t COL_BG_NEU    = 0x2140;

// ===================== ENUM E STRUCT =====================
enum RoleId : uint8_t {
  ROLE_VILLICO = 0,
  ROLE_LUPO = 1,
  ROLE_VEGGENTE = 2,
  ROLE_GUARDIA = 3,
  ROLE_CACCIATORE = 4,
  ROLE_STREGA = 5,
  ROLE_BAMBINA = 6,
  ROLE_CUPIDO = 7,
  ROLE_GUFO = 8,
  ROLE_CUSTOM_BASE = 10
};

enum Faction : uint8_t {
  F_VILLAGE = 0,
  F_WOLF = 1,
  F_NEUTRAL = 2
};

enum WakeMode : uint8_t {
  W_PASSIVE = 0,
  W_NIGHT1 = 1,
  W_EVERY = 2
};

enum AppState : uint8_t {
  ST_SETUP = 0,
  ST_ADD_ROLE,
  ST_LOBBY,
  ST_ADD_PLAYER,
  ST_GAME,
  ST_CONFIRM_KILL,
  ST_WIN_PICK,
  ST_QR,
  ST_GAMEOVER,
  ST_ICON_PICK,
  ST_ROLE_PICK,
  ST_ROLE_SHOW
};

enum Winner : uint8_t {
  WIN_NONE = 0,
  WIN_VILLAGE = 1,
  WIN_WOLVES = 2,
  WIN_LOVERS = 3,
  WIN_OTHER = 4
};

enum OptItem : int {
  OI_BRIGHT = 0,
  OI_VOLUME,
  OI_TIMEOUT,
  OI_ROT,
  OI_LED,
  OI_WIFI,
  OI_DESC,
  OI_QR,
  OI_SHOW_ROLE,
  OI_TO_LOBBY,
  OI_TO_SETUP,
  OI_CLOSE,
  OI_COUNT
};

struct TimeoutOption {
  const char* label;
  uint32_t ms;
};

static const TimeoutOption SCREEN_TIMEOUTS[] = {
    {"MAI", 0},
    {"15s", 15000UL},
    {"30s", 30000UL},
    {"60s", 60000UL},
    {"2m",  120000UL},
    {"5m",  300000UL},
};
static constexpr size_t NUM_TIMEOUTS = sizeof(SCREEN_TIMEOUTS) / sizeof(SCREEN_TIMEOUTS[0]);

struct CustomIconDef {
  const char* label;
  const char* key;
};

static const CustomIconDef CUSTOM_ICONS[] = {
    {"Stella",    "c_star"},
    {"Cuore",     "c_heart"},
    {"Teschio",   "c_skull"},
    {"Luna",      "c_moon"},
    {"Corona",    "c_crown"},
    {"Spada",     "c_sword"},
    {"Fulmine",   "c_bolt"},
    {"Fiamma",    "c_flame"},
    {"Occhio",    "c_eye"},
    {"Pozione",   "c_potion"},
    {"Chiave",    "c_key"},
    {"Maschera",  "c_mask"},
    {"Scudo",     "c_shield"},
    {"Zampa",     "c_paw"},
    {"Croce",     "c_cross"},
    {"Bomba",     "c_bomb"},
    {"Clessidra", "c_hourglass"},
    {"Libro",     "c_book"},
};
static constexpr uint8_t NUM_CUSTOM_ICONS = sizeof(CUSTOM_ICONS) / sizeof(CUSTOM_ICONS[0]);

struct CustomRole {
  char name[NAME_LEN];
  uint8_t count;
  uint8_t wake;
  uint8_t faction;
  uint8_t iconIdx;
};

struct Player {
  char name[NAME_LEN];
  char token[TOKEN_LEN];
  uint8_t roleId;
  uint8_t alive;
  uint8_t lover;
};

struct SaveState {
  uint32_t magic;
  uint16_t version;
  uint16_t reserved;
  uint32_t gameId;

  uint8_t phase;
  uint8_t assigned;
  uint8_t winner;
  uint8_t wifiEnabled;

  uint8_t lupiCount;
  uint8_t veggenteCount;
  uint8_t guardiaCount;
  uint8_t cacciatoreCount;
  uint8_t stregaCount;
  uint8_t bambinaCount;
  uint8_t cupidoCount;
  uint8_t gufoCount;
  uint8_t stregaCuraUsed;
  uint8_t stregaVelenoUsed;
  uint8_t customCount;
  uint8_t playerCount;

  int8_t lastKillIdx;
  int8_t guardIdx;
  int8_t stregaHealIdx;
  int8_t stregaPoisonIdx;

  // Opzioni persistenti
  int8_t brightPct;
  int8_t volPct;
  uint8_t timeoutIdx;
  uint8_t displayRot;
  uint8_t ledEnabled;
  uint8_t showDesc;
  uint8_t hasSavedRot;

  CustomRole customRoles[MAX_CUSTOM];
  Player players[MAX_PLAYERS];
};

// ===================== GLOBALI =====================
DNSServer dnsServer;
WebServer server(80);
Preferences prefs;
SaveState save;

M5Canvas canvas(&M5Cardputer.Display);
bool useCanvas = false;

static LovyanGFX& gfx() {
  return useCanvas ? static_cast<LovyanGFX&>(canvas) : static_cast<LovyanGFX&>(M5Cardputer.Display);
}

bool apRunning = false;
bool optOpen = false;
int optIdx = 0;
int optScroll = 0;
int optConfirmAction = -1;
AppState prevPhaseBeforeQR = ST_LOBBY;
AppState prevPhaseBeforeRole = ST_GAME;

// Cursori UI
int setupIdx = 0;
int setupScroll = 0;
int lobbyIdx = 0;
int lobbyScroll = 0;
int gameSelIdx = 0;
int gameScroll = 0;
int killTargetIdx = -1;
int winPickIdx = 0;
int gameOverScroll = 0;
bool gameOverShowRoles = false;
uint8_t qrMode = 0;

// Inserimento nuovo ruolo custom
String editName = "";
uint8_t addRoleField = 0; // 0:nome 1:quando 2:fazione 3:qt 4:icona 5:salva
uint8_t addRoleWake = W_EVERY;
uint8_t addRoleFaction = F_VILLAGE;
uint8_t addRoleCount = 1;
uint8_t addRoleIcon = 0;
uint8_t iconPickBackup = 0;

// Selettore e schermata ruolo intero
std::vector<uint8_t> presentRoles;
int rolePickIdx = 0;
int rolePickScroll = 0;
uint8_t roleShowId = ROLE_VILLICO;

// Ordine lista unica (indici in save.players ordinati per priorita' ruolo)
std::vector<int> gameOrder;

// Schermo / batteria / Wi-Fi
bool screenOff = false;
unsigned long lastActivityMs = 0;
unsigned long lastRefreshMs = 0;
unsigned long lastBattMs = 0;
int lastBatt = -2;
int lastStations = -1;
uint8_t lastLobbyPlayers = 255;
uint8_t lastQrPlayers = 255;
bool lastFlashActive = false;
String flashMsg = "";
unsigned long flashMsgUntilMs = 0;

// Stato tasti per edge-detection
bool pOpt = false, pEsc = false, pUp = false, pDown = false;
bool pLeft = false, pRight = false, pEnter = false, pTab = false;
bool pDel = false, pPlus = false, pP = false, pQ = false, pL = false;
bool pD = false, pC = false, pK = false, pV = false, pR = false;
bool wakeKeyHeld = false;

// ===================== HTML CAPTIVE PORTAL =====================
static const char INDEX_HTML[] PROGMEM = R"rawliteral(<!DOCTYPE html>
<html lang="it">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<title>Lupus in Fabula</title>
<style>
:root{--font-serif:"Palatino Linotype","Book Antiqua",Palatino,"Baskerville",Georgia,"Noto Serif",serif}
*{box-sizing:border-box;margin:0;padding:0}
body{font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif;background:#0b1120;color:#f1f5f9;min-height:100vh;display:flex;align-items:center;justify-content:center;padding:16px}
.card{width:100%;max-width:390px;background:#162033;border:1px solid #2b3a55;border-radius:18px;padding:24px 20px;text-align:center;box-shadow:0 12px 32px rgba(0,0,0,.45)}
h1{font-family:var(--font-serif);font-size:1.75rem;font-weight:700;font-variant:small-caps;letter-spacing:1.2px;margin-bottom:6px;color:#f8fafc}
.sub{font-size:.9rem;color:#94a3b8;margin-bottom:18px}
input{font-family:inherit;width:100%;padding:13px 14px;font-size:1.05rem;border-radius:12px;border:1px solid #3b4d6e;background:#0f172a;color:#fff;margin-bottom:14px;text-align:center}
input:focus{outline:none;border-color:#38bdf8}
button{font-family:inherit;width:100%;padding:13px;font-size:1rem;font-weight:700;border:none;border-radius:12px;background:#2563eb;color:#fff;cursor:pointer;margin-top:6px}
button.sec{background:#334155;color:#e2e8f0;font-weight:600;margin-top:10px}
.icon{width:104px;height:104px;margin:8px auto 14px;display:flex;align-items:center;justify-content:center;border-radius:50%;background:#0f172a;border:2px solid #334155}
.role-name{font-family:var(--font-serif);font-size:1.95rem;font-weight:700;font-variant:small-caps;letter-spacing:1.2px;margin:6px 0}
.badge{display:inline-block;font-family:var(--font-serif);padding:4px 12px;border-radius:999px;font-size:.8rem;font-weight:700;letter-spacing:1px;margin-bottom:12px}
.b-vil{background:#14532d;color:#86efac}
.b-lup{background:#7f1d1d;color:#fca5a5}
.b-neu{background:#713f12;color:#fde047}
.desc{font-size:.94rem;color:#cbd5e1;line-height:1.4;margin-bottom:12px}
.tip{font-size:.82rem;color:#bae6fd;background:#0c4a6e;border:1px solid #0284c7;border-radius:10px;padding:10px 12px;margin-top:12px;line-height:1.35}
.note{font-size:.78rem;color:#94a3b8;margin-top:10px;line-height:1.35}
.err{color:#fca5a5;font-size:.9rem;margin-top:10px;min-height:18px}
.hide{display:none}
.spinner{width:34px;height:34px;border:3px solid #334155;border-top-color:#38bdf8;border-radius:50%;margin:14px auto;animation:spin 1s linear infinite}
@keyframes spin{to{transform:rotate(360deg)}}
.cover{padding:28px 10px;color:#94a3b8;font-size:1.05rem;border:1px dashed #334155;border-radius:12px;margin:10px 0}
.win-banner{padding:16px 12px;border-radius:14px;background:#0f172a;border:2px solid #a855f7;margin:12px 0}
</style>
</head>
<body>
<div class="card">
  <div id="v-join">
    <h1>Lupus in Fabula</h1>
    <p class="sub">Scrivi il tuo nome per entrare nella partita</p>
    <input id="inp-name" type="text" maxlength="15" placeholder="Es. Marco" autocomplete="off">
    <button id="btn-join">Entra in partita</button>
    <div id="err-join" class="err"></div>
  </div>

  <div id="v-wait" class="hide">
    <h1>Sei dentro!</h1>
    <p class="sub" id="wait-player"></p>
    <div class="spinner"></div>
    <p class="desc">In attesa che il Master avvii la partita...</p>
    <p class="note" id="wait-count"></p>
    <button class="sec" id="btn-leave">Esci / Cambia nome</button>
  </div>

  <div id="v-role" class="hide">
    <p class="sub" id="role-player"></p>
    <div id="role-body">
      <div class="icon" id="role-icon"></div>
      <div class="role-name" id="role-title"></div>
      <div class="badge" id="role-badge"></div>
      <p class="desc" id="role-desc"></p>
    </div>
    <div id="role-cover" class="cover hide">Carta nascosta<br><small>Tocca "Mostra carta" per rivederla</small></div>
    <button class="sec" id="btn-toggle">Nascondi carta</button>
    <button class="sec" id="btn-check-win">Controlla esito</button>
    <div class="tip">Carta salvata su questo telefono!<br>Resta connesso al Wi-Fi per ricevere la notifica di vittoria in automatico (oppure premi "Controlla esito" quando ti ricolleghi).</div>
    <p class="note" id="offline-note"></p>
  </div>

  <div id="v-over" class="hide">
    <h1>Partita conclusa</h1>
    <div class="win-banner">
      <div class="role-name" id="over-winner"></div>
    </div>
    <p class="desc" id="over-role"></p>
    <button class="sec" id="btn-over-refresh">Controlla nuova partita</button>
  </div>
</div>

<script>
var ICONS = {
  lupo: '<svg viewBox="0 0 64 64" width="66" height="66"><polygon points="10,8 26,22 14,32" fill="#ef4444"/><polygon points="54,8 38,22 50,32" fill="#ef4444"/><polygon points="12,30 22,18 42,18 52,30 46,50 32,58 18,50" fill="#dc2626"/><circle cx="24" cy="34" r="4" fill="#fde047"/><circle cx="40" cy="34" r="4" fill="#fde047"/><polygon points="27,46 37,46 32,53" fill="#0b1120"/></svg>',
  veggente: '<svg viewBox="0 0 64 64" width="66" height="66"><circle cx="32" cy="28" r="19" fill="#06b6d4"/><circle cx="25" cy="21" r="6" fill="#cffafe" opacity=".75"/><rect x="16" y="49" width="32" height="7" rx="3" fill="#475569"/></svg>',
  guardia: '<svg viewBox="0 0 64 64" width="66" height="66"><path d="M32 6 L54 14 V31 C54 45 43 54 32 59 C21 54 10 45 10 31 V14 Z" fill="#2563eb" stroke="#bfdbfe" stroke-width="3"/><path d="M32 18 V44 M20 31 H44" stroke="#e0f2fe" stroke-width="4" stroke-linecap="round"/></svg>',
  cacciatore: '<svg viewBox="0 0 64 64" width="66" height="66"><circle cx="32" cy="32" r="20" fill="none" stroke="#f97316" stroke-width="5"/><line x1="32" y1="6" x2="32" y2="58" stroke="#f97316" stroke-width="4"/><line x1="6" y1="32" x2="58" y2="32" stroke="#f97316" stroke-width="4"/><circle cx="32" cy="32" r="5" fill="#fed7aa"/></svg>',
  strega: '<svg viewBox="0 0 64 64" width="66" height="66"><rect x="24" y="6" width="16" height="8" rx="2" fill="#d97706"/><rect x="26" y="14" width="12" height="10" fill="#cbd5e1"/><circle cx="32" cy="40" r="18" fill="#a855f7" stroke="#f3e8ff" stroke-width="2"/><path d="M16 42 A16 16 0 0 0 48 42 Z" fill="#ec4899" opacity=".8"/><circle cx="25" cy="34" r="4" fill="#f3e8ff" opacity=".7"/></svg>',
  bambina: '<svg viewBox="0 0 64 64" width="66" height="66"><polygon points="8,16 32,32 8,48" fill="#f472b6"/><polygon points="56,16 32,32 56,48" fill="#f472b6"/><circle cx="32" cy="32" r="9" fill="#fbcfe8" stroke="#db2777" stroke-width="3"/></svg>',
  cupido: '<svg viewBox="0 0 64 64" width="66" height="66"><path d="M32 55 C18 43 8 34 8 22 C8 13 15 7 23 7 C28 7 31 10 32 13 C33 10 36 7 41 7 C49 7 56 13 56 22 C56 34 46 43 32 55 Z" fill="#f43f5e" stroke="#fecdd3" stroke-width="2"/><line x1="12" y1="50" x2="54" y2="12" stroke="#fde047" stroke-width="4" stroke-linecap="round"/><polygon points="56,10 44,12 52,20" fill="#fde047"/></svg>',
  gufo: '<svg viewBox="0 0 64 64" width="66" height="66"><polygon points="14,22 18,6 28,18" fill="#b45309"/><polygon points="50,22 46,6 36,18" fill="#b45309"/><ellipse cx="32" cy="36" rx="20" ry="22" fill="#d97706" stroke="#fde68a" stroke-width="2"/><ellipse cx="32" cy="45" rx="11" ry="10" fill="#fef3c7" opacity=".8"/><circle cx="23" cy="29" r="7" fill="#fef08a"/><circle cx="41" cy="29" r="7" fill="#fef08a"/><circle cx="23" cy="29" r="3.5" fill="#0f172a"/><circle cx="41" cy="29" r="3.5" fill="#0f172a"/><polygon points="28,35 36,35 32,42" fill="#f97316"/></svg>',
  villico: '<svg viewBox="0 0 64 64" width="66" height="66"><polygon points="8,32 32,10 56,32" fill="#22c55e"/><rect x="15" y="31" width="34" height="25" rx="2" fill="#16a34a"/><rect x="27" y="41" width="10" height="15" fill="#052e16"/></svg>',
  c_star: '<svg viewBox="0 0 64 64" width="66" height="66"><polygon points="32,6 39,24 58,25 43,38 48,57 32,46 16,57 21,38 6,25 25,24" fill="#eab308" stroke="#fef08a" stroke-width="2"/></svg>',
  c_heart: '<svg viewBox="0 0 64 64" width="66" height="66"><path d="M32 56 C18 44 8 34 8 22 C8 13 15 7 23 7 C28 7 31 10 32 13 C33 10 36 7 41 7 C49 7 56 13 56 22 C56 34 46 44 32 56 Z" fill="#f43f5e" stroke="#fecdd3" stroke-width="2"/></svg>',
  c_skull: '<svg viewBox="0 0 64 64" width="66" height="66"><circle cx="32" cy="26" r="18" fill="#f1f5f9"/><rect x="20" y="38" width="24" height="16" rx="4" fill="#f1f5f9"/><circle cx="24" cy="26" r="5" fill="#0f172a"/><circle cx="40" cy="26" r="5" fill="#0f172a"/><line x1="27" y1="45" x2="27" y2="54" stroke="#0f172a" stroke-width="3"/><line x1="37" y1="45" x2="37" y2="54" stroke="#0f172a" stroke-width="3"/></svg>',
  c_moon: '<svg viewBox="0 0 64 64" width="66" height="66"><path d="M40 10 A22 22 0 1 0 54 44 A18 18 0 1 1 40 10 Z" fill="#7dd3fc" stroke="#e0f2fe" stroke-width="2"/></svg>',
  c_crown: '<svg viewBox="0 0 64 64" width="66" height="66"><polygon points="8,48 12,18 24,32 32,12 40,32 52,18 56,48" fill="#facc15" stroke="#fef08a" stroke-width="2"/><rect x="8" y="48" width="48" height="8" rx="2" fill="#eab308"/></svg>',
  c_sword: '<svg viewBox="0 0 64 64" width="66" height="66"><polygon points="50,8 56,14 26,44 20,38" fill="#e2e8f0"/><line x1="14" y1="32" x2="32" y2="50" stroke="#f59e0b" stroke-width="6" stroke-linecap="round"/><line x1="22" y1="42" x2="10" y2="54" stroke="#b45309" stroke-width="6" stroke-linecap="round"/></svg>',
  c_bolt: '<svg viewBox="0 0 64 64" width="66" height="66"><polygon points="36,4 12,36 30,36 26,60 52,26 34,26" fill="#facc15" stroke="#fef9c3" stroke-width="2"/></svg>',
  c_flame: '<svg viewBox="0 0 64 64" width="66" height="66"><path d="M32 6 C46 22 52 30 52 40 C52 51 43 58 32 58 C21 58 12 51 12 40 C12 29 22 21 32 6 Z" fill="#f97316"/><path d="M32 24 C40 33 42 38 42 44 C42 50 37 54 32 54 C27 54 22 50 22 44 C22 37 27 32 32 24 Z" fill="#fde047"/></svg>',
  c_eye: '<svg viewBox="0 0 64 64" width="66" height="66"><path d="M6 32 Q32 8 58 32 Q32 56 6 32 Z" fill="#f8fafc" stroke="#cbd5e1" stroke-width="2"/><circle cx="32" cy="32" r="11" fill="#06b6d4"/><circle cx="32" cy="32" r="5" fill="#0f172a"/><circle cx="28" cy="28" r="2.5" fill="#fff"/></svg>',
  c_potion: '<svg viewBox="0 0 64 64" width="66" height="66"><rect x="24" y="6" width="16" height="8" rx="2" fill="#b45309"/><rect x="26" y="14" width="12" height="12" fill="#cbd5e1"/><polygon points="10,54 54,54 38,24 26,24" fill="#22c55e" stroke="#bbf7d0" stroke-width="2"/><circle cx="26" cy="44" r="3" fill="#dcfce7"/></svg>',
  c_key: '<svg viewBox="0 0 64 64" width="66" height="66"><circle cx="20" cy="32" r="12" fill="none" stroke="#facc15" stroke-width="6"/><line x1="32" y1="32" x2="58" y2="32" stroke="#facc15" stroke-width="6" stroke-linecap="round"/><line x1="46" y1="32" x2="46" y2="43" stroke="#facc15" stroke-width="5"/><line x1="55" y1="32" x2="55" y2="46" stroke="#facc15" stroke-width="5"/></svg>',
  c_mask: '<svg viewBox="0 0 64 64" width="66" height="66"><path d="M12 12 H52 V34 C52 46 42 54 32 58 C22 54 12 46 12 34 Z" fill="#c026d3" stroke="#f5d0fe" stroke-width="2"/><ellipse cx="23" cy="28" rx="5" ry="4" fill="#0b1120"/><ellipse cx="41" cy="28" rx="5" ry="4" fill="#0b1120"/><path d="M22 44 Q32 50 42 44" stroke="#fff" stroke-width="3" fill="none" stroke-linecap="round"/></svg>',
  c_shield: '<svg viewBox="0 0 64 64" width="66" height="66"><path d="M32 6 L54 14 V32 C54 46 43 55 32 59 C21 55 10 46 10 32 V14 Z" fill="#cbd5e1"/><path d="M32 12 L48 18 V32 C48 43 40 50 32 53 C24 50 16 43 16 32 V18 Z" fill="#2563eb"/></svg>',
  c_paw: '<svg viewBox="0 0 64 64" width="66" height="66"><ellipse cx="32" cy="42" rx="14" ry="12" fill="#f97316"/><circle cx="15" cy="26" r="6" fill="#f97316"/><circle cx="26" cy="16" r="6" fill="#f97316"/><circle cx="38" cy="16" r="6" fill="#f97316"/><circle cx="49" cy="26" r="6" fill="#f97316"/></svg>',
  c_cross: '<svg viewBox="0 0 64 64" width="66" height="66"><rect x="24" y="6" width="16" height="52" rx="3" fill="#eab308" stroke="#fef08a" stroke-width="2"/><rect x="10" y="20" width="44" height="16" rx="3" fill="#eab308" stroke="#fef08a" stroke-width="2"/></svg>',
  c_bomb: '<svg viewBox="0 0 64 64" width="66" height="66"><circle cx="28" cy="38" r="18" fill="#334155" stroke="#94a3b8" stroke-width="3"/><rect x="22" y="16" width="12" height="7" rx="2" fill="#cbd5e1"/><path d="M30 16 Q42 6 50 14" stroke="#b45309" stroke-width="4" fill="none"/><circle cx="52" cy="14" r="6" fill="#f97316"/><circle cx="52" cy="14" r="3" fill="#fde047"/></svg>',
  c_hourglass: '<svg viewBox="0 0 64 64" width="66" height="66"><rect x="12" y="6" width="40" height="8" rx="2" fill="#b45309"/><rect x="12" y="50" width="40" height="8" rx="2" fill="#b45309"/><polygon points="16,14 48,14 32,32" fill="#7dd3fc"/><polygon points="32,32 16,50 48,50" fill="#7dd3fc"/><polygon points="20,50 44,50 32,38" fill="#fde047"/><rect x="27" y="19" width="10" height="6" fill="#fde047"/></svg>',
  c_book: '<svg viewBox="0 0 64 64" width="66" height="66"><rect x="12" y="8" width="40" height="48" rx="4" fill="#1d4ed8"/><rect x="12" y="8" width="9" height="48" rx="2" fill="#38bdf8"/><rect x="21" y="48" width="31" height="8" fill="#f8fafc"/><rect x="26" y="20" width="18" height="4" fill="#facc15"/><rect x="26" y="30" width="14" height="4" fill="#facc15"/></svg>'
};

var pollTimer = null;
var covered = false;
var currentRoleKey = '';
var lastView = 'v-join';

function $(id){ return document.getElementById(id); }
function showView(id){
  ['v-join','v-wait','v-role','v-over'].forEach(function(v){
    $(v).classList.toggle('hide', v !== id);
  });
  lastView = id;
}
function stopPoll(){
  if(pollTimer){ clearTimeout(pollTimer); pollTimer = null; }
}
function schedulePoll(ms){
  stopPoll();
  pollTimer = setTimeout(checkStatus, ms);
}
function saveSession(token, gid){
  try {
    localStorage.setItem('lupus_token', token);
    localStorage.setItem('lupus_gid', String(gid));
  } catch(e){}
}
function saveRoleCache(d){
  try { localStorage.setItem('lupus_role_cache', JSON.stringify(d)); } catch(e){}
}
function getRoleCache(){
  try {
    var raw = localStorage.getItem('lupus_role_cache');
    return raw ? JSON.parse(raw) : null;
  } catch(e){ return null; }
}
function clearRoleCache(){
  try { localStorage.removeItem('lupus_role_cache'); } catch(e){}
}
function clearSession(){
  try {
    localStorage.removeItem('lupus_token');
    localStorage.removeItem('lupus_gid');
    localStorage.removeItem('lupus_role_cache');
  } catch(e){}
}
function getToken(){
  try { return localStorage.getItem('lupus_token') || ''; } catch(e){ return ''; }
}

function renderRole(d, offline){
  var rk = d.gid + '|' + d.name + '|' + d.role + '|' + d.icon;
  if(rk !== currentRoleKey){
    currentRoleKey = rk;
    covered = false;
    $('role-body').classList.remove('hide');
    $('role-cover').classList.add('hide');
    $('btn-toggle').textContent = 'Nascondi carta';
  }
  $('role-player').textContent = d.name;
  $('role-icon').innerHTML = ICONS[d.icon] || ICONS.c_star;
  $('role-title').textContent = d.role;
  var b = $('role-badge');
  b.className = 'badge ' + (d.faction === 1 ? 'b-lup' : (d.faction === 2 ? 'b-neu' : 'b-vil'));
  b.textContent = d.faction === 1 ? 'FAZIONE LUPI' : (d.faction === 2 ? 'NEUTRO' : 'FAZIONE VILLAGGIO');
  var descEl = $('role-desc');
  descEl.textContent = d.desc || '';
  descEl.classList.toggle('hide', !d.desc);
  $('offline-note').textContent = offline ? 'Modalita offline: stai vedendo la carta salvata.' : 'Connesso: in attesa di eventuale notifica di vittoria.';
  showView('v-role');
}

function checkStatus(){
  var tok = getToken();
  if(!tok){ stopPoll(); showView('v-join'); return; }
  fetch('/api/status?token=' + encodeURIComponent(tok), {cache:'no-store'})
    .then(function(r){ return r.json(); })
    .then(function(d){
      if(!d.ok){
        clearSession();
        currentRoleKey = '';
        stopPoll();
        showView('v-join');
        return;
      }
      var oldGid = '';
      try { oldGid = localStorage.getItem('lupus_gid') || ''; } catch(e){}
      if(oldGid && String(d.gid) !== oldGid){
        clearSession();
        currentRoleKey = '';
        stopPoll();
        showView('v-join');
        return;
      }
      saveSession(tok, d.gid);
      if(d.phase === 'LOBBY'){
        clearRoleCache();
        currentRoleKey = '';
        $('wait-player').textContent = 'Ciao, ' + d.name;
        $('wait-count').textContent = 'Giocatori collegati: ' + d.total;
        showView('v-wait');
        schedulePoll(3500);
      } else if(d.phase === 'GAME'){
        saveRoleCache(d);
        renderRole(d, false);
        schedulePoll(4500);
      } else if(d.phase === 'GAMEOVER'){
        clearRoleCache();
        var wTxt = d.winner === 1 ? 'Vince il Villaggio!' : (d.winner === 3 ? 'Vincono gli Innamorati!' : (d.winner === 4 ? 'Partita conclusa!' : 'Vincono i Lupi!'));
        $('over-winner').textContent = wTxt;
        $('over-role').textContent = 'Il tuo ruolo era: ' + d.role;
        if(lastView !== 'v-over'){
          try { if(navigator.vibrate) navigator.vibrate([200,100,200]); } catch(e){}
        }
        showView('v-over');
        schedulePoll(5000);
      }
    })
    .catch(function(){
      var cached = getRoleCache();
      if(cached){
        renderRole(cached, true);
        schedulePoll(8000);
      } else {
        schedulePoll(4500);
      }
    });
}

$('btn-join').onclick = function(){
  var name = $('inp-name').value.trim();
  $('err-join').textContent = '';
  if(!name){ $('err-join').textContent = 'Inserisci un nome.'; return; }
  var body = 'name=' + encodeURIComponent(name) + '&token=' + encodeURIComponent(getToken());
  fetch('/api/join', {
    method:'POST',
    headers:{'Content-Type':'application/x-www-form-urlencoded'},
    body: body,
    cache:'no-store'
  })
  .then(function(r){ return r.json(); })
  .then(function(d){
    if(!d.ok){
      $('err-join').textContent = d.msg || 'Errore connessione.';
      return;
    }
    saveSession(d.token, d.gid);
    clearRoleCache();
    currentRoleKey = '';
    covered = false;
    $('role-body').classList.remove('hide');
    $('role-cover').classList.add('hide');
    $('btn-toggle').textContent = 'Nascondi carta';
    checkStatus();
  })
  .catch(function(){
    $('err-join').textContent = 'Cardputer non raggiungibile. Riprova.';
  });
};

$('btn-leave').onclick = function(){
  var tok = getToken();
  stopPoll();
  fetch('/api/leave?token=' + encodeURIComponent(tok), {cache:'no-store'}).catch(function(){});
  clearSession();
  currentRoleKey = '';
  $('inp-name').value = '';
  showView('v-join');
};

$('btn-toggle').onclick = function(){
  covered = !covered;
  $('role-body').classList.toggle('hide', covered);
  $('role-cover').classList.toggle('hide', !covered);
  $('btn-toggle').textContent = covered ? 'Mostra carta' : 'Nascondi carta';
};

$('btn-check-win').onclick = checkStatus;
$('btn-over-refresh').onclick = checkStatus;
$('inp-name').addEventListener('keydown', function(e){
  if(e.key === 'Enter') $('btn-join').click();
});

checkStatus();
</script>
</body>
</html>
)rawliteral";

// ===================== HELPER HARDWARE / STATO =====================
static uint8_t pctToRaw(int pct) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  return (uint8_t)((pct * 255) / 100);
}

static void setRgbLed(uint8_t r, uint8_t g, uint8_t b) {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  rgbLedWrite(LED_PIN, r, g, b);
#else
  neopixelWrite(LED_PIN, r, g, b);
#endif
}

static void beep(uint16_t freq, uint16_t durMs) {
  if (save.volPct <= 0) return;
  M5Cardputer.Speaker.setVolume(pctToRaw(save.volPct));
  M5Cardputer.Speaker.tone(freq, durMs);
}

static bool isFlashActive() {
  return flashMsg.length() > 0 && (long)(millis() - flashMsgUntilMs) < 0;
}

static void showFlash(const char* msg, uint32_t ms = 1800) {
  flashMsg = msg;
  flashMsgUntilMs = millis() + ms;
}

static void initDefaultSave() {
  memset(&save, 0, sizeof(save));
  save.magic = SAVE_MAGIC;
  save.version = SAVE_VERSION;
  save.gameId = esp_random();
  if (save.gameId == 0) save.gameId = 1;
  save.phase = ST_SETUP;
  save.assigned = 0;
  save.winner = WIN_NONE;
  save.wifiEnabled = 1;

  save.lupiCount = 0;
  save.veggenteCount = 0;
  save.guardiaCount = 0;
  save.cacciatoreCount = 0;
  save.stregaCount = 0;
  save.bambinaCount = 0;
  save.cupidoCount = 0;
  save.gufoCount = 0;
  save.stregaCuraUsed = 0;
  save.stregaVelenoUsed = 0;
  save.customCount = 0;
  save.playerCount = 0;

  save.lastKillIdx = -1;
  save.guardIdx = -1;
  save.stregaHealIdx = -1;
  save.stregaPoisonIdx = -1;

  save.brightPct = 50;
  save.volPct = 60;
  save.timeoutIdx = 4;
  save.displayRot = 0;
  save.ledEnabled = 1;
  save.showDesc = 1;
  save.hasSavedRot = 0;
}

static void persistSave() {
  if (prefs.begin("cardlupus", false)) {
    prefs.putBytes("state", &save, sizeof(SaveState));
    prefs.end();
  }
}

static void loadSave() {
  initDefaultSave();
  if (prefs.begin("cardlupus", true)) {
    if (prefs.getBytesLength("state") == sizeof(SaveState)) {
      SaveState tmp;
      prefs.getBytes("state", &tmp, sizeof(SaveState));
      if (tmp.magic == SAVE_MAGIC && tmp.version == SAVE_VERSION &&
          tmp.playerCount <= MAX_PLAYERS && tmp.customCount <= MAX_CUSTOM) {
        save = tmp;
        if (save.timeoutIdx >= NUM_TIMEOUTS) save.timeoutIdx = 4;
        if (save.brightPct < 10 || save.brightPct > 100) save.brightPct = 50;
        if (save.volPct < 0 || save.volPct > 100) save.volPct = 60;
        if (save.displayRot > 3) save.displayRot = 0;
        if (save.showDesc > 1) save.showDesc = 1;
        if (save.lupiCount > 6) save.lupiCount = 0;
        if (save.stregaCount > 1) save.stregaCount = 0;
        if (save.bambinaCount > 1) save.bambinaCount = 0;
        if (save.cupidoCount > 1) save.cupidoCount = 0;
        if (save.gufoCount > 1) save.gufoCount = 0;
        for (uint8_t i = 0; i < save.customCount; ++i) {
          if (save.customRoles[i].iconIdx >= NUM_CUSTOM_ICONS) {
            save.customRoles[i].iconIdx = 0;
          }
        }
      }
    }
    prefs.end();
  }
}

static void updateLed() {
  if (!save.ledEnabled || screenOff) {
    setRgbLed(0, 0, 0);
    return;
  }
  uint8_t p = save.phase;
  if (p == ST_QR) p = prevPhaseBeforeQR;
  else if (p == ST_ROLE_PICK || p == ST_ROLE_SHOW) p = prevPhaseBeforeRole;

  switch (p) {
    case ST_LOBBY:        setRgbLed(0, 120, 0);   break;
    case ST_GAME:         setRgbLed(0, 0, 140);   break;
    case ST_CONFIRM_KILL: setRgbLed(160, 0, 0);   break;
    case ST_WIN_PICK:     setRgbLed(140, 100, 0); break;
    case ST_GAMEOVER:     setRgbLed(120, 0, 140); break;
    default:              setRgbLed(0, 70, 90);   break;
  }
}

// ===================== HELPER RUOLI / LOGICA =====================
static bool isCustomRole(uint8_t id) {
  return id >= ROLE_CUSTOM_BASE && (id - ROLE_CUSTOM_BASE) < save.customCount;
}

static const char* getRoleName(uint8_t id) {
  switch (id) {
    case ROLE_VILLICO:    return "Villico";
    case ROLE_LUPO:       return "Lupo";
    case ROLE_VEGGENTE:   return "Veggente";
    case ROLE_GUARDIA:    return "Guardia";
    case ROLE_CACCIATORE: return "Cacciatore";
    case ROLE_STREGA:     return "Strega";
    case ROLE_BAMBINA:    return "Bambina";
    case ROLE_CUPIDO:     return "Cupido";
    case ROLE_GUFO:       return "Gufo";
    default:
      if (isCustomRole(id)) return save.customRoles[id - ROLE_CUSTOM_BASE].name;
      return "Ruolo";
  }
}

static const char* getRoleIconKey(uint8_t id) {
  switch (id) {
    case ROLE_VILLICO:    return "villico";
    case ROLE_LUPO:       return "lupo";
    case ROLE_VEGGENTE:   return "veggente";
    case ROLE_GUARDIA:    return "guardia";
    case ROLE_CACCIATORE: return "cacciatore";
    case ROLE_STREGA:     return "strega";
    case ROLE_BAMBINA:    return "bambina";
    case ROLE_CUPIDO:     return "cupido";
    case ROLE_GUFO:       return "gufo";
    default:
      if (isCustomRole(id)) {
        uint8_t ix = save.customRoles[id - ROLE_CUSTOM_BASE].iconIdx % NUM_CUSTOM_ICONS;
        return CUSTOM_ICONS[ix].key;
      }
      return "c_star";
  }
}

static uint8_t getRoleFaction(uint8_t id) {
  switch (id) {
    case ROLE_LUPO:       return F_WOLF;
    case ROLE_VILLICO:
    case ROLE_VEGGENTE:
    case ROLE_GUARDIA:
    case ROLE_CACCIATORE:
    case ROLE_STREGA:
    case ROLE_BAMBINA:
    case ROLE_CUPIDO:
    case ROLE_GUFO:       return F_VILLAGE;
    default:
      if (isCustomRole(id)) return save.customRoles[id - ROLE_CUSTOM_BASE].faction;
      return F_VILLAGE;
  }
}

static uint8_t getRoleWake(uint8_t id) {
  switch (id) {
    case ROLE_LUPO:
    case ROLE_BAMBINA:
    case ROLE_GUARDIA:
    case ROLE_VEGGENTE:
    case ROLE_STREGA:
      return W_EVERY;
    case ROLE_CUPIDO:
      return W_NIGHT1;
    case ROLE_CACCIATORE:
    case ROLE_GUFO:
    case ROLE_VILLICO:
      return W_PASSIVE;
    default:
      if (isCustomRole(id)) return save.customRoles[id - ROLE_CUSTOM_BASE].wake;
      return W_PASSIVE;
  }
}

static bool isEveryNightRole(uint8_t id) {
  return getRoleWake(id) == W_EVERY;
}

static int roleSortOrder(uint8_t id) {
  // 0..199: ruoli chiamati OGNI NOTTE (ciano)
  switch (id) {
    case ROLE_LUPO:       return 10;
    case ROLE_BAMBINA:    return 20;
    case ROLE_GUARDIA:    return 30;
    case ROLE_VEGGENTE:   return 40;
    case ROLE_STREGA:     return 50;
    // 200..: solo Notte 1 / passivi (oro)
    case ROLE_CUPIDO:     return 200;
    case ROLE_CACCIATORE: return 220;
    case ROLE_GUFO:       return 230;
    case ROLE_VILLICO:    return 290;
    default:
      if (isCustomRole(id)) {
        uint8_t ci = id - ROLE_CUSTOM_BASE;
        uint8_t w = save.customRoles[ci].wake;
        if (w == W_EVERY)  return 100 + ci;
        if (w == W_NIGHT1) return 210 + ci;
        return 250 + ci;
      }
      return 300;
  }
}

static const char* getRoleDesc(uint8_t id) {
  switch (id) {
    case ROLE_VILLICO:
      return "Nessun potere notturno. Discuti di giorno e aiuta a scoprire i Lupi.";
    case ROLE_LUPO:
      return "Ogni notte ti svegli col branco e indicate insieme una vittima al Master.";
    case ROLE_VEGGENTE:
      return "Ogni notte indichi un giocatore al Master per sapere se e' un Lupo.";
    case ROLE_GUARDIA:
      return "Ogni notte indichi un giocatore da proteggere (di solito non due volte di fila).";
    case ROLE_CACCIATORE:
      return "Se vieni eliminato o linciato, puoi eliminare subito un altro giocatore.";
    case ROLE_STREGA:
      return "Due pozioni (usabili anche stessa notte): Cura (salva un vivo o resuscita un morto) e Veleno (uccide un giocatore).";
    case ROLE_BAMBINA:
      return "Di notte, mentre si svegliano i Lupi, puoi sbirciare senza farti vedere. Se ti scoprono muori subito.";
    case ROLE_CUPIDO:
      return "Notte 1: scegli due giocatori (puoi scegliere anche te stesso) che diventano Innamorati. Vincono se restano gli ultimi 2 vivi.";
    case ROLE_GUFO:
      return "Indica un giocatore secondo le regole del tavolo per il segno del Gufo nelle votazioni.";
    default:
      return "Ruolo speciale personalizzato: segui le istruzioni del Master.";
  }
}

static const char* wakeShort(uint8_t w) {
  if (w == W_NIGHT1) return "N1";
  if (w == W_EVERY) return "OG";
  return "PA";
}

static const char* wakeLabel(uint8_t w) {
  if (w == W_NIGHT1) return "NOTTE 1";
  if (w == W_EVERY) return "OGNI NOTTE";
  return "PASSIVO";
}

static const char* factionShort(uint8_t f) {
  if (f == F_WOLF) return "LUP";
  if (f == F_NEUTRAL) return "NEU";
  return "VIL";
}

static const char* factionLabel(uint8_t f) {
  if (f == F_WOLF) return "LUPI";
  if (f == F_NEUTRAL) return "NEUTRO";
  return "VILLAGGIO";
}

static int totalConfiguredRoles() {
  int t = save.lupiCount + save.veggenteCount + save.guardiaCount +
          save.cacciatoreCount + save.stregaCount + save.bambinaCount +
          save.cupidoCount + save.gufoCount;
  for (uint8_t i = 0; i < save.customCount; ++i) {
    t += save.customRoles[i].count;
  }
  return t;
}

static int totalWolvesConfigured() {
  int t = save.lupiCount;
  for (uint8_t i = 0; i < save.customCount; ++i) {
    if (save.customRoles[i].faction == F_WOLF) t += save.customRoles[i].count;
  }
  return t;
}

static int countAliveAll() {
  int c = 0;
  for (uint8_t i = 0; i < save.playerCount; ++i) {
    if (save.players[i].alive) c++;
  }
  return c;
}

static int countAliveWolves() {
  int c = 0;
  for (uint8_t i = 0; i < save.playerCount; ++i) {
    if (save.players[i].alive && getRoleFaction(save.players[i].roleId) == F_WOLF) c++;
  }
  return c;
}

static int countLoversAll() {
  int c = 0;
  for (uint8_t i = 0; i < save.playerCount; ++i) {
    if (save.players[i].lover) c++;
  }
  return c;
}

static String roleOwnersString(uint8_t roleId, bool markDead) {
  String out = "";
  for (uint8_t i = 0; i < save.playerCount; ++i) {
    if (save.players[i].roleId == roleId) {
      if (out.length() > 0) out += ", ";
      out += save.players[i].name;
      if (markDead && !save.players[i].alive) out += "(M)";
    }
  }
  if (out.length() == 0) out = "-";
  return out;
}

static String stregaPotionsShort() {
  String s = "C:";
  s += save.stregaCuraUsed ? "US" : "OK";
  s += " V:";
  s += save.stregaVelenoUsed ? "US" : "OK";
  return s;
}

static void buildGameOrder() {
  gameOrder.clear();
  for (uint8_t i = 0; i < save.playerCount; ++i) {
    gameOrder.push_back((int)i);
  }
  std::stable_sort(gameOrder.begin(), gameOrder.end(), [](int a, int b) {
    return roleSortOrder(save.players[a].roleId) < roleSortOrder(save.players[b].roleId);
  });
}

static void addUniqueRole(uint8_t rId) {
  for (uint8_t existing : presentRoles) {
    if (existing == rId) return;
  }
  presentRoles.push_back(rId);
}

static void buildPresentRoles() {
  presentRoles.clear();
  if (save.assigned && save.playerCount > 0) {
    for (uint8_t i = 0; i < save.playerCount; ++i) {
      addUniqueRole(save.players[i].roleId);
    }
  } else {
    if (save.lupiCount > 0) addUniqueRole(ROLE_LUPO);
    if (save.veggenteCount > 0) addUniqueRole(ROLE_VEGGENTE);
    if (save.guardiaCount > 0) addUniqueRole(ROLE_GUARDIA);
    if (save.cacciatoreCount > 0) addUniqueRole(ROLE_CACCIATORE);
    if (save.stregaCount > 0) addUniqueRole(ROLE_STREGA);
    if (save.bambinaCount > 0) addUniqueRole(ROLE_BAMBINA);
    if (save.cupidoCount > 0) addUniqueRole(ROLE_CUPIDO);
    if (save.gufoCount > 0) addUniqueRole(ROLE_GUFO);
    for (uint8_t c = 0; c < save.customCount; ++c) {
      if (save.customRoles[c].count > 0) addUniqueRole((uint8_t)(ROLE_CUSTOM_BASE + c));
    }
    addUniqueRole(ROLE_VILLICO);
  }
  std::sort(presentRoles.begin(), presentRoles.end(), [](uint8_t a, uint8_t b) {
    return roleSortOrder(a) < roleSortOrder(b);
  });
}

static void generateToken(char out[TOKEN_LEN]) {
  uint32_t r = esp_random();
  snprintf(out, TOKEN_LEN, "%08lX", (unsigned long)r);
}

static int findPlayerByToken(const String& tok) {
  if (tok.length() == 0) return -1;
  for (uint8_t i = 0; i < save.playerCount; ++i) {
    if (tok == save.players[i].token) return (int)i;
  }
  return -1;
}

static void removePlayerAt(int idx) {
  if (idx < 0 || idx >= save.playerCount) return;
  for (int i = idx; i < (int)save.playerCount - 1; ++i) {
    save.players[i] = save.players[i + 1];
  }
  save.playerCount--;
  if (lobbyIdx >= save.playerCount && lobbyIdx > 0) lobbyIdx--;
  persistSave();
}

static void removeCustomRoleAt(int idx) {
  if (idx < 0 || idx >= save.customCount) return;
  for (int i = idx; i < (int)save.customCount - 1; ++i) {
    save.customRoles[i] = save.customRoles[i + 1];
  }
  save.customCount--;
  persistSave();
}

static void assignRolesAndStart() {
  std::vector<uint8_t> deck;
  for (int i = 0; i < save.lupiCount; ++i) deck.push_back(ROLE_LUPO);
  for (int i = 0; i < save.veggenteCount; ++i) deck.push_back(ROLE_VEGGENTE);
  for (int i = 0; i < save.guardiaCount; ++i) deck.push_back(ROLE_GUARDIA);
  for (int i = 0; i < save.cacciatoreCount; ++i) deck.push_back(ROLE_CACCIATORE);
  for (int i = 0; i < save.stregaCount; ++i) deck.push_back(ROLE_STREGA);
  for (int i = 0; i < save.bambinaCount; ++i) deck.push_back(ROLE_BAMBINA);
  for (int i = 0; i < save.cupidoCount; ++i) deck.push_back(ROLE_CUPIDO);
  for (int i = 0; i < save.gufoCount; ++i) deck.push_back(ROLE_GUFO);
  for (uint8_t c = 0; c < save.customCount; ++c) {
    for (uint8_t q = 0; q < save.customRoles[c].count; ++q) {
      deck.push_back((uint8_t)(ROLE_CUSTOM_BASE + c));
    }
  }
  while (deck.size() < save.playerCount) {
    deck.push_back(ROLE_VILLICO);
  }
  for (int i = (int)deck.size() - 1; i > 0; --i) {
    int j = (int)(esp_random() % (uint32_t)(i + 1));
    uint8_t tmp = deck[i];
    deck[i] = deck[j];
    deck[j] = tmp;
  }
  for (uint8_t i = 0; i < save.playerCount; ++i) {
    save.players[i].roleId = deck[i];
    save.players[i].alive = 1;
    save.players[i].lover = 0;
  }

  save.assigned = 1;
  save.winner = WIN_NONE;
  save.stregaCuraUsed = 0;
  save.stregaVelenoUsed = 0;
  save.lastKillIdx = -1;
  save.guardIdx = -1;
  save.stregaHealIdx = -1;
  save.stregaPoisonIdx = -1;
  save.phase = ST_GAME;
  gameSelIdx = 0;
  gameScroll = 0;
  buildGameOrder();
  persistSave();
  updateLed();
}

static void resetToLobbyKeepPlayers() {
  save.phase = ST_LOBBY;
  save.assigned = 0;
  save.winner = WIN_NONE;
  save.wifiEnabled = 1;
  save.stregaCuraUsed = 0;
  save.stregaVelenoUsed = 0;
  save.lastKillIdx = -1;
  save.guardIdx = -1;
  save.stregaHealIdx = -1;
  save.stregaPoisonIdx = -1;
  for (uint8_t i = 0; i < save.playerCount; ++i) {
    save.players[i].alive = 1;
    save.players[i].lover = 0;
  }
  gameOrder.clear();
  gameSelIdx = 0;
  gameScroll = 0;
  persistSave();
  updateLed();
}

// ===================== SERVER WI-FI & CAPTIVE PORTAL =====================
static void appendJsonEscaped(String& out, const char* s) {
  while (*s) {
    char c = *s++;
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if (c == '\n') {
      out += ' ';
    } else if ((uint8_t)c >= 32) {
      out += c;
    }
  }
}

static void sendJson(int code, const String& body) {
  server.sendHeader("Cache-Control", "no-store");
  server.send(code, "application/json; charset=utf-8", body);
}

static bool isLobbyJoinOpen() {
  return !save.assigned && (save.phase == ST_LOBBY || save.phase == ST_QR);
}

static void handleRoot() {
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "text/html; charset=utf-8", INDEX_HTML);
}

static void handleNotFound() {
  server.sendHeader("Location", "http://192.168.4.1/", true);
  server.send(302, "text/plain", "");
}

static void handleJoin() {
  String name = server.arg("name");
  name.trim();
  if (name.length() == 0) {
    sendJson(400, "{\"ok\":false,\"msg\":\"Inserisci un nome valido.\"}");
    return;
  }
  if (name.length() >= NAME_LEN) {
    name = name.substring(0, NAME_LEN - 1);
  }
  String tok = server.arg("token");

  int existingByTok = findPlayerByToken(tok);
  if (existingByTok >= 0) {
    String j = "{\"ok\":true,\"token\":\"";
    j += save.players[existingByTok].token;
    j += "\",\"gid\":";
    j += String(save.gameId);
    j += "}";
    sendJson(200, j);
    return;
  }

  if (!isLobbyJoinOpen()) {
    sendJson(409, "{\"ok\":false,\"msg\":\"Partita gia iniziata.\"}");
    return;
  }
  if (save.playerCount >= MAX_PLAYERS) {
    sendJson(409, "{\"ok\":false,\"msg\":\"Lobby piena (max 20).\"}");
    return;
  }
  for (uint8_t i = 0; i < save.playerCount; ++i) {
    if (strcasecmp(save.players[i].name, name.c_str()) == 0) {
      sendJson(409, "{\"ok\":false,\"msg\":\"Nome gia usato da un altro giocatore.\"}");
      return;
    }
  }

  Player& p = save.players[save.playerCount];
  memset(&p, 0, sizeof(Player));
  strncpy(p.name, name.c_str(), NAME_LEN - 1);
  generateToken(p.token);
  p.roleId = ROLE_VILLICO;
  p.alive = 1;
  p.lover = 0;
  save.playerCount++;
  persistSave();

  String j = "{\"ok\":true,\"token\":\"";
  j += p.token;
  j += "\",\"gid\":";
  j += String(save.gameId);
  j += "}";
  sendJson(200, j);
}

static void handleStatus() {
  String tok = server.arg("token");
  int idx = findPlayerByToken(tok);
  if (idx < 0) {
    sendJson(200, "{\"ok\":false,\"gid\":" + String(save.gameId) + "}");
    return;
  }
  const Player& p = save.players[idx];
  const char* ph = "LOBBY";
  if (save.phase == ST_GAMEOVER) ph = "GAMEOVER";
  else if (save.assigned) ph = "GAME";

  String j = "{\"ok\":true,\"gid\":";
  j += String(save.gameId);
  j += ",\"phase\":\"";
  j += ph;
  j += "\",\"total\":";
  j += String((int)save.playerCount);
  j += ",\"winner\":";
  j += String((int)save.winner);
  j += ",\"name\":\"";
  appendJsonEscaped(j, p.name);
  j += "\",\"role\":\"";
  appendJsonEscaped(j, getRoleName(p.roleId));
  j += "\",\"icon\":\"";
  j += getRoleIconKey(p.roleId);
  j += "\",\"faction\":";
  j += String((int)getRoleFaction(p.roleId));
  j += ",\"desc\":\"";
  if (save.showDesc) appendJsonEscaped(j, getRoleDesc(p.roleId));
  j += "\"}";
  sendJson(200, j);
}

static void handleLeave() {
  if (isLobbyJoinOpen()) {
    String tok = server.arg("token");
    int idx = findPlayerByToken(tok);
    if (idx >= 0) removePlayerAt(idx);
  }
  sendJson(200, "{\"ok\":true}");
}

static void startWiFiAP() {
  if (apRunning) return;
  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(IPAddress(192, 168, 4, 1),
                    IPAddress(192, 168, 4, 1),
                    IPAddress(255, 255, 255, 0));
  WiFi.softAP(AP_SSID, nullptr, 1, 0, MAX_AP_CONNS);
  dnsServer.start(53, "*", WiFi.softAPIP());

  server.on("/", handleRoot);
  server.on("/api/join", handleJoin);
  server.on("/api/status", handleStatus);
  server.on("/api/leave", handleLeave);
  server.onNotFound(handleNotFound);
  server.begin();
  apRunning = true;
}

static void stopWiFiAP() {
  if (!apRunning) return;
  server.stop();
  dnsServer.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_OFF);
  apRunning = false;
}

static void syncWiFiForPhase() {
  if (save.phase == ST_SETUP || save.phase == ST_ADD_ROLE || save.phase == ST_ICON_PICK || !save.wifiEnabled) {
    stopWiFiAP();
  } else {
    startWiFiAP();
  }
}

// ===================== GRAFICA, FONT & ICONE SCALABILI =====================
static int readBatteryPct() {
  int b = M5.Power.getBatteryLevel();
  if (b > 100) b = 100;
  if (b < 0) return -1;
  return b;
}

static bool pollBattery() {
  int b = readBatteryPct();
  if (lastBatt == -2) {
    lastBatt = b;
    return true;
  }
  if (b < 0) {
    if (lastBatt != -1) {
      lastBatt = -1;
      return true;
    }
    return false;
  }
  if (lastBatt < 0 || (b - lastBatt >= 2) || (lastBatt - b >= 2) || (b == 0 && lastBatt != 0)) {
    lastBatt = b;
    return true;
  }
  return false;
}

static void resetFont(LovyanGFX& d) {
  d.setFont(&lgfx::fonts::Font0);
  d.setTextDatum(lgfx::textdatum::top_left);
  d.setTextSize(1);
}

static void setSerifFit(LovyanGFX& d, const char* text, int maxW, bool allow18 = true) {
  d.setTextSize(1);
  if (allow18) {
    d.setFont(&lgfx::fonts::FreeSerifBold18pt7b);
    if (d.textWidth(text) <= maxW) return;
  }
  d.setFont(&lgfx::fonts::FreeSerifBold12pt7b);
  if (d.textWidth(text) <= maxW) return;
  d.setFont(&lgfx::fonts::FreeSerifBold9pt7b);
  if (d.textWidth(text) <= maxW) return;
  d.setFont(&lgfx::fonts::Font0);
}

struct IconPainter {
  LovyanGFX& d;
  int ox, oy, s;

  void rect(int x, int y, int w, int h, uint16_t col) {
    d.fillRect(ox + x * s, oy + y * s, w * s, h * s, col);
  }
  void circ(int cx, int cy, int r, uint16_t col) {
    d.fillCircle(ox + cx * s, oy + cy * s, r * s, col);
  }
  void dcirc(int cx, int cy, int r, uint16_t col) {
    if (s <= 1) {
      d.drawCircle(ox + cx, oy + cy, r, col);
    } else {
      for (int i = 0; i < s; ++i) {
        if (r * s - i > 0) d.drawCircle(ox + cx * s, oy + cy * s, r * s - i, col);
      }
    }
  }
  void tri(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t col) {
    d.fillTriangle(ox + x0 * s, oy + y0 * s, ox + x1 * s, oy + y1 * s, ox + x2 * s, oy + y2 * s, col);
  }
  void vline(int x, int y, int h, uint16_t col) {
    d.fillRect(ox + x * s, oy + y * s, s, h * s, col);
  }
  void hline(int x, int y, int w, uint16_t col) {
    d.fillRect(ox + x * s, oy + y * s, w * s, s, col);
  }
  void line(int x0, int y0, int x1, int y1, uint16_t col) {
    if (s <= 1) {
      d.drawLine(ox + x0, oy + y0, ox + x1, oy + y1, col);
    } else {
      for (int dy = 0; dy < s; ++dy) {
        d.drawLine(ox + x0 * s, oy + y0 * s + dy, ox + x1 * s, oy + y1 * s + dy, col);
      }
    }
  }
};

static void drawCustomIconByIdx(int x, int y, uint8_t iconIdx, uint16_t bg, int scale = 1) {
  IconPainter p{gfx(), x, y, scale};
  switch (iconIdx % NUM_CUSTOM_ICONS) {
    case 0: // Stella
      p.tri(7, 0, 2, 9, 12, 9, TFT_YELLOW);
      p.tri(7, 13, 2, 4, 12, 4, TFT_YELLOW);
      break;
    case 1: // Cuore
      p.circ(4, 5, 3, COL_PINK);
      p.circ(10, 5, 3, COL_PINK);
      p.tri(1, 6, 13, 6, 7, 13, COL_PINK);
      break;
    case 2: // Teschio
      p.circ(7, 5, 4, TFT_WHITE);
      p.rect(4, 9, 6, 3, TFT_WHITE);
      p.rect(4, 4, 2, 2, TFT_BLACK);
      p.rect(8, 4, 2, 2, TFT_BLACK);
      p.vline(6, 10, 2, TFT_BLACK);
      p.vline(8, 10, 2, TFT_BLACK);
      break;
    case 3: // Luna
      p.circ(7, 7, 5, COL_SKY);
      p.circ(9, 5, 4, bg);
      break;
    case 4: // Corona
      p.rect(2, 9, 10, 3, COL_GOLD);
      p.tri(2, 9, 2, 4, 5, 9, COL_GOLD);
      p.tri(5, 9, 7, 2, 9, 9, COL_GOLD);
      p.tri(9, 9, 12, 4, 12, 9, COL_GOLD);
      break;
    case 5: // Spada
      p.line(11, 1, 3, 9, TFT_LIGHTGREY);
      p.line(12, 2, 4, 10, TFT_WHITE);
      p.line(2, 7, 7, 12, TFT_ORANGE);
      p.line(4, 10, 2, 12, TFT_ORANGE);
      break;
    case 6: // Fulmine
      p.tri(8, 0, 2, 7, 7, 7, TFT_YELLOW);
      p.tri(6, 6, 12, 6, 5, 13, TFT_YELLOW);
      break;
    case 7: // Fiamma
      p.circ(7, 9, 4, TFT_ORANGE);
      p.tri(3, 8, 11, 8, 7, 1, TFT_ORANGE);
      p.circ(7, 10, 2, TFT_YELLOW);
      break;
    case 8: // Occhio
      p.tri(0, 7, 7, 2, 7, 12, TFT_WHITE);
      p.tri(13, 7, 7, 2, 7, 12, TFT_WHITE);
      p.circ(7, 7, 3, TFT_CYAN);
      p.rect(6, 6, 2, 2, TFT_BLACK);
      break;
    case 9: // Pozione
      p.rect(5, 1, 4, 2, COL_CORK);
      p.rect(6, 3, 2, 3, TFT_LIGHTGREY);
      p.tri(2, 12, 12, 12, 7, 5, TFT_GREEN);
      p.rect(3, 10, 8, 3, TFT_GREEN);
      p.rect(5, 8, 1, 2, TFT_WHITE);
      break;
    case 10: // Chiave
      p.circ(4, 7, 3, COL_GOLD);
      p.circ(4, 7, 1, bg);
      p.rect(7, 6, 6, 2, COL_GOLD);
      p.rect(10, 8, 1, 2, COL_GOLD);
      p.rect(12, 8, 1, 3, COL_GOLD);
      break;
    case 11: // Maschera
      p.rect(2, 3, 10, 6, TFT_MAGENTA);
      p.tri(2, 9, 11, 9, 7, 13, TFT_MAGENTA);
      p.rect(4, 5, 2, 2, bg);
      p.rect(8, 5, 2, 2, bg);
      p.hline(5, 10, 4, TFT_WHITE);
      break;
    case 12: // Scudo
      p.rect(2, 1, 10, 7, TFT_LIGHTGREY);
      p.tri(2, 8, 11, 8, 7, 13, TFT_LIGHTGREY);
      p.rect(4, 3, 6, 5, TFT_BLUE);
      p.tri(4, 8, 9, 8, 7, 11, TFT_BLUE);
      break;
    case 13: // Zampa
      p.circ(7, 9, 3, TFT_ORANGE);
      p.circ(3, 5, 1, TFT_ORANGE);
      p.circ(6, 3, 1, TFT_ORANGE);
      p.circ(9, 3, 1, TFT_ORANGE);
      p.circ(11, 6, 1, TFT_ORANGE);
      break;
    case 14: // Croce
      p.rect(5, 1, 4, 12, COL_GOLD);
      p.rect(2, 4, 10, 4, COL_GOLD);
      p.rect(6, 2, 2, 10, TFT_YELLOW);
      break;
    case 15: // Bomba
      p.circ(6, 8, 4, 0x4208);
      p.dcirc(6, 8, 4, TFT_LIGHTGREY);
      p.rect(5, 3, 3, 2, TFT_LIGHTGREY);
      p.line(7, 3, 10, 1, COL_CORK);
      p.circ(11, 2, 2, TFT_ORANGE);
      p.rect(11, 1, 1, 1, TFT_YELLOW);
      p.rect(4, 6, 1, 1, TFT_WHITE);
      break;
    case 16: // Clessidra
      p.rect(2, 1, 10, 2, COL_CORK);
      p.rect(2, 11, 10, 2, COL_CORK);
      p.tri(3, 3, 11, 3, 7, 7, COL_SKY);
      p.tri(7, 7, 3, 11, 11, 11, COL_SKY);
      p.tri(4, 11, 10, 11, 7, 8, TFT_YELLOW);
      p.rect(6, 4, 2, 2, TFT_YELLOW);
      break;
    case 17: // Libro
    default:
      p.rect(2, 1, 10, 12, TFT_BLUE);
      p.rect(2, 1, 2, 12, COL_SKY);
      p.rect(4, 11, 8, 2, TFT_WHITE);
      p.rect(5, 4, 5, 1, COL_GOLD);
      p.rect(5, 7, 4, 1, COL_GOLD);
      break;
  }
}

static void drawRoleIcon(int x, int y, uint8_t roleId, uint16_t bg = TFT_BLACK, int scale = 1) {
  IconPainter p{gfx(), x, y, scale};
  switch (roleId) {
    case ROLE_LUPO:
      p.tri(1, 0, 5, 5, 1, 7, TFT_RED);
      p.tri(12, 0, 8, 5, 12, 7, TFT_RED);
      p.rect(2, 5, 10, 6, TFT_RED);
      p.tri(2, 11, 12, 11, 7, 13, TFT_RED);
      p.rect(4, 7, 2, 2, TFT_YELLOW);
      p.rect(8, 7, 2, 2, TFT_YELLOW);
      break;
    case ROLE_VEGGENTE:
      p.circ(7, 6, 5, TFT_CYAN);
      p.rect(5, 3, 2, 2, TFT_WHITE);
      p.rect(3, 11, 8, 2, TFT_LIGHTGREY);
      break;
    case ROLE_GUARDIA:
      p.rect(2, 1, 10, 7, TFT_BLUE);
      p.tri(2, 8, 12, 8, 7, 13, TFT_BLUE);
      p.vline(7, 3, 8, TFT_WHITE);
      p.hline(4, 6, 7, TFT_WHITE);
      break;
    case ROLE_CACCIATORE:
      p.dcirc(7, 7, 5, TFT_ORANGE);
      p.vline(7, 0, 14, TFT_ORANGE);
      p.hline(0, 7, 14, TFT_ORANGE);
      p.rect(6, 6, 2, 2, TFT_WHITE);
      break;
    case ROLE_STREGA:
      p.rect(5, 1, 4, 2, COL_CORK);
      p.rect(6, 3, 2, 2, TFT_LIGHTGREY);
      p.circ(7, 9, 4, TFT_MAGENTA);
      p.rect(5, 8, 2, 2, TFT_WHITE);
      break;
    case ROLE_BAMBINA:
      p.tri(1, 3, 7, 7, 1, 11, COL_PINK);
      p.tri(13, 3, 7, 7, 13, 11, COL_PINK);
      p.circ(7, 7, 2, TFT_WHITE);
      break;
    case ROLE_CUPIDO:
      p.circ(4, 5, 3, COL_PINK);
      p.circ(10, 5, 3, COL_PINK);
      p.tri(1, 6, 13, 6, 7, 13, COL_PINK);
      p.line(2, 12, 12, 2, TFT_YELLOW);
      break;
    case ROLE_GUFO:
      p.tri(1, 4, 2, 0, 5, 3, COL_CORK);
      p.tri(12, 4, 11, 0, 8, 3, COL_CORK);
      p.rect(2, 3, 10, 6, COL_CORK);
      p.circ(7, 8, 5, COL_CORK);
      p.circ(4, 6, 2, TFT_YELLOW);
      p.circ(10, 6, 2, TFT_YELLOW);
      p.rect(4, 6, 1, 1, TFT_BLACK);
      p.rect(9, 6, 1, 1, TFT_BLACK);
      p.tri(6, 8, 8, 8, 7, 11, TFT_ORANGE);
      break;
    case ROLE_VILLICO:
      p.tri(1, 6, 7, 1, 13, 6, TFT_GREEN);
      p.rect(3, 6, 8, 7, TFT_DARKGREEN);
      p.rect(6, 9, 2, 4, TFT_BLACK);
      break;
    default:
      if (isCustomRole(roleId)) {
        drawCustomIconByIdx(x, y, save.customRoles[roleId - ROLE_CUSTOM_BASE].iconIdx, bg, scale);
      } else {
        drawCustomIconByIdx(x, y, 0, bg, scale);
      }
      break;
  }
}

static void drawHeader(const char* title, uint16_t bg, int batt) {
  auto& d = gfx();
  d.fillRect(0, 0, 240, 19, bg);
  d.setFont(&lgfx::fonts::FreeSerifBold9pt7b);
  d.setTextSize(1);
  d.setTextColor(TFT_WHITE);
  d.setTextDatum(lgfx::textdatum::baseline_left);
  d.drawString(title, 4, 14);

  resetFont(d);
  d.setTextColor(TFT_WHITE, bg);
  d.setTextDatum(lgfx::textdatum::middle_right);
  char bBuf[12];
  if (batt >= 0) snprintf(bBuf, sizeof(bBuf), "B:%d%%", batt);
  else snprintf(bBuf, sizeof(bBuf), "B:--");
  d.drawString(bBuf, 236, 9);
  d.setTextDatum(lgfx::textdatum::top_left);
}

static void drawFooter(const char* line1, const char* line2 = nullptr) {
  auto& d = gfx();
  d.drawFastHLine(0, 111, 240, TFT_DARKGREY);
  d.setTextSize(1);
  if (isFlashActive()) {
    d.setTextColor(TFT_YELLOW, TFT_BLACK);
    d.setCursor(4, 116);
    d.print(flashMsg);
    return;
  }
  d.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  if (line2 == nullptr) {
    d.setCursor(4, 118);
    d.print(line1);
  } else {
    d.setCursor(4, 114);
    d.print(line1);
    d.setCursor(4, 124);
    d.print(line2);
  }
}

static void drawScrollbar(int topY, int trackH, int total, int visible, int scroll) {
  if (total <= visible) return;
  auto& d = gfx();
  int maxScroll = total - visible;
  d.fillRect(236, topY, 2, trackH, 0x2104);
  int thumbH = (trackH * visible) / total;
  if (thumbH < 8) thumbH = 8;
  int thumbY = topY + ((trackH - thumbH) * scroll) / maxScroll;
  d.fillRect(236, thumbY, 2, thumbH, TFT_CYAN);
}

static String fitStr(const String& s, size_t maxLen) {
  if (s.length() <= maxLen) return s;
  return s.substring(0, maxLen);
}

static int setupRowCount() {
  return 8 + (int)save.customCount + 2;
}

static void drawPlayerRow(int y, int pIdx, bool sel) {
  auto& d = gfx();
  const Player& p = save.players[pIdx];
  uint16_t bg = sel ? COL_SELECT : TFT_BLACK;
  bool everyNight = isEveryNightRole(p.roleId);
  uint16_t groupCol = everyNight ? TFT_CYAN : COL_GOLD;

  d.fillRect(1, y, 2, 14, groupCol);
  d.fillRect(3, y, 231, 14, bg);
  drawRoleIcon(5, y, p.roleId, bg);

  uint16_t roleCol = p.alive ? groupCol : TFT_DARKGREY;
  uint16_t nameCol = p.alive ? (sel ? TFT_WHITE : TFT_LIGHTGREY) : TFT_DARKGREY;

  d.setTextSize(1);
  d.setTextColor(roleCol, bg);
  d.setCursor(21, y + 3);
  d.print(fitStr(String(getRoleName(p.roleId)), 10));

  d.setTextColor(nameCol, bg);
  d.setCursor(83, y + 3);
  d.print(fitStr(String(p.name), 10));

  int bx = 146;
  if (p.lover) {
    d.setTextColor(COL_PINK, bg);
    d.setCursor(bx, y + 3);
    d.print("<");
    bx += 8;
  }
  if (save.guardIdx == pIdx) {
    d.setTextColor(COL_SKY, bg);
    d.setCursor(bx, y + 3);
    d.print("D");
    bx += 8;
  }
  if (save.stregaHealIdx == pIdx) {
    d.setTextColor(TFT_GREEN, bg);
    d.setCursor(bx, y + 3);
    d.print("C");
    bx += 8;
  }
  if (save.stregaPoisonIdx == pIdx) {
    d.setTextColor(TFT_MAGENTA, bg);
    d.setCursor(bx, y + 3);
    d.print("V");
  }

  d.setTextColor(p.alive ? TFT_GREEN : TFT_RED, bg);
  d.setCursor(190, y + 3);
  d.print(p.alive ? "[VIVO]" : "[MORT]");
}

static void drawOptions() {
  auto& d = gfx();
  d.fillScreen(TFT_BLACK);
  char hdr[28];
  snprintf(hdr, sizeof(hdr), "OPZIONI %d/%d", optIdx + 1, OI_COUNT);
  drawHeader(hdr, COL_HDR_SETUP, lastBatt);

  const int VIS = 6;
  if (optIdx < optScroll) optScroll = optIdx;
  if (optIdx >= optScroll + VIS) optScroll = optIdx - VIS + 1;

  static const char* const LABELS[OI_COUNT] = {
      "Luminosita",
      "Volume bip",
      "Schermo",
      "Rotazione",
      "LED stato",
      "WiFi AP",
      "Desc. su tel",
      "Mostra QR",
      "Mostra ruolo",
      "Nuova Lobby",
      "Torna Setup",
      "Chiudi menu"
  };

  d.setTextSize(1);
  for (int row = 0; row < VIS; ++row) {
    int i = optScroll + row;
    if (i >= OI_COUNT) break;
    int y = 21 + row * 14;
    bool sel = (i == optIdx);
    uint16_t bg = sel ? COL_SELECT : TFT_BLACK;
    d.fillRect(2, y, 232, 13, bg);
    d.setTextColor(sel ? TFT_WHITE : TFT_LIGHTGREY, bg);
    d.setCursor(6, y + 3);
    d.print(sel ? "> " : "  ");
    d.print(LABELS[i]);

    String val;
    switch (i) {
      case OI_BRIGHT:    val = "< " + String((int)save.brightPct) + "% >"; break;
      case OI_VOLUME:    val = save.volPct == 0 ? "< MUTO >" : ("< " + String((int)save.volPct) + "% >"); break;
      case OI_TIMEOUT:   val = String("< ") + SCREEN_TIMEOUTS[save.timeoutIdx].label + " >"; break;
      case OI_ROT:       val = "< " + String((int)save.displayRot) + " >"; break;
      case OI_LED:       val = String("< ") + (save.ledEnabled ? "ON" : "OFF") + " >"; break;
      case OI_WIFI:      val = String("< ") + (save.wifiEnabled ? "ON" : "OFF") + " >"; break;
      case OI_DESC:      val = String("< ") + (save.showDesc ? "ON" : "OFF") + " >"; break;
      case OI_QR:        val = "[Ent: QR]"; break;
      case OI_SHOW_ROLE: val = "[Ent: Apri]"; break;
      case OI_TO_LOBBY:
        val = (optConfirmAction == OI_TO_LOBBY) ? "[Ent: SICURO?]" : "[Ent: Reset]";
        break;
      case OI_TO_SETUP:
        val = (optConfirmAction == OI_TO_SETUP) ? "[Ent: SICURO?]" : "[Ent: Setup]";
        break;
      case OI_CLOSE:     val = "[Opt/Esc]"; break;
    }
    d.setTextColor(sel ? TFT_YELLOW : TFT_GREENYELLOW, bg);
    d.setCursor(116, y + 3);
    d.print(val);
  }
  drawScrollbar(21, VIS * 14, OI_COUNT, VIS, optScroll);
  drawFooter("Su/Giu:; . Mod:, / Esci:Opt/Esc");
}

static void drawSetup() {
  auto& d = gfx();
  d.fillScreen(TFT_BLACK);
  drawHeader("LUPUS SETUP", COL_HDR_SETUP, lastBatt);

  int total = setupRowCount();
  const int VIS = 5;
  if (setupIdx >= total) setupIdx = total - 1;
  if (setupIdx < setupScroll) setupScroll = setupIdx;
  if (setupIdx >= setupScroll + VIS) setupScroll = setupIdx - VIS + 1;

  d.setTextSize(1);
  for (int row = 0; row < VIS; ++row) {
    int i = setupScroll + row;
    if (i >= total) break;
    int y = 21 + row * 17;
    bool sel = (i == setupIdx);
    uint16_t bg = sel ? COL_SELECT : TFT_BLACK;
    d.fillRect(2, y, 232, 16, bg);

    if (i < 8) {
      uint8_t rId = ROLE_LUPO;
      int qt = 0;
      if (i == 0) { rId = ROLE_LUPO; qt = save.lupiCount; }
      else if (i == 1) { rId = ROLE_VEGGENTE; qt = save.veggenteCount; }
      else if (i == 2) { rId = ROLE_GUARDIA; qt = save.guardiaCount; }
      else if (i == 3) { rId = ROLE_CACCIATORE; qt = save.cacciatoreCount; }
      else if (i == 4) { rId = ROLE_STREGA; qt = save.stregaCount; }
      else if (i == 5) { rId = ROLE_BAMBINA; qt = save.bambinaCount; }
      else if (i == 6) { rId = ROLE_CUPIDO; qt = save.cupidoCount; }
      else if (i == 7) { rId = ROLE_GUFO; qt = save.gufoCount; }

      drawRoleIcon(5, y + 1, rId, bg);
      d.setTextColor(sel ? TFT_WHITE : TFT_LIGHTGREY, bg);
      d.setCursor(23, y + 5);
      d.print(getRoleName(rId));
      d.setTextColor(sel ? TFT_YELLOW : (qt > 0 ? TFT_GREENYELLOW : TFT_DARKGREY), bg);
      d.setCursor(166, y + 5);
      d.printf("< %d >", qt);
    } else if (i < 8 + (int)save.customCount) {
      int ci = i - 8;
      const CustomRole& cr = save.customRoles[ci];
      drawRoleIcon(5, y + 1, (uint8_t)(ROLE_CUSTOM_BASE + ci), bg);
      d.setTextColor(sel ? TFT_WHITE : TFT_LIGHTGREY, bg);
      d.setCursor(23, y + 5);
      d.print(fitStr(String(cr.name), 15));
      d.setTextColor(TFT_CYAN, bg);
      d.setCursor(124, y + 5);
      d.printf("%s/%s", wakeShort(cr.wake), factionShort(cr.faction));
      d.setTextColor(sel ? TFT_YELLOW : TFT_GREENYELLOW, bg);
      d.setCursor(172, y + 5);
      d.printf("< %d >", (int)cr.count);
    } else if (i == 8 + (int)save.customCount) {
      d.setTextColor(sel ? TFT_YELLOW : TFT_CYAN, bg);
      d.setCursor(8, y + 5);
      if (save.customCount < MAX_CUSTOM) d.print("+ Aggiungi ruolo custom");
      else d.print("(Max 8 ruoli custom)");
    } else {
      d.setTextColor(sel ? TFT_YELLOW : TFT_GREEN, bg);
      d.setCursor(8, y + 5);
      d.printf(">> APRI LOBBY WIFI (Ruoli:%d)", totalConfiguredRoles());
    }
  }
  drawScrollbar(21, VIS * 17, total, VIS, setupScroll);
  if (setupIdx >= 8 && setupIdx < 8 + (int)save.customCount) {
    drawFooter("Su/Giu:; . ,/:Qt Del:Rim Ent:Ok");
  } else {
    drawFooter("Su/Giu:; . Mod:, / Ent:Ok Opt:Opz");
  }
}

static void drawAddRole() {
  auto& d = gfx();
  d.fillScreen(TFT_BLACK);
  drawHeader("NUOVO RUOLO", COL_HDR_SETUP, lastBatt);
  d.setTextSize(1);

  d.setTextColor(addRoleField == 0 ? TFT_YELLOW : TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(6, 20);
  d.print("Nome ruolo:");
  d.drawRect(6, 29, 228, 14, addRoleField == 0 ? TFT_YELLOW : TFT_DARKGREY);
  d.setTextColor(TFT_GREENYELLOW, TFT_BLACK);
  d.setCursor(10, 32);
  d.print(editName);
  if (addRoleField == 0) d.print("_");

  d.setTextColor(addRoleField == 1 ? TFT_YELLOW : TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(6, 46);
  d.printf("Quando:   < %s >", wakeLabel(addRoleWake));

  d.setTextColor(addRoleField == 2 ? TFT_YELLOW : TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(6, 58);
  d.printf("Fazione:  < %s >", factionLabel(addRoleFaction));

  d.setTextColor(addRoleField == 3 ? TFT_YELLOW : TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(6, 70);
  d.printf("Quantita: < %d >", (int)addRoleCount);

  d.setTextColor(addRoleField == 4 ? TFT_YELLOW : TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(6, 83);
  d.printf("Icona:    %s", CUSTOM_ICONS[addRoleIcon % NUM_CUSTOM_ICONS].label);
  d.setTextColor(addRoleField == 4 ? TFT_CYAN : TFT_DARKGREY, TFT_BLACK);
  d.setCursor(168, 83);
  d.print("[Grid]");

  d.fillRect(212, 78, 18, 18, COL_INFO_BAR);
  d.drawRect(212, 78, 18, 18, addRoleField == 4 ? TFT_YELLOW : TFT_DARKGREY);
  drawCustomIconByIdx(214, 80, addRoleIcon, COL_INFO_BAR, 1);

  uint16_t saveBg = (addRoleField == 5) ? COL_SELECT : 0x0260;
  d.fillRect(6, 97, 228, 12, saveBg);
  d.setTextColor(addRoleField == 5 ? TFT_YELLOW : TFT_GREENYELLOW, saveBg);
  d.setCursor(64, 99);
  d.print(">> SALVA RUOLO <<");

  if (addRoleField == 0) drawFooter("Scrivi nome  Tab/Ent:Av  Esc:Ann");
  else if (addRoleField == 4) drawFooter("Ent:Griglia  ,/:Cambia  Tab:Salva");
  else if (addRoleField == 5) drawFooter("Ent:SALVA  Su/Giu:; .  Esc:Annulla");
  else drawFooter(",/:Cambia  Tab/Ent:Av  Esc:Ann");
}

static void drawIconPick() {
  auto& d = gfx();
  d.fillScreen(TFT_BLACK);
  char hdr[28];
  snprintf(hdr, sizeof(hdr), "ICONE %d/%d", (int)addRoleIcon + 1, (int)NUM_CUSTOM_ICONS);
  drawHeader(hdr, COL_HDR_SETUP, lastBatt);

  const int cellW = 34;
  const int cellH = 22;
  const int gapX = 3;
  const int gapY = 2;
  const int startX = 10;
  const int startY = 22;

  for (uint8_t i = 0; i < NUM_CUSTOM_ICONS; ++i) {
    int col = i % ICON_GRID_COLS;
    int row = i / ICON_GRID_COLS;
    int cx = startX + col * (cellW + gapX);
    int cy = startY + row * (cellH + gapY);
    bool sel = (i == addRoleIcon);
    uint16_t bg = sel ? COL_SELECT : COL_INFO_BAR;

    d.fillRect(cx, cy, cellW, cellH, bg);
    if (sel) {
      d.drawRect(cx, cy, cellW, cellH, TFT_YELLOW);
      d.drawRect(cx + 1, cy + 1, cellW - 2, cellH - 2, TFT_YELLOW);
    } else {
      d.drawRect(cx, cy, cellW, cellH, 0x4208);
    }
    drawCustomIconByIdx(cx + 10, cy + 4, i, bg, 1);
  }

  d.fillRect(0, 96, 240, 14, COL_INFO_BAR);
  d.setTextSize(1);
  d.setTextColor(TFT_YELLOW, COL_INFO_BAR);
  d.setCursor(4, 99);
  String info = (editName.length() > 0 ? editName : String("Ruolo")) + " -> " +
                CUSTOM_ICONS[addRoleIcon % NUM_CUSTOM_ICONS].label;
  d.print(fitStr(info, 38));

  drawFooter("Su/Giu:; .  Sx/Dx:, /", "Ent:Scegli icona  Esc:Annulla");
}

static void drawRolePick() {
  auto& d = gfx();
  d.fillScreen(TFT_BLACK);
  int total = (int)presentRoles.size();
  char hdr[28];
  snprintf(hdr, sizeof(hdr), "MOSTRA RUOLO (%d)", total);
  drawHeader(hdr, COL_HDR_WIN, lastBatt);

  const int VIS = 5;
  if (total == 0) {
    d.setTextSize(1);
    d.setTextColor(TFT_DARKGREY, TFT_BLACK);
    d.setCursor(20, 56);
    d.print("Nessun ruolo presente.");
    drawFooter("Esc/R: Torna indietro");
    return;
  }

  if (rolePickIdx >= total) rolePickIdx = total - 1;
  if (rolePickIdx < 0) rolePickIdx = 0;
  if (rolePickIdx < rolePickScroll) rolePickScroll = rolePickIdx;
  if (rolePickIdx >= rolePickScroll + VIS) rolePickScroll = rolePickIdx - VIS + 1;

  d.setTextSize(1);
  for (int row = 0; row < VIS; ++row) {
    int i = rolePickScroll + row;
    if (i >= total) break;
    int y = 20 + row * 15;
    uint8_t rId = presentRoles[i];
    bool sel = (i == rolePickIdx);
    uint16_t bg = sel ? COL_SELECT : TFT_BLACK;
    uint8_t fac = getRoleFaction(rId);
    uint16_t facCol = (fac == F_WOLF) ? TFT_RED : ((fac == F_NEUTRAL) ? COL_GOLD : TFT_GREEN);

    d.fillRect(1, y, 2, 14, facCol);
    d.fillRect(3, y, 231, 14, bg);
    drawRoleIcon(6, y, rId, bg, 1);

    d.setTextColor(sel ? TFT_WHITE : TFT_LIGHTGREY, bg);
    d.setCursor(24, y + 3);
    d.print(fitStr(String(getRoleName(rId)), 18));

    d.setTextColor(facCol, bg);
    d.setCursor(190, y + 3);
    d.printf("[%s]", factionShort(fac));
  }
  drawScrollbar(20, VIS * 15, total, VIS, rolePickScroll);
  drawFooter("Ent:MOSTRA SCHERMO INTERO", "Su/Giu:; .  Esc/R:Torna");
}

static void drawRoleShow() {
  auto& d = gfx();
  uint8_t fac = getRoleFaction(roleShowId);
  uint16_t borderCol = TFT_GREEN;
  uint16_t bg = COL_BG_VIL;
  uint16_t pillBg = TFT_GREEN;
  uint16_t pillTxt = TFT_BLACK;
  const char* fTxt = "Fazione Villaggio";

  if (fac == F_WOLF) {
    borderCol = TFT_RED;
    bg = COL_BG_WOLF;
    pillBg = TFT_RED;
    pillTxt = TFT_WHITE;
    fTxt = "Fazione Lupi";
  } else if (fac == F_NEUTRAL) {
    borderCol = COL_GOLD;
    bg = COL_BG_NEU;
    pillBg = COL_GOLD;
    pillTxt = TFT_BLACK;
    fTxt = "Neutro";
  }

  d.fillScreen(bg);
  for (int i = 0; i < 4; ++i) {
    d.drawRect(i, i, 240 - 2 * i, 135 - 2 * i, borderCol);
  }

  // Icona ingrandita 4x (56x56 px) centrata in alto
  drawRoleIcon((240 - 56) / 2, 9, roleShowId, bg, 4);

  // Nome ruolo grande centrato con font serif (18pt -> 12pt -> 9pt -> Font0)
  String rName = String(getRoleName(roleShowId));
  rName.toUpperCase();
  setSerifFit(d, rName.c_str(), 220, true);
  d.setTextColor(TFT_WHITE);
  d.setTextDatum(lgfx::textdatum::middle_center);
  d.drawString(rName.c_str(), 120, 82);

  // Badge fazione in basso (serif bold 9pt)
  d.setFont(&lgfx::fonts::FreeSerifBold9pt7b);
  d.setTextSize(1);
  int fw = d.textWidth(fTxt);
  int pw = fw + 22;
  int px = (240 - pw) / 2;
  d.fillRoundRect(px, 103, pw, 21, 7, pillBg);
  d.setTextColor(pillTxt);
  d.setTextDatum(lgfx::textdatum::baseline_center);
  d.drawString(fTxt, 120, 117);
  resetFont(d);
}

static void drawLobby() {
  auto& d = gfx();
  d.fillScreen(TFT_BLACK);
  int stNum = apRunning ? (int)WiFi.softAPgetStationNum() : 0;
  char hdr[28];
  if (save.wifiEnabled) snprintf(hdr, sizeof(hdr), "LOBBY WiFi:%d/%d", stNum, MAX_AP_CONNS);
  else snprintf(hdr, sizeof(hdr), "LOBBY (OFF)");
  drawHeader(hdr, COL_HDR_LOBBY, lastBatt);

  d.setTextSize(1);
  d.setTextColor(TFT_CYAN, TFT_BLACK);
  d.setCursor(4, 22);
  d.printf("AP:%s 192.168.4.1", AP_SSID);

  int needed = totalConfiguredRoles();
  int villici = (int)save.playerCount - needed;
  d.setCursor(4, 33);
  if (villici < 0) {
    d.setTextColor(TFT_ORANGE, TFT_BLACK);
    d.printf("G:%d  Ruoli:%d  Mancano:%d!", (int)save.playerCount, needed, -villici);
  } else {
    d.setTextColor(TFT_GREENYELLOW, TFT_BLACK);
    d.printf("G:%d  Speciali:%d  Villici:%d", (int)save.playerCount, needed, villici);
  }

  d.drawFastHLine(0, 43, 240, TFT_DARKGREY);
  const int VIS = 5;
  if (lobbyIdx >= save.playerCount && lobbyIdx > 0) lobbyIdx = save.playerCount - 1;
  if (lobbyIdx < lobbyScroll) lobbyScroll = lobbyIdx;
  if (lobbyIdx >= lobbyScroll + VIS) lobbyScroll = lobbyIdx - VIS + 1;

  if (save.playerCount == 0) {
    d.setTextColor(TFT_DARKGREY, TFT_BLACK);
    d.setCursor(8, 66);
    d.print("Nessun giocatore ancora...");
    d.setCursor(8, 78);
    d.print("Premi Q per il QR o + per agg.");
  } else {
    for (int row = 0; row < VIS; ++row) {
      int i = lobbyScroll + row;
      if (i >= save.playerCount) break;
      int y = 45 + row * 13;
      bool sel = (i == lobbyIdx);
      uint16_t bg = sel ? COL_SELECT : TFT_BLACK;
      d.fillRect(2, y, 232, 12, bg);
      d.setTextColor(sel ? TFT_WHITE : TFT_LIGHTGREY, bg);
      d.setCursor(6, y + 2);
      d.printf("%d. %s", i + 1, save.players[i].name);
      bool manual = (strcmp(save.players[i].token, "MANUAL") == 0);
      d.setTextColor(manual ? TFT_YELLOW : TFT_GREEN, bg);
      d.setCursor(192, y + 2);
      d.print(manual ? "[MAN]" : "[APP]");
    }
    drawScrollbar(45, VIS * 13, save.playerCount, VIS, lobbyScroll);
  }

  drawFooter("Ent:AVVIA  Q:QR  +:Agg  Del:Rim", "Esc:Setup  Opt:Opzioni");
  lastLobbyPlayers = save.playerCount;
}

static void drawAddPlayer() {
  auto& d = gfx();
  d.fillScreen(TFT_BLACK);
  drawHeader("AGGIUNGI GIOC.", COL_HDR_LOBBY, lastBatt);
  d.setTextSize(1);
  d.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(6, 30);
  d.print("Nome (per chi e' senza telefono):");
  d.drawRect(6, 46, 228, 28, TFT_YELLOW);

  String preview = editName + "_";
  setSerifFit(d, preview.c_str(), 216, false);
  d.setTextColor(TFT_GREENYELLOW);
  d.setTextDatum(lgfx::textdatum::middle_left);
  d.drawString(preview.c_str(), 12, 60);
  resetFont(d);

  drawFooter("Ent:Aggiungi  Bksp:Canc  Esc:Ann");
}

static void drawQR() {
  auto& d = gfx();
  d.fillScreen(TFT_BLACK);
  d.fillRect(0, 0, 134, 135, TFT_WHITE);

  if (qrMode == 0) {
    d.qrcode("http://192.168.4.1", 5, 5, 124, 2);
  } else {
    d.qrcode("WIFI:T:nopass;S:Lupus-CardputerADV;;", 11, 11, 111, 3);
  }

  d.setTextSize(1);
  d.setTextColor(TFT_CYAN, TFT_BLACK);
  d.setCursor(138, 10);
  d.print(qrMode == 0 ? "QR 1/2: PAGINA" : "QR 2/2: WI-FI");

  d.setTextColor(TFT_WHITE, TFT_BLACK);
  if (qrMode == 0) {
    d.setCursor(138, 26); d.print("Scansiona DOPO");
    d.setCursor(138, 37); d.print("esserti unito");
    d.setCursor(138, 48); d.print("al Wi-Fi:");
    d.setTextColor(TFT_GREENYELLOW, TFT_BLACK);
    d.setCursor(138, 62); d.print("192.168.4.1");
  } else {
    d.setCursor(138, 26); d.print("Scansiona per");
    d.setCursor(138, 37); d.print("connetterti al");
    d.setCursor(138, 48); d.print("Wi-Fi:");
    d.setTextColor(TFT_GREENYELLOW, TFT_BLACK);
    d.setCursor(138, 62); d.print("Lupus-");
    d.setCursor(138, 72); d.print("CardputerADV");
  }

  if (!save.wifiEnabled) {
    d.setTextColor(TFT_ORANGE, TFT_BLACK);
    d.setCursor(138, 86); d.print("WiFi OFF![Ent]");
  } else if (!save.assigned) {
    d.setTextColor(TFT_CYAN, TFT_BLACK);
    d.setCursor(138, 86); d.printf("Giocatori: %d", (int)save.playerCount);
  }

  d.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(138, 106);
  d.print(qrMode == 0 ? "Tab: QR Wi-Fi" : "Tab: QR Pagina");
  d.setCursor(138, 117);
  d.print("Esc/Q: Chiudi");
  lastQrPlayers = save.playerCount;
}

static void drawGame() {
  auto& d = gfx();
  d.fillScreen(TFT_BLACK);
  if ((int)gameOrder.size() != (int)save.playerCount) buildGameOrder();

  char hdr[28];
  snprintf(hdr, sizeof(hdr), "RUOLI %d/%d", countAliveAll(), (int)save.playerCount);
  drawHeader(hdr, COL_HDR_LIST, lastBatt);

  d.setTextSize(1);
  if (!save.wifiEnabled) {
    d.setTextColor(TFT_ORANGE, COL_HDR_LIST);
    d.setCursor(140, 6);
    d.print("AP:OFF");
  } else {
    int stNum = apRunning ? (int)WiFi.softAPgetStationNum() : 0;
    d.setTextColor(TFT_CYAN, COL_HDR_LIST);
    d.setCursor(150, 6);
    d.printf("W:%d", stNum);
  }

  int total = (int)gameOrder.size();
  const int VIS = 5;
  if (total == 0) {
    d.setTextColor(TFT_DARKGREY, TFT_BLACK);
    d.setCursor(16, 54);
    d.print("Nessun giocatore in partita.");
    drawFooter("Opt:Opzioni  V:Vittoria");
    return;
  }

  if (gameSelIdx >= total) gameSelIdx = total - 1;
  if (gameSelIdx < 0) gameSelIdx = 0;
  if (gameSelIdx < gameScroll) gameScroll = gameSelIdx;
  if (gameSelIdx >= gameScroll + VIS) gameScroll = gameSelIdx - VIS + 1;

  for (int row = 0; row < VIS; ++row) {
    int i = gameScroll + row;
    if (i >= total) break;
    int y = 20 + row * 15;
    int pIdx = gameOrder[i];

    if (row > 0) {
      int prevPIdx = gameOrder[i - 1];
      if (isEveryNightRole(save.players[prevPIdx].roleId) &&
          !isEveryNightRole(save.players[pIdx].roleId)) {
        d.drawFastHLine(1, y - 1, 233, COL_GOLD);
      }
    }
    drawPlayerRow(y, pIdx, i == gameSelIdx);
  }
  drawScrollbar(20, VIS * 15, total, VIS, gameScroll);

  int selPIdx = gameOrder[gameSelIdx];
  uint8_t rId = save.players[selPIdx].roleId;
  uint8_t wMode = getRoleWake(rId);
  d.fillRect(0, 96, 240, 14, COL_INFO_BAR);
  d.setTextColor(wMode == W_EVERY ? TFT_CYAN : COL_GOLD, COL_INFO_BAR);
  d.setCursor(4, 99);
  String line = String(getRoleName(rId)) + "[" + wakeShort(wMode) + "]";
  if (rId == ROLE_STREGA) {
    line += " " + stregaPotionsShort();
  }
  line += ": " + roleOwnersString(rId, true);
  d.print(fitStr(line, 38));

  if (rId == ROLE_STREGA) {
    drawFooter("Ent:Morto R:Ruolo V:Win Q:QR Opt:Opz", ",/:Poz. L:<3 D:Dif C:Cur K:Vel");
  } else {
    drawFooter("Ent:Morto R:Ruolo V:Win Q:QR Opt:Opz", "L:<3 D:Dif C:Cur K:Vel Su/Giu:; .");
  }
}

static void drawConfirmKill() {
  auto& d = gfx();
  d.fillScreen(TFT_BLACK);
  drawHeader("ELIMINAZIONE", COL_HDR_ALERT, lastBatt);
  if (killTargetIdx >= 0 && killTargetIdx < save.playerCount) {
    const Player& p = save.players[killTargetIdx];
    drawRoleIcon(14, 34, p.roleId, TFT_BLACK);
    setSerifFit(d, p.name, 190, false);
    d.setTextColor(TFT_WHITE);
    d.setTextDatum(lgfx::textdatum::middle_left);
    d.drawString(p.name, 36, 41);
    resetFont(d);
    d.setTextSize(1);
    d.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    d.setCursor(14, 62);
    d.printf("Ruolo: %s", getRoleName(p.roleId));
    if (p.roleId == ROLE_CACCIATORE) {
      d.setTextColor(TFT_ORANGE, TFT_BLACK);
      d.setCursor(14, 78);
      d.print("!! CACCIATORE: deve sparare a 1 !!");
    } else {
      d.setTextColor(TFT_YELLOW, TFT_BLACK);
      d.setCursor(14, 78);
      d.print("Segnare questo giocatore come MORTO?");
    }
  }
  drawFooter("Ent/G0: SI, ELIMINA   Esc: ANNULLA");
}

static void drawWinPick() {
  auto& d = gfx();
  d.fillScreen(TFT_BLACK);
  drawHeader("INVIA VITTORIA", COL_HDR_WIN, lastBatt);

  d.setTextSize(1);
  d.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(6, 22);
  d.print("Scegli chi ha vinto (notifica Wi-Fi):");

  static const char* const OPTS[4] = {
      "Vincono i Lupi!",
      "Vince il Villaggio!",
      "Vincono gli Innamorati!",
      "Fine Partita (Altro)"
  };
  static const uint16_t COLS[4] = {TFT_RED, TFT_GREENYELLOW, COL_PINK, COL_GOLD};

  for (int i = 0; i < 4; ++i) {
    int y = 36 + i * 17;
    bool sel = (i == winPickIdx);
    uint16_t bg = sel ? COL_SELECT : TFT_BLACK;
    d.fillRect(6, y, 228, 15, bg);
    d.setTextColor(sel ? TFT_WHITE : COLS[i], bg);
    d.setCursor(12, y + 4);
    d.print(sel ? "> " : "  ");
    d.print(OPTS[i]);
  }
  drawFooter("Ent/G0: INVIA A TUTTI   Esc: Annulla");
}

static void drawGameOver() {
  auto& d = gfx();
  d.fillScreen(TFT_BLACK);
  if ((int)gameOrder.size() != (int)save.playerCount) buildGameOrder();
  drawHeader("FINE PARTITA", save.winner == WIN_WOLVES ? COL_HDR_ALERT : COL_HDR_WIN, lastBatt);

  if (!gameOverShowRoles) {
    const char* wTitle = "PARTITA CONCLUSA";
    uint16_t wCol = COL_GOLD;
    if (save.winner == WIN_LOVERS) {
      wTitle = "VINCONO AMANTI!";
      wCol = COL_PINK;
    } else if (save.winner == WIN_WOLVES) {
      wTitle = "VINCONO I LUPI!";
      wCol = TFT_RED;
    } else if (save.winner == WIN_VILLAGE) {
      wTitle = "VINCE VILLAGGIO!";
      wCol = TFT_GREENYELLOW;
    }
    setSerifFit(d, wTitle, 224, false);
    d.setTextColor(wCol);
    d.setTextDatum(lgfx::textdatum::middle_center);
    d.drawString(wTitle, 120, 41);
    resetFont(d);

    d.setTextSize(1);
    d.setTextColor(save.wifiEnabled ? TFT_CYAN : TFT_ORANGE, TFT_BLACK);
    d.setCursor(12, 62);
    if (save.wifiEnabled) {
      int stNum = apRunning ? (int)WiFi.softAPgetStationNum() : 0;
      d.printf("Notifica attiva su Wi-Fi (%d tel)", stNum);
    } else {
      d.print("Wi-Fi OFF: notifica non inviabile");
    }
    d.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    d.setCursor(12, 77);
    d.printf("Vivi: %d   Lupi vivi: %d", countAliveAll(), countAliveWolves());
    d.setCursor(12, 91);
    d.print("V:Esito  P:Ruoli  R:Mostra  Esc:Lista");
    drawFooter("Ent:Nuova Lobby  Esc:Torna  Opt:Opz");
  } else {
    const int VIS = 5;
    int total = (int)gameOrder.size();
    int maxSc = (total > VIS) ? (total - VIS) : 0;
    if (gameOverScroll > maxSc) gameOverScroll = maxSc;
    for (int row = 0; row < VIS; ++row) {
      int i = gameOverScroll + row;
      if (i >= total) break;
      drawPlayerRow(22 + row * 17, gameOrder[i], false);
    }
    drawScrollbar(22, VIS * 17, total, VIS, gameOverScroll);
    drawFooter("Su/Giu:; .  P:Esito  Ent:Nuova Lobby");
  }
}

static void drawCurrentView() {
  if (screenOff) return;
  if (lastBatt == -2) lastBatt = readBatteryPct();
  lastStations = apRunning ? (int)WiFi.softAPgetStationNum() : 0;
  lastFlashActive = isFlashActive();

  if (!useCanvas) {
    M5Cardputer.Display.startWrite();
  }
  resetFont(gfx());

  if (optOpen) {
    drawOptions();
  } else {
    switch (save.phase) {
      case ST_SETUP:        drawSetup(); break;
      case ST_ADD_ROLE:     drawAddRole(); break;
      case ST_ICON_PICK:    drawIconPick(); break;
      case ST_LOBBY:        drawLobby(); break;
      case ST_ADD_PLAYER:   drawAddPlayer(); break;
      case ST_GAME:         drawGame(); break;
      case ST_CONFIRM_KILL: drawConfirmKill(); break;
      case ST_WIN_PICK:     drawWinPick(); break;
      case ST_QR:           drawQR(); break;
      case ST_GAMEOVER:     drawGameOver(); break;
      case ST_ROLE_PICK:    drawRolePick(); break;
      case ST_ROLE_SHOW:    drawRoleShow(); break;
    }
  }

  if (useCanvas) {
    canvas.pushSprite(0, 0);
  } else {
    M5Cardputer.Display.endWrite();
  }
}

static void wakeScreen() {
  if (!screenOff) return;
  screenOff = false;
  M5Cardputer.Display.wakeup();
  M5Cardputer.Display.setBrightness(pctToRaw(save.brightPct));
  lastActivityMs = millis();
  updateLed();
  drawCurrentView();
}

static void sleepScreen() {
  if (screenOff) return;
  screenOff = true;
  M5Cardputer.Display.setBrightness(0);
  M5Cardputer.Display.sleep();
  updateLed();
}

// ===================== INPUT KEYBOARD HELPERS =====================
static bool hasHidKey(const std::vector<uint8_t>& hid, uint8_t code) {
  for (auto hk : hid) if (hk == code) return true;
  return false;
}

static bool hasChar(const std::vector<char>& word, char ch) {
  for (auto c : word) if (c == ch) return true;
  return false;
}

static bool hasKeyIn(const std::vector<char>& word,
                     const std::vector<uint8_t>& hid,
                     char c1, char c2,
                     uint8_t hid1, uint8_t hid2 = 0) {
  if (M5Cardputer.Keyboard.isKeyPressed(c1) ||
      M5Cardputer.Keyboard.isKeyPressed(c2)) return true;
  for (auto c : word) if (c == c1 || c == c2) return true;
  for (auto hk : hid) if (hk == hid1 || (hid2 != 0 && hk == hid2)) return true;
  return false;
}

// ===================== LOGICA AZIONI =====================
static void openQRView(AppState from) {
  prevPhaseBeforeQR = from;
  qrMode = 0;
  save.phase = ST_QR;
  updateLed();
}

static void openRolePick(AppState from, int preselectRoleId = -1) {
  buildPresentRoles();
  if (presentRoles.empty()) {
    showFlash("Nessun ruolo presente!");
    return;
  }
  prevPhaseBeforeRole = from;
  rolePickIdx = 0;
  rolePickScroll = 0;
  if (preselectRoleId >= 0) {
    for (int i = 0; i < (int)presentRoles.size(); ++i) {
      if ((int)presentRoles[i] == preselectRoleId) {
        rolePickIdx = i;
        break;
      }
    }
  }
  save.phase = ST_ROLE_PICK;
  updateLed();
}

static void toggleLoverAt(int pIdx) {
  if (pIdx < 0 || pIdx >= save.playerCount) return;
  if (save.players[pIdx].lover) {
    save.players[pIdx].lover = 0;
    persistSave();
    showFlash("Rimosso da Innamorati");
  } else {
    if (countLoversAll() >= 2) {
      showFlash("Ci sono gia 2 Innamorati!");
      return;
    }
    save.players[pIdx].lover = 1;
    persistSave();
    showFlash(countLoversAll() == 2 ? "Coppia <3 completata!" : "Innamorato 1/2 segnato");
  }
}

static void toggleGuardMark(int pIdx) {
  if (pIdx < 0 || pIdx >= save.playerCount) return;
  save.guardIdx = (save.guardIdx == pIdx) ? -1 : (int8_t)pIdx;
  persistSave();
  showFlash(save.guardIdx == pIdx ? "Difeso [D] segnato" : "Difesa [D] rimossa");
}

static void toggleHealMark(int pIdx) {
  if (pIdx < 0 || pIdx >= save.playerCount) return;
  save.stregaHealIdx = (save.stregaHealIdx == pIdx) ? -1 : (int8_t)pIdx;
  persistSave();
  showFlash(save.stregaHealIdx == pIdx ? "Cura [C] segnata" : "Cura [C] rimossa");
}

static void togglePoisonMark(int pIdx) {
  if (pIdx < 0 || pIdx >= save.playerCount) return;
  save.stregaPoisonIdx = (save.stregaPoisonIdx == pIdx) ? -1 : (int8_t)pIdx;
  persistSave();
  showFlash(save.stregaPoisonIdx == pIdx ? "Veleno [V] segnato" : "Veleno [V] rimosso");
}

static void adjustOption(int idx, int delta) {
  bool changed = false;
  switch (idx) {
    case OI_BRIGHT: {
      int n = (int)save.brightPct + delta * 10;
      if (n < 10) n = 10;
      if (n > 100) n = 100;
      if (n != save.brightPct) {
        save.brightPct = (int8_t)n;
        M5Cardputer.Display.setBrightness(pctToRaw(save.brightPct));
        changed = true;
      }
      break;
    }
    case OI_VOLUME: {
      int n = (int)save.volPct + delta * 10;
      if (n < 0) n = 0;
      if (n > 100) n = 100;
      if (n != save.volPct) {
        save.volPct = (int8_t)n;
        beep(950, 50);
        changed = true;
      }
      break;
    }
    case OI_TIMEOUT:
      save.timeoutIdx = (uint8_t)(((int)save.timeoutIdx + delta + (int)NUM_TIMEOUTS) % (int)NUM_TIMEOUTS);
      changed = true;
      break;
    case OI_ROT:
      save.displayRot = (uint8_t)(((int)save.displayRot + delta + 4) & 3);
      save.hasSavedRot = 1;
      M5Cardputer.Display.setRotation(save.displayRot);
      M5Cardputer.Display.fillScreen(TFT_BLACK);
      changed = true;
      break;
    case OI_LED:
      save.ledEnabled = save.ledEnabled ? 0 : 1;
      if (save.ledEnabled) {
        setRgbLed(180, 180, 180);
        delay(150);
      }
      updateLed();
      changed = true;
      break;
    case OI_WIFI:
      save.wifiEnabled = save.wifiEnabled ? 0 : 1;
      syncWiFiForPhase();
      changed = true;
      break;
    case OI_DESC:
      save.showDesc = save.showDesc ? 0 : 1;
      changed = true;
      break;
    default:
      break;
  }
  if (changed) persistSave();
}

static void toggleOrConfirmPlayer(int pIdx) {
  if (pIdx < 0 || pIdx >= save.playerCount) return;
  if (save.players[pIdx].alive) {
    killTargetIdx = pIdx;
    save.phase = ST_CONFIRM_KILL;
    updateLed();
  } else {
    save.players[pIdx].alive = 1;
    persistSave();
    showFlash("Rimesso in gioco");
  }
}

static void handleConfirmAction() {
  if (optOpen) {
    AppState basePhase = (save.phase == ST_QR) ? prevPhaseBeforeQR :
                         ((save.phase == ST_ROLE_PICK || save.phase == ST_ROLE_SHOW) ? prevPhaseBeforeRole : (AppState)save.phase);
    if (optIdx == OI_QR) {
      optOpen = false;
      optConfirmAction = -1;
      openQRView(basePhase);
    } else if (optIdx == OI_SHOW_ROLE) {
      optOpen = false;
      optConfirmAction = -1;
      int pre = -1;
      if (basePhase == ST_GAME && gameSelIdx >= 0 && gameSelIdx < (int)gameOrder.size()) {
        pre = (int)save.players[gameOrder[gameSelIdx]].roleId;
      }
      openRolePick(basePhase, pre);
    } else if (optIdx == OI_TO_LOBBY) {
      if (optConfirmAction == OI_TO_LOBBY) {
        optOpen = false;
        optConfirmAction = -1;
        resetToLobbyKeepPlayers();
        syncWiFiForPhase();
      } else {
        optConfirmAction = OI_TO_LOBBY;
      }
    } else if (optIdx == OI_TO_SETUP) {
      if (optConfirmAction == OI_TO_SETUP) {
        optOpen = false;
        optConfirmAction = -1;
        save.phase = ST_SETUP;
        save.assigned = 0;
        save.winner = WIN_NONE;
        save.wifiEnabled = 1;
        syncWiFiForPhase();
        persistSave();
        updateLed();
      } else {
        optConfirmAction = OI_TO_SETUP;
      }
    } else if (optIdx == OI_CLOSE) {
      optOpen = false;
      optConfirmAction = -1;
    } else {
      adjustOption(optIdx, +1);
    }
    return;
  }

  switch (save.phase) {
    case ST_SETUP: {
      int custAddRow = 8 + (int)save.customCount;
      int lobbyRow = custAddRow + 1;
      if (setupIdx == custAddRow) {
        if (save.customCount < MAX_CUSTOM) {
          editName = "";
          addRoleField = 0;
          addRoleWake = W_EVERY;
          addRoleFaction = F_VILLAGE;
          addRoleCount = 1;
          addRoleIcon = 0;
          save.phase = ST_ADD_ROLE;
        } else {
          showFlash("Max 8 ruoli custom raggiunti!");
        }
      } else if (setupIdx == lobbyRow) {
        save.phase = ST_LOBBY;
        save.assigned = 0;
        save.winner = WIN_NONE;
        save.wifiEnabled = 1;
        syncWiFiForPhase();
        persistSave();
        updateLed();
      } else if (setupIdx == 0) {
        save.lupiCount = (save.lupiCount >= 6) ? 0 : (uint8_t)(save.lupiCount + 1);
        persistSave();
      } else if (setupIdx == 1) {
        save.veggenteCount = save.veggenteCount ? 0 : 1;
        persistSave();
      } else if (setupIdx == 2) {
        save.guardiaCount = save.guardiaCount ? 0 : 1;
        persistSave();
      } else if (setupIdx == 3) {
        save.cacciatoreCount = save.cacciatoreCount ? 0 : 1;
        persistSave();
      } else if (setupIdx == 4) {
        save.stregaCount = save.stregaCount ? 0 : 1;
        persistSave();
      } else if (setupIdx == 5) {
        save.bambinaCount = save.bambinaCount ? 0 : 1;
        persistSave();
      } else if (setupIdx == 6) {
        save.cupidoCount = save.cupidoCount ? 0 : 1;
        persistSave();
      } else if (setupIdx == 7) {
        save.gufoCount = save.gufoCount ? 0 : 1;
        persistSave();
      } else if (setupIdx >= 8 && setupIdx < custAddRow) {
        CustomRole& cr = save.customRoles[setupIdx - 8];
        cr.count = (cr.count >= 4) ? 1 : (uint8_t)(cr.count + 1);
        persistSave();
      }
      break;
    }
    case ST_ADD_ROLE: {
      if (addRoleField < 4) {
        if (addRoleField == 0 && editName.length() == 0) {
          showFlash("Scrivi un nome!");
          return;
        }
        addRoleField++;
      } else if (addRoleField == 4) {
        iconPickBackup = addRoleIcon;
        save.phase = ST_ICON_PICK;
      } else {
        editName.trim();
        if (editName.length() == 0) {
          addRoleField = 0;
          showFlash("Scrivi un nome!");
          return;
        }
        if (save.customCount < MAX_CUSTOM) {
          CustomRole& cr = save.customRoles[save.customCount];
          memset(&cr, 0, sizeof(CustomRole));
          strncpy(cr.name, editName.c_str(), NAME_LEN - 1);
          cr.wake = addRoleWake;
          cr.faction = addRoleFaction;
          cr.count = addRoleCount;
          cr.iconIdx = (uint8_t)(addRoleIcon % NUM_CUSTOM_ICONS);
          save.customCount++;
          persistSave();
          showFlash("Ruolo aggiunto!");
        }
        save.phase = ST_SETUP;
      }
      break;
    }
    case ST_ICON_PICK: {
      addRoleField = 5;
      save.phase = ST_ADD_ROLE;
      break;
    }
    case ST_ROLE_PICK: {
      if (rolePickIdx >= 0 && rolePickIdx < (int)presentRoles.size()) {
        roleShowId = presentRoles[rolePickIdx];
        save.phase = ST_ROLE_SHOW;
        updateLed();
      }
      break;
    }
    case ST_ROLE_SHOW: {
      save.phase = prevPhaseBeforeRole;
      updateLed();
      break;
    }
    case ST_LOBBY: {
      int needed = totalConfiguredRoles();
      if (save.playerCount == 0) {
        showFlash("Aggiungi prima i giocatori!");
      } else if (save.playerCount < needed) {
        showFlash("Troppi pochi gioc. per i ruoli!");
      } else if (totalWolvesConfigured() == 0) {
        showFlash("Imposta almeno 1 Lupo!");
      } else {
        assignRolesAndStart();
        beep(1000, 80);
      }
      break;
    }
    case ST_ADD_PLAYER: {
      editName.trim();
      if (editName.length() == 0) {
        showFlash("Scrivi un nome!");
        return;
      }
      if (save.playerCount >= MAX_PLAYERS) {
        showFlash("Lobby piena!");
        save.phase = ST_LOBBY;
        return;
      }
      for (uint8_t i = 0; i < save.playerCount; ++i) {
        if (strcasecmp(save.players[i].name, editName.c_str()) == 0) {
          showFlash("Nome gia presente!");
          return;
        }
      }
      Player& p = save.players[save.playerCount];
      memset(&p, 0, sizeof(Player));
      strncpy(p.name, editName.c_str(), NAME_LEN - 1);
      strncpy(p.token, "MANUAL", TOKEN_LEN - 1);
      p.roleId = ROLE_VILLICO;
      p.alive = 1;
      p.lover = 0;
      save.playerCount++;
      persistSave();
      save.phase = ST_LOBBY;
      showFlash("Giocatore aggiunto!");
      break;
    }
    case ST_QR: {
      if (!save.wifiEnabled) {
        save.wifiEnabled = 1;
        syncWiFiForPhase();
        persistSave();
        showFlash("WiFi AP acceso!");
      } else {
        qrMode = qrMode ? 0 : 1;
      }
      break;
    }
    case ST_GAME: {
      if (gameSelIdx >= 0 && gameSelIdx < (int)gameOrder.size()) {
        toggleOrConfirmPlayer(gameOrder[gameSelIdx]);
      }
      break;
    }
    case ST_CONFIRM_KILL: {
      bool wasHunter = false;
      if (killTargetIdx >= 0 && killTargetIdx < save.playerCount) {
        save.players[killTargetIdx].alive = 0;
        save.lastKillIdx = (int8_t)killTargetIdx;
        wasHunter = (save.players[killTargetIdx].roleId == ROLE_CACCIATORE);
        beep(550, 180);
      }
      if (wasHunter) {
        showFlash("CACCIATORE! Segna il bersaglio", 3500);
      }
      save.phase = ST_GAME;
      persistSave();
      updateLed();
      break;
    }
    case ST_WIN_PICK: {
      static const Winner MAP[4] = {WIN_WOLVES, WIN_VILLAGE, WIN_LOVERS, WIN_OTHER};
      save.winner = MAP[winPickIdx & 3];
      save.phase = ST_GAMEOVER;
      gameOverShowRoles = false;
      gameOverScroll = 0;
      beep(1300, 160);
      persistSave();
      updateLed();
      break;
    }
    case ST_GAMEOVER: {
      resetToLobbyKeepPlayers();
      syncWiFiForPhase();
      break;
    }
    default:
      break;
  }
}

static void adjustSetup(int delta) {
  int custAddRow = 8 + (int)save.customCount;
  if (setupIdx == 0) {
    int n = (int)save.lupiCount + delta;
    if (n < 0) n = 0;
    if (n > 6) n = 6;
    save.lupiCount = (uint8_t)n;
    persistSave();
  } else if (setupIdx == 1) {
    save.veggenteCount = save.veggenteCount ? 0 : 1;
    persistSave();
  } else if (setupIdx == 2) {
    save.guardiaCount = save.guardiaCount ? 0 : 1;
    persistSave();
  } else if (setupIdx == 3) {
    save.cacciatoreCount = save.cacciatoreCount ? 0 : 1;
    persistSave();
  } else if (setupIdx == 4) {
    save.stregaCount = save.stregaCount ? 0 : 1;
    persistSave();
  } else if (setupIdx == 5) {
    save.bambinaCount = save.bambinaCount ? 0 : 1;
    persistSave();
  } else if (setupIdx == 6) {
    save.cupidoCount = save.cupidoCount ? 0 : 1;
    persistSave();
  } else if (setupIdx == 7) {
    save.gufoCount = save.gufoCount ? 0 : 1;
    persistSave();
  } else if (setupIdx >= 8 && setupIdx < custAddRow) {
    CustomRole& cr = save.customRoles[setupIdx - 8];
    int n = (int)cr.count + delta;
    if (n < 1) n = 1;
    if (n > 4) n = 4;
    cr.count = (uint8_t)n;
    persistSave();
  }
}

// ===================== SETUP & LOOP =====================
void setup() {
  auto cfg = M5.config();
  M5Cardputer.begin(cfg, true);

  loadSave();
  M5Cardputer.Display.setRotation(save.displayRot);
  if (!save.hasSavedRot && M5Cardputer.Display.width() < M5Cardputer.Display.height()) {
    save.displayRot = (save.displayRot + 1) & 3;
    M5Cardputer.Display.setRotation(save.displayRot);
  }
  M5Cardputer.Display.setTextWrap(false);
  M5Cardputer.Display.setBrightness(pctToRaw(save.brightPct));

  // Framebuffer in RAM per rendering senza sfarfallio (allocato prima del Wi-Fi)
  canvas.setColorDepth(16);
  useCanvas = (canvas.createSprite(240, 135) != nullptr);
  if (useCanvas) {
    canvas.setTextWrap(false);
  }

  M5Cardputer.Speaker.begin();
  M5Cardputer.Speaker.setVolume(pctToRaw(save.volPct));

  if (save.phase == ST_ADD_ROLE || save.phase == ST_ICON_PICK) save.phase = ST_SETUP;
  if (save.phase == ST_ADD_PLAYER || save.phase == ST_QR) save.phase = save.assigned ? ST_GAME : ST_LOBBY;
  if (save.phase == ST_CONFIRM_KILL || save.phase == ST_WIN_PICK ||
      save.phase == ST_ROLE_PICK || save.phase == ST_ROLE_SHOW) {
    save.phase = save.assigned ? ST_GAME : ST_SETUP;
  }
  if (save.assigned && (save.phase == ST_GAME || save.phase == ST_GAMEOVER)) {
    buildGameOrder();
  }

  lastBatt = readBatteryPct();
  syncWiFiForPhase();
  updateLed();
  drawCurrentView();
  lastActivityMs = millis();
  lastRefreshMs = lastActivityMs;
  lastBattMs = lastActivityMs;
}

void loop() {
  M5Cardputer.update();

  if (apRunning) {
    dnsServer.processNextRequest();
    server.handleClient();
  }

  unsigned long now = millis();

  if (M5Cardputer.BtnA.wasPressed()) {
    if (screenOff) {
      wakeScreen();
      delay(10);
      return;
    }
    lastActivityMs = now;
    handleConfirmAction();
    drawCurrentView();
    delay(10);
    return;
  }

  if (M5Cardputer.Keyboard.isChange()) {
    auto st = M5Cardputer.Keyboard.keysState();
    bool anyPressed = M5Cardputer.Keyboard.isPressed();
    bool isTextInput = !optOpen && ((save.phase == ST_ADD_ROLE && addRoleField == 0) || save.phase == ST_ADD_PLAYER);

    bool curOpt = st.opt;
    bool curEsc = hasHidKey(st.hid_keys, 0x29) || hasChar(st.word, '`') || hasChar(st.word, '~');
    bool curDel = st.del || hasHidKey(st.hid_keys, 0x2A) || hasHidKey(st.hid_keys, 0x4C) ||
                  hasChar(st.word, '\b') || hasChar(st.word, 0x7F);
    bool curUp = hasKeyIn(st.word, st.hid_keys, ';', ':', 0x33, 0x52);
    bool curDown = hasKeyIn(st.word, st.hid_keys, '.', '>', 0x37, 0x51);
    bool curLeft = hasKeyIn(st.word, st.hid_keys, ',', '<', 0x36, 0x50);
    bool curRight = hasKeyIn(st.word, st.hid_keys, '/', '?', 0x38, 0x4F);
    bool curEnter = st.enter;
    bool curTab = st.tab;
    bool curPlus = hasKeyIn(st.word, st.hid_keys, '+', '=', 0x2E, 0x57);
    bool curP = hasKeyIn(st.word, st.hid_keys, 'p', 'P', 0x13, 0x00);
    bool curQ = hasKeyIn(st.word, st.hid_keys, 'q', 'Q', 0x14, 0x00);
    bool curL = hasKeyIn(st.word, st.hid_keys, 'l', 'L', 0x0F, 0x00);
    bool curD = hasKeyIn(st.word, st.hid_keys, 'd', 'D', 0x07, 0x00);
    bool curC = hasKeyIn(st.word, st.hid_keys, 'c', 'C', 0x06, 0x00);
    bool curK = hasKeyIn(st.word, st.hid_keys, 'k', 'K', 0x0E, 0x00);
    bool curV = hasKeyIn(st.word, st.hid_keys, 'v', 'V', 0x19, 0x00);
    bool curR = hasKeyIn(st.word, st.hid_keys, 'r', 'R', 0x15, 0x00);

    if (wakeKeyHeld) {
      if (!anyPressed) wakeKeyHeld = false;
      pOpt = curOpt; pEsc = curEsc; pUp = curUp; pDown = curDown;
      pLeft = curLeft; pRight = curRight; pEnter = curEnter; pTab = curTab;
      pDel = curDel; pPlus = curPlus; pP = curP; pQ = curQ; pL = curL;
      pD = curD; pC = curC; pK = curK; pV = curV; pR = curR;
      delay(5);
      return;
    }

    if (screenOff) {
      pOpt = curOpt; pEsc = curEsc; pUp = curUp; pDown = curDown;
      pLeft = curLeft; pRight = curRight; pEnter = curEnter; pTab = curTab;
      pDel = curDel; pPlus = curPlus; pP = curP; pQ = curQ; pL = curL;
      pD = curD; pC = curC; pK = curK; pV = curV; pR = curR;
      if (anyPressed) {
        wakeScreen();
        wakeKeyHeld = true;
      }
      delay(5);
      return;
    }

    if (anyPressed) lastActivityMs = now;
    bool redraw = false;

    bool cleanOpt = curOpt && !pOpt && !st.fn && !st.ctrl && !st.alt && st.word.empty();
    if (!isTextInput && cleanOpt) {
      optOpen = !optOpen;
      optConfirmAction = -1;
      redraw = true;
    } else if (optOpen) {
      if (curEsc && !pEsc) {
        optOpen = false;
        optConfirmAction = -1;
        redraw = true;
      } else if (curUp && !pUp) {
        optIdx = (optIdx + OI_COUNT - 1) % OI_COUNT;
        optConfirmAction = -1;
        redraw = true;
      } else if (curDown && !pDown) {
        optIdx = (optIdx + 1) % OI_COUNT;
        optConfirmAction = -1;
        redraw = true;
      } else if (curLeft && !pLeft) {
        adjustOption(optIdx, -1);
        redraw = true;
      } else if (curRight && !pRight) {
        adjustOption(optIdx, +1);
        redraw = true;
      } else if (curEnter && !pEnter) {
        handleConfirmAction();
        redraw = true;
      }
    } else if (isTextInput) {
      if (curEsc && !pEsc) {
        save.phase = (save.phase == ST_ADD_ROLE) ? ST_SETUP : ST_LOBBY;
        redraw = true;
      } else if (curEnter && !pEnter) {
        handleConfirmAction();
        redraw = true;
      } else if (curTab && !pTab && save.phase == ST_ADD_ROLE) {
        addRoleField = (addRoleField + 1) % 6;
        redraw = true;
      } else if (curDel && !pDel) {
        if (st.fn) editName = "";
        else if (editName.length() > 0) editName.remove(editName.length() - 1);
        redraw = true;
      } else {
        for (auto c : st.word) {
          if (c >= 32 && c <= 126 && c != '`' && c != '~' && editName.length() < (NAME_LEN - 1)) {
            editName += c;
            redraw = true;
          }
        }
      }
    } else {
      switch (save.phase) {
        case ST_SETUP: {
          int total = setupRowCount();
          if (curUp && !pUp) { setupIdx = (setupIdx + total - 1) % total; redraw = true; }
          else if (curDown && !pDown) { setupIdx = (setupIdx + 1) % total; redraw = true; }
          else if (curLeft && !pLeft) { adjustSetup(-1); redraw = true; }
          else if (curRight && !pRight) { adjustSetup(+1); redraw = true; }
          else if (curDel && !pDel && setupIdx >= 8 && setupIdx < 8 + (int)save.customCount) {
            removeCustomRoleAt(setupIdx - 8);
            showFlash("Ruolo rimosso");
            redraw = true;
          } else if (curEnter && !pEnter) { handleConfirmAction(); redraw = true; }
          break;
        }
        case ST_ADD_ROLE: {
          if (curEsc && !pEsc) { save.phase = ST_SETUP; redraw = true; }
          else if (curTab && !pTab) { addRoleField = (addRoleField + 1) % 6; redraw = true; }
          else if (curUp && !pUp) { addRoleField = (addRoleField + 5) % 6; redraw = true; }
          else if (curDown && !pDown) { addRoleField = (addRoleField + 1) % 6; redraw = true; }
          else if ((curLeft && !pLeft) || (curRight && !pRight)) {
            int dlt = (curRight && !pRight) ? 1 : -1;
            if (addRoleField == 1) addRoleWake = (uint8_t)(((int)addRoleWake + dlt + 3) % 3);
            else if (addRoleField == 2) addRoleFaction = (uint8_t)(((int)addRoleFaction + dlt + 3) % 3);
            else if (addRoleField == 3) {
              int n = (int)addRoleCount + dlt;
              if (n < 1) n = 1;
              if (n > 4) n = 4;
              addRoleCount = (uint8_t)n;
            } else if (addRoleField == 4) {
              addRoleIcon = (uint8_t)(((int)addRoleIcon + dlt + NUM_CUSTOM_ICONS) % NUM_CUSTOM_ICONS);
            }
            redraw = true;
          } else if (curEnter && !pEnter) { handleConfirmAction(); redraw = true; }
          break;
        }
        case ST_ICON_PICK: {
          if (curEsc && !pEsc) {
            addRoleIcon = iconPickBackup;
            save.phase = ST_ADD_ROLE;
            redraw = true;
          } else if (curLeft && !pLeft) {
            addRoleIcon = (uint8_t)(((int)addRoleIcon + NUM_CUSTOM_ICONS - 1) % NUM_CUSTOM_ICONS);
            redraw = true;
          } else if (curRight && !pRight) {
            addRoleIcon = (uint8_t)(((int)addRoleIcon + 1) % NUM_CUSTOM_ICONS);
            redraw = true;
          } else if (curUp && !pUp) {
            addRoleIcon = (uint8_t)(((int)addRoleIcon + NUM_CUSTOM_ICONS - ICON_GRID_COLS) % NUM_CUSTOM_ICONS);
            redraw = true;
          } else if (curDown && !pDown) {
            addRoleIcon = (uint8_t)(((int)addRoleIcon + ICON_GRID_COLS) % NUM_CUSTOM_ICONS);
            redraw = true;
          } else if (curEnter && !pEnter) {
            handleConfirmAction();
            redraw = true;
          }
          break;
        }
        case ST_ROLE_PICK: {
          int total = (int)presentRoles.size();
          if ((curEsc && !pEsc) || (curR && !pR)) {
            save.phase = prevPhaseBeforeRole;
            updateLed();
            redraw = true;
          } else if (curUp && !pUp && total > 0) {
            rolePickIdx = (rolePickIdx + total - 1) % total;
            redraw = true;
          } else if (curDown && !pDown && total > 0) {
            rolePickIdx = (rolePickIdx + 1) % total;
            redraw = true;
          } else if (curEnter && !pEnter) {
            handleConfirmAction();
            redraw = true;
          }
          break;
        }
        case ST_ROLE_SHOW: {
          if ((curEsc && !pEsc) || (curEnter && !pEnter) || (curR && !pR)) {
            save.phase = prevPhaseBeforeRole;
            updateLed();
            redraw = true;
          }
          break;
        }
        case ST_LOBBY: {
          if (curEsc && !pEsc) {
            save.phase = ST_SETUP;
            syncWiFiForPhase();
            persistSave();
            updateLed();
            redraw = true;
          } else if (curQ && !pQ) {
            openQRView(ST_LOBBY);
            redraw = true;
          } else if (curUp && !pUp && save.playerCount > 0) {
            lobbyIdx = (lobbyIdx + save.playerCount - 1) % save.playerCount;
            redraw = true;
          } else if (curDown && !pDown && save.playerCount > 0) {
            lobbyIdx = (lobbyIdx + 1) % save.playerCount;
            redraw = true;
          } else if (curPlus && !pPlus) {
            if (save.playerCount < MAX_PLAYERS) {
              editName = "";
              save.phase = ST_ADD_PLAYER;
            } else {
              showFlash("Max 20 giocatori!");
            }
            redraw = true;
          } else if (curDel && !pDel && save.playerCount > 0) {
            removePlayerAt(lobbyIdx);
            showFlash("Giocatore rimosso");
            redraw = true;
          } else if (curEnter && !pEnter) { handleConfirmAction(); redraw = true; }
          break;
        }
        case ST_QR: {
          if ((curEsc && !pEsc) || (curQ && !pQ)) {
            save.phase = prevPhaseBeforeQR;
            updateLed();
            redraw = true;
          } else if ((curTab && !pTab) || (curLeft && !pLeft) || (curRight && !pRight)) {
            qrMode = qrMode ? 0 : 1;
            redraw = true;
          } else if (curEnter && !pEnter) {
            handleConfirmAction();
            redraw = true;
          }
          break;
        }
        case ST_GAME: {
          int total = (int)gameOrder.size();
          int selPIdx = (total > 0 && gameSelIdx >= 0 && gameSelIdx < total) ? gameOrder[gameSelIdx] : -1;
          if (curUp && !pUp && total > 0) {
            gameSelIdx = (gameSelIdx + total - 1) % total;
            redraw = true;
          } else if (curDown && !pDown && total > 0) {
            gameSelIdx = (gameSelIdx + 1) % total;
            redraw = true;
          } else if (curV && !pV) {
            winPickIdx = 0;
            save.phase = ST_WIN_PICK;
            updateLed();
            redraw = true;
          } else if (curQ && !pQ) {
            openQRView(ST_GAME);
            redraw = true;
          } else if (curR && !pR) {
            openRolePick(ST_GAME, selPIdx >= 0 ? (int)save.players[selPIdx].roleId : -1);
            redraw = true;
          } else if (curL && !pL && selPIdx >= 0) {
            toggleLoverAt(selPIdx);
            redraw = true;
          } else if (curD && !pD && selPIdx >= 0) {
            toggleGuardMark(selPIdx);
            redraw = true;
          } else if (curC && !pC && selPIdx >= 0) {
            toggleHealMark(selPIdx);
            redraw = true;
          } else if (curK && !pK && selPIdx >= 0) {
            togglePoisonMark(selPIdx);
            redraw = true;
          } else if (curLeft && !pLeft && selPIdx >= 0 && save.players[selPIdx].roleId == ROLE_STREGA) {
            save.stregaCuraUsed = save.stregaCuraUsed ? 0 : 1;
            persistSave();
            showFlash(save.stregaCuraUsed ? "Strega: Cura USATA" : "Strega: Cura OK");
            redraw = true;
          } else if (curRight && !pRight && selPIdx >= 0 && save.players[selPIdx].roleId == ROLE_STREGA) {
            save.stregaVelenoUsed = save.stregaVelenoUsed ? 0 : 1;
            persistSave();
            showFlash(save.stregaVelenoUsed ? "Strega: Veleno USATO" : "Strega: Veleno OK");
            redraw = true;
          } else if (curEnter && !pEnter) {
            handleConfirmAction();
            redraw = true;
          }
          break;
        }
        case ST_CONFIRM_KILL: {
          if (curEsc && !pEsc) {
            save.phase = ST_GAME;
            updateLed();
            redraw = true;
          } else if (curEnter && !pEnter) {
            handleConfirmAction();
            redraw = true;
          }
          break;
        }
        case ST_WIN_PICK: {
          if (curEsc && !pEsc) {
            save.phase = ST_GAME;
            updateLed();
            redraw = true;
          } else if (curUp && !pUp) {
            winPickIdx = (winPickIdx + 3) % 4;
            redraw = true;
          } else if (curDown && !pDown) {
            winPickIdx = (winPickIdx + 1) % 4;
            redraw = true;
          } else if (curEnter && !pEnter) {
            handleConfirmAction();
            redraw = true;
          }
          break;
        }
        case ST_GAMEOVER: {
          if (curP && !pP) { gameOverShowRoles = !gameOverShowRoles; redraw = true; }
          else if (curR && !pR) {
            openRolePick(ST_GAMEOVER, -1);
            redraw = true;
          } else if (curV && !pV) {
            winPickIdx = 0;
            save.phase = ST_WIN_PICK;
            updateLed();
            redraw = true;
          } else if (curEsc && !pEsc) {
            save.winner = WIN_NONE;
            save.phase = ST_GAME;
            persistSave();
            updateLed();
            redraw = true;
          } else if (curUp && !pUp && gameOverShowRoles && gameOverScroll > 0) {
            gameOverScroll--;
            redraw = true;
          } else if (curDown && !pDown && gameOverShowRoles && gameOverScroll + 5 < (int)gameOrder.size()) {
            gameOverScroll++;
            redraw = true;
          } else if (curEnter && !pEnter) {
            handleConfirmAction();
            redraw = true;
          }
          break;
        }
        default:
          break;
      }
    }

    pOpt = curOpt; pEsc = curEsc; pUp = curUp; pDown = curDown;
    pLeft = curLeft; pRight = curRight; pEnter = curEnter; pTab = curTab;
    pDel = curDel; pPlus = curPlus; pP = curP; pQ = curQ; pL = curL;
    pD = curD; pC = curC; pK = curK; pV = curV; pR = curR;

    if (redraw) drawCurrentView();
  }

  uint32_t toutMs = SCREEN_TIMEOUTS[save.timeoutIdx].ms;
  if (!screenOff && toutMs > 0 && (now - lastActivityMs >= toutMs)) {
    sleepScreen();
  }

  if (!screenOff) {
    bool needRefresh = false;

    if (lastFlashActive && !isFlashActive()) {
      flashMsg = "";
      if (save.phase != ST_ROLE_SHOW) needRefresh = true;
    }

    if (now - lastRefreshMs >= STATUS_CHECK_MS) {
      lastRefreshMs = now;
      if (!optOpen && save.phase == ST_LOBBY && save.playerCount != lastLobbyPlayers) {
        needRefresh = true;
      }
      if (!optOpen && save.phase == ST_QR && !save.assigned && save.playerCount != lastQrPlayers) {
        needRefresh = true;
      }
      int st = apRunning ? (int)WiFi.softAPgetStationNum() : 0;
      if (!optOpen &&
          (save.phase == ST_LOBBY || save.phase == ST_GAME || save.phase == ST_GAMEOVER) &&
          st != lastStations) {
        needRefresh = true;
      }
    }

    if (now - lastBattMs >= BATT_CHECK_MS) {
      lastBattMs = now;
      if (pollBattery() && (optOpen || (save.phase != ST_QR && save.phase != ST_ROLE_SHOW))) {
        needRefresh = true;
      }
    }

    if (needRefresh) {
      drawCurrentView();
    }
  }

  delay(5);
}
