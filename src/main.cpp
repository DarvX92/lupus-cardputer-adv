#include <M5Cardputer.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <esp_system.h>
#include <vector>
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
static constexpr uint16_t SAVE_VERSION = 5;
static constexpr int DEFAULT_DAY_TIMER_SEC = 180;

// Colori RGB565
static constexpr uint16_t COL_HDR_SETUP = 0x096B;
static constexpr uint16_t COL_HDR_LOBBY = 0x03E8;
static constexpr uint16_t COL_HDR_NIGHT = 0x10B2;
static constexpr uint16_t COL_HDR_DAY   = 0x6280;
static constexpr uint16_t COL_HDR_ALERT = 0x8800;
static constexpr uint16_t COL_SELECT    = 0x1B8F;
static constexpr uint16_t COL_INFO_BAR  = 0x10A2;
static constexpr uint16_t COL_GOLD      = 0xFEA0;
static constexpr uint16_t COL_PINK      = 0xF8B2;
static constexpr uint16_t COL_SKY       = 0x867F;
static constexpr uint16_t COL_CORK      = 0xCA00;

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
  ROLE_SINDACO = 8,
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
  ST_NIGHT,
  ST_DAY,
  ST_CONFIRM_KILL,
  ST_PLAYERS,
  ST_QR,
  ST_GAMEOVER
};

enum Winner : uint8_t {
  WIN_NONE = 0,
  WIN_VILLAGE = 1,
  WIN_WOLVES = 2,
  WIN_LOVERS = 3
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
  OI_PLAYERS,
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
    {"Stella",  "c_star"},
    {"Cuore",   "c_heart"},
    {"Teschio", "c_skull"},
    {"Luna",    "c_moon"},
    {"Corona",  "c_crown"},
    {"Spada",   "c_sword"},
    {"Fulmine", "c_bolt"},
    {"Fiamma",  "c_flame"},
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
  uint8_t mayor;
};

struct NightStep {
  uint8_t roleId;
  uint8_t isPrep; // 1 = chiamata di preparazione/ricognizione Notte 1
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
  uint8_t sindacoCount;
  uint8_t stregaCuraUsed;
  uint8_t stregaVelenoUsed;
  uint8_t customCount;
  uint8_t playerCount;

  uint16_t nightNum;
  uint16_t dayNum;

  uint32_t nightCheckedMask;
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

bool apRunning = false;
bool optOpen = false;
int optIdx = 0;
int optScroll = 0;
int optConfirmAction = -1;
AppState prevPhaseBeforePlayers = ST_NIGHT;
AppState prevPhaseBeforeKill = ST_DAY;
AppState prevPhaseBeforeQR = ST_LOBBY;

// Cursori UI
int setupIdx = 0;
int setupScroll = 0;
int lobbyIdx = 0;
int lobbyScroll = 0;
int nightSelIdx = 0;
int nightSelScroll = 0;
int daySelIdx = 0;
int dayScroll = 0;
int killTargetIdx = -1;
int playersIdx = 0;
int playersScroll = 0;
int gameOverScroll = 0;
bool gameOverShowRoles = false;
uint8_t qrMode = 0;

// Inserimento nuovo ruolo custom
String editName = "";
uint8_t addRoleField = 0;
uint8_t addRoleWake = W_EVERY;
uint8_t addRoleFaction = F_VILLAGE;
uint8_t addRoleCount = 1;
uint8_t addRoleIcon = 0;

// Scaletta dinamica notturna
std::vector<NightStep> nightSteps;

// Timer giorno
int dayTimerSec = DEFAULT_DAY_TIMER_SEC;
bool dayTimerRunning = false;
unsigned long lastTimerTickMs = 0;

// Schermo / batteria / Wi-Fi
bool screenOff = false;
unsigned long lastActivityMs = 0;
unsigned long lastRefreshMs = 0;
int lastBatt = -2;
int lastStations = -1;
uint8_t lastQrPlayers = 255;
String flashMsg = "";
unsigned long flashMsgUntilMs = 0;

// Stato tasti per edge-detection
bool pOpt = false, pEsc = false, pUp = false, pDown = false;
bool pLeft = false, pRight = false, pEnter = false, pTab = false;
bool pDel = false, pPlus = false, pR = false, pP = false, pQ = false, pL = false, pS = false;
bool wakeKeyHeld = false;

// ===================== HTML CAPTIVE PORTAL =====================
static const char INDEX_HTML[] PROGMEM = R"rawliteral(<!DOCTYPE html>
<html lang="it">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<title>Lupus in Fabula</title>
<style>
*{box-sizing:border-box;margin:0;padding:0;font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif}
body{background:#0b1120;color:#f1f5f9;min-height:100vh;display:flex;align-items:center;justify-content:center;padding:16px}
.card{width:100%;max-width:390px;background:#162033;border:1px solid #2b3a55;border-radius:18px;padding:24px 20px;text-align:center;box-shadow:0 12px 32px rgba(0,0,0,.45)}
h1{font-size:1.55rem;letter-spacing:.5px;margin-bottom:6px;color:#f8fafc}
.sub{font-size:.9rem;color:#94a3b8;margin-bottom:18px}
input{width:100%;padding:13px 14px;font-size:1.05rem;border-radius:12px;border:1px solid #3b4d6e;background:#0f172a;color:#fff;margin-bottom:14px;text-align:center}
input:focus{outline:none;border-color:#38bdf8}
button{width:100%;padding:13px;font-size:1rem;font-weight:700;border:none;border-radius:12px;background:#2563eb;color:#fff;cursor:pointer;margin-top:6px}
button.sec{background:#334155;color:#e2e8f0;font-weight:600;margin-top:10px}
.icon{width:104px;height:104px;margin:8px auto 14px;display:flex;align-items:center;justify-content:center;border-radius:50%;background:#0f172a;border:2px solid #334155}
.role-name{font-size:1.7rem;font-weight:800;margin:6px 0}
.badge{display:inline-block;padding:4px 12px;border-radius:999px;font-size:.78rem;font-weight:700;letter-spacing:.6px;margin-bottom:12px}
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
    <div class="tip">Carta salvata su questo telefono!<br>Ora puoi scollegarti dal Wi-Fi per riavere Internet (tieni aperta questa scheda o fai uno screenshot).</div>
    <p class="note" id="offline-note"></p>
  </div>

  <div id="v-over" class="hide">
    <h1>Partita conclusa</h1>
    <div class="role-name" id="over-winner"></div>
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
  sindaco: '<svg viewBox="0 0 64 64" width="66" height="66"><polygon points="8,46 12,18 24,32 32,12 40,32 52,18 56,46" fill="#facc15" stroke="#fef08a" stroke-width="2"/><rect x="8" y="46" width="48" height="9" rx="2" fill="#eab308"/></svg>',
  villico: '<svg viewBox="0 0 64 64" width="66" height="66"><polygon points="8,32 32,10 56,32" fill="#22c55e"/><rect x="15" y="31" width="34" height="25" rx="2" fill="#16a34a"/><rect x="27" y="41" width="10" height="15" fill="#052e16"/></svg>',
  c_star: '<svg viewBox="0 0 64 64" width="66" height="66"><polygon points="32,6 39,24 58,25 43,38 48,57 32,46 16,57 21,38 6,25 25,24" fill="#eab308" stroke="#fef08a" stroke-width="2"/></svg>',
  c_heart: '<svg viewBox="0 0 64 64" width="66" height="66"><path d="M32 56 C18 44 8 34 8 22 C8 13 15 7 23 7 C28 7 31 10 32 13 C33 10 36 7 41 7 C49 7 56 13 56 22 C56 34 46 44 32 56 Z" fill="#f43f5e" stroke="#fecdd3" stroke-width="2"/></svg>',
  c_skull: '<svg viewBox="0 0 64 64" width="66" height="66"><circle cx="32" cy="26" r="18" fill="#f1f5f9"/><rect x="20" y="38" width="24" height="16" rx="4" fill="#f1f5f9"/><circle cx="24" cy="26" r="5" fill="#0f172a"/><circle cx="40" cy="26" r="5" fill="#0f172a"/><line x1="27" y1="45" x2="27" y2="54" stroke="#0f172a" stroke-width="3"/><line x1="37" y1="45" x2="37" y2="54" stroke="#0f172a" stroke-width="3"/></svg>',
  c_moon: '<svg viewBox="0 0 64 64" width="66" height="66"><path d="M40 10 A22 22 0 1 0 54 44 A18 18 0 1 1 40 10 Z" fill="#7dd3fc" stroke="#e0f2fe" stroke-width="2"/></svg>',
  c_crown: '<svg viewBox="0 0 64 64" width="66" height="66"><polygon points="8,48 12,18 24,32 32,12 40,32 52,18 56,48" fill="#facc15" stroke="#fef08a" stroke-width="2"/><rect x="8" y="48" width="48" height="8" rx="2" fill="#eab308"/></svg>',
  c_sword: '<svg viewBox="0 0 64 64" width="66" height="66"><polygon points="50,8 56,14 26,44 20,38" fill="#e2e8f0"/><line x1="14" y1="32" x2="32" y2="50" stroke="#f59e0b" stroke-width="6" stroke-linecap="round"/><line x1="22" y1="42" x2="10" y2="54" stroke="#b45309" stroke-width="6" stroke-linecap="round"/></svg>',
  c_bolt: '<svg viewBox="0 0 64 64" width="66" height="66"><polygon points="36,4 12,36 30,36 26,60 52,26 34,26" fill="#facc15" stroke="#fef9c3" stroke-width="2"/></svg>',
  c_flame: '<svg viewBox="0 0 64 64" width="66" height="66"><path d="M32 6 C46 22 52 30 52 40 C52 51 43 58 32 58 C21 58 12 51 12 40 C12 29 22 21 32 6 Z" fill="#f97316"/><path d="M32 24 C40 33 42 38 42 44 C42 50 37 54 32 54 C27 54 22 50 22 44 C22 37 27 32 32 24 Z" fill="#fde047"/></svg>'
};

var pollTimer = null;
var covered = false;

function $(id){ return document.getElementById(id); }
function showView(id){
  ['v-join','v-wait','v-role','v-over'].forEach(function(v){
    $(v).classList.toggle('hide', v !== id);
  });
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
  $('role-player').textContent = d.name;
  $('role-icon').innerHTML = ICONS[d.icon] || ICONS.c_star;
  $('role-title').textContent = d.role;
  var b = $('role-badge');
  b.className = 'badge ' + (d.faction === 1 ? 'b-lup' : (d.faction === 2 ? 'b-neu' : 'b-vil'));
  b.textContent = d.faction === 1 ? 'FAZIONE LUPI' : (d.faction === 2 ? 'NEUTRO' : 'FAZIONE VILLAGGIO');
  var descEl = $('role-desc');
  descEl.textContent = d.desc || '';
  descEl.classList.toggle('hide', !d.desc);
  $('offline-note').textContent = offline ? 'Modalita offline: stai vedendo la carta salvata.' : '';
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
        stopPoll();
        showView('v-join');
        return;
      }
      var oldGid = '';
      try { oldGid = localStorage.getItem('lupus_gid') || ''; } catch(e){}
      if(oldGid && String(d.gid) !== oldGid){
        clearSession();
        stopPoll();
        showView('v-join');
        return;
      }
      saveSession(tok, d.gid);
      if(d.phase === 'LOBBY'){
        clearRoleCache();
        $('wait-player').textContent = 'Ciao, ' + d.name;
        $('wait-count').textContent = 'Giocatori collegati: ' + d.total;
        showView('v-wait');
        schedulePoll(3000);
      } else if(d.phase === 'GAME'){
        stopPoll();
        saveRoleCache(d);
        renderRole(d, false);
      } else if(d.phase === 'GAMEOVER'){
        stopPoll();
        clearRoleCache();
        var wTxt = d.winner === 1 ? 'Vince il Villaggio!' : (d.winner === 3 ? 'Vincono gli Innamorati!' : 'Vincono i Lupi!');
        $('over-winner').textContent = wTxt;
        $('over-role').textContent = 'Il tuo ruolo era: ' + d.role;
        showView('v-over');
      }
    })
    .catch(function(){
      var cached = getRoleCache();
      if(cached){
        stopPoll();
        renderRole(cached, true);
      } else {
        schedulePoll(4000);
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
  $('inp-name').value = '';
  showView('v-join');
};

$('btn-toggle').onclick = function(){
  covered = !covered;
  $('role-body').classList.toggle('hide', covered);
  $('role-cover').classList.toggle('hide', !covered);
  $('btn-toggle').textContent = covered ? 'Mostra carta' : 'Nascondi carta';
};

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
  save.sindacoCount = 0;
  save.stregaCuraUsed = 0;
  save.stregaVelenoUsed = 0;
  save.customCount = 0;
  save.playerCount = 0;

  save.nightNum = 1;
  save.dayNum = 1;
  save.nightCheckedMask = 0;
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
        if (save.sindacoCount > 1) save.sindacoCount = 0;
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
  if (p == ST_PLAYERS) p = prevPhaseBeforePlayers;
  else if (p == ST_QR) p = prevPhaseBeforeQR;

  switch (p) {
    case ST_LOBBY:        setRgbLed(0, 120, 0);   break;
    case ST_NIGHT:        setRgbLed(0, 0, 140);   break;
    case ST_CONFIRM_KILL: setRgbLed(160, 0, 0);   break;
    case ST_DAY:          setRgbLed(130, 100, 0); break;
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
    case ROLE_SINDACO:    return "Sindaco";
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
    case ROLE_SINDACO:    return "sindaco";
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
    case ROLE_SINDACO:    return F_VILLAGE;
    default:
      if (isCustomRole(id)) return save.customRoles[id - ROLE_CUSTOM_BASE].faction;
      return F_VILLAGE;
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
    case ROLE_SINDACO:
      return "In caso di pareggio nelle votazioni del villaggio, il tuo voto decide lo spareggio.";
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
          save.cupidoCount + save.sindacoCount;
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

static int countAliveRole(uint8_t roleId) {
  int c = 0;
  for (uint8_t i = 0; i < save.playerCount; ++i) {
    if (save.players[i].alive && save.players[i].roleId == roleId) c++;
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

static Winner checkWinner() {
  if (save.playerCount == 0 || !save.assigned) return WIN_NONE;
  int aliveAll = countAliveAll();
  if (aliveAll == 2) {
    int aliveLovers = 0;
    for (uint8_t i = 0; i < save.playerCount; ++i) {
      if (save.players[i].alive && save.players[i].lover) aliveLovers++;
    }
    if (aliveLovers == 2) return WIN_LOVERS;
  }
  int wolves = countAliveWolves();
  int others = aliveAll - wolves;
  if (wolves == 0) return WIN_VILLAGE;
  if (wolves >= others) return WIN_WOLVES;
  return WIN_NONE;
}

static void addStepIfUnique(uint8_t roleId, uint8_t isPrep) {
  for (const auto& s : nightSteps) {
    if (s.roleId == roleId && s.isPrep == isPrep) return;
  }
  if (nightSteps.size() < 30) {
    nightSteps.push_back({roleId, isPrep});
  }
}

static void buildNightSteps() {
  nightSteps.clear();

  // Notte 1: fase di preparazione/ricognizione ruoli (cosi il Master mappa tutti)
  if (save.nightNum == 1) {
    if (save.cupidoCount > 0)    addStepIfUnique(ROLE_CUPIDO, 1);
    if (save.guardiaCount > 0)   addStepIfUnique(ROLE_GUARDIA, 1);
    if (save.lupiCount > 0)      addStepIfUnique(ROLE_LUPO, 1);
    if (save.veggenteCount > 0)  addStepIfUnique(ROLE_VEGGENTE, 1);
    if (save.stregaCount > 0)    addStepIfUnique(ROLE_STREGA, 1);
    if (save.bambinaCount > 0)   addStepIfUnique(ROLE_BAMBINA, 1);
    if (save.cacciatoreCount > 0)addStepIfUnique(ROLE_CACCIATORE, 1);
    if (save.sindacoCount > 0)   addStepIfUnique(ROLE_SINDACO, 1);
    for (uint8_t i = 0; i < save.customCount; ++i) {
      addStepIfUnique((uint8_t)(ROLE_CUSTOM_BASE + i), 1);
    }
  }

  // Azioni notturne standard
  if (save.cupidoCount > 0 && save.nightNum == 1) addStepIfUnique(ROLE_CUPIDO, 0);
  if (save.guardiaCount > 0)  addStepIfUnique(ROLE_GUARDIA, 0);
  if (save.lupiCount > 0)     addStepIfUnique(ROLE_LUPO, 0);
  if (save.veggenteCount > 0) addStepIfUnique(ROLE_VEGGENTE, 0);
  if (save.stregaCount > 0)   addStepIfUnique(ROLE_STREGA, 0);
  for (uint8_t i = 0; i < save.customCount; ++i) {
    uint8_t w = save.customRoles[i].wake;
    if (w == W_EVERY || (w == W_NIGHT1 && save.nightNum == 1)) {
      addStepIfUnique((uint8_t)(ROLE_CUSTOM_BASE + i), 0);
    }
  }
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

static void enterDay() {
  Winner w = checkWinner();
  if (w != WIN_NONE) {
    save.winner = w;
    save.phase = ST_GAMEOVER;
    gameOverShowRoles = false;
    gameOverScroll = 0;
    beep(1300, 140);
    persistSave();
    updateLed();
    return;
  }
  save.phase = ST_DAY;
  daySelIdx = 0;
  dayScroll = 0;
  dayTimerSec = DEFAULT_DAY_TIMER_SEC;
  dayTimerRunning = false;
  lastTimerTickMs = millis();
  persistSave();
  updateLed();
}

static void enterNight() {
  save.phase = ST_NIGHT;
  save.nightCheckedMask = 0;
  save.guardIdx = -1;
  save.stregaHealIdx = -1;
  save.stregaPoisonIdx = -1;
  nightSelIdx = 0;
  nightSelScroll = 0;
  buildNightSteps();
  if (nightSteps.empty()) {
    enterDay();
    return;
  }
  persistSave();
  updateLed();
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
  for (int i = 0; i < save.sindacoCount; ++i) deck.push_back(ROLE_SINDACO);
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
    save.players[i].mayor = 0;
  }

  save.assigned = 1;
  save.winner = WIN_NONE;
  save.nightNum = 1;
  save.dayNum = 1;
  save.stregaCuraUsed = 0;
  save.stregaVelenoUsed = 0;
  save.lastKillIdx = -1;
  enterNight();
}

static void resetToLobbyKeepPlayers() {
  save.phase = ST_LOBBY;
  save.assigned = 0;
  save.winner = WIN_NONE;
  save.wifiEnabled = 1;
  save.nightNum = 1;
  save.dayNum = 1;
  save.stregaCuraUsed = 0;
  save.stregaVelenoUsed = 0;
  save.nightCheckedMask = 0;
  save.lastKillIdx = -1;
  save.guardIdx = -1;
  save.stregaHealIdx = -1;
  save.stregaPoisonIdx = -1;
  for (uint8_t i = 0; i < save.playerCount; ++i) {
    save.players[i].alive = 1;
    save.players[i].lover = 0;
    save.players[i].mayor = 0;
  }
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
  p.mayor = 0;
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
  if (save.phase == ST_SETUP || save.phase == ST_ADD_ROLE || !save.wifiEnabled) {
    stopWiFiAP();
  } else {
    startWiFiAP();
  }
}

// ===================== GRAFICA & ICONE =====================
static int readBatteryPct() {
  int b = M5.Power.getBatteryLevel();
  if (b > 100) b = 100;
  if (b < 0) return -1;
  return b;
}

static void drawCustomIconByIdx(int x, int y, uint8_t iconIdx, uint16_t bg) {
  auto& d = M5Cardputer.Display;
  switch (iconIdx % NUM_CUSTOM_ICONS) {
    case 0:
      d.fillTriangle(x + 7, y + 0, x + 2, y + 9, x + 12, y + 9, TFT_YELLOW);
      d.fillTriangle(x + 7, y + 13, x + 2, y + 4, x + 12, y + 4, TFT_YELLOW);
      break;
    case 1:
      d.fillCircle(x + 4, y + 5, 3, COL_PINK);
      d.fillCircle(x + 10, y + 5, 3, COL_PINK);
      d.fillTriangle(x + 1, y + 6, x + 13, y + 6, x + 7, y + 13, COL_PINK);
      break;
    case 2:
      d.fillCircle(x + 7, y + 5, 4, TFT_WHITE);
      d.fillRect(x + 4, y + 9, 6, 3, TFT_WHITE);
      d.fillRect(x + 4, y + 4, 2, 2, TFT_BLACK);
      d.fillRect(x + 8, y + 4, 2, 2, TFT_BLACK);
      d.drawFastVLine(x + 6, y + 10, 2, TFT_BLACK);
      d.drawFastVLine(x + 8, y + 10, 2, TFT_BLACK);
      break;
    case 3:
      d.fillCircle(x + 7, y + 7, 5, COL_SKY);
      d.fillCircle(x + 9, y + 5, 4, bg);
      break;
    case 4:
      d.fillRect(x + 2, y + 9, 10, 3, COL_GOLD);
      d.fillTriangle(x + 2, y + 9, x + 2, y + 4, x + 5, y + 9, COL_GOLD);
      d.fillTriangle(x + 5, y + 9, x + 7, y + 2, x + 9, y + 9, COL_GOLD);
      d.fillTriangle(x + 9, y + 9, x + 12, y + 4, x + 12, y + 9, COL_GOLD);
      break;
    case 5:
      d.drawLine(x + 11, y + 1, x + 3, y + 9, TFT_LIGHTGREY);
      d.drawLine(x + 12, y + 2, x + 4, y + 10, TFT_WHITE);
      d.drawLine(x + 2, y + 7, x + 7, y + 12, TFT_ORANGE);
      d.drawLine(x + 4, y + 10, x + 2, y + 12, TFT_ORANGE);
      break;
    case 6:
      d.fillTriangle(x + 8, y + 0, x + 2, y + 7, x + 7, y + 7, TFT_YELLOW);
      d.fillTriangle(x + 6, y + 6, x + 12, y + 6, x + 5, y + 13, TFT_YELLOW);
      break;
    case 7:
    default:
      d.fillCircle(x + 7, y + 9, 4, TFT_ORANGE);
      d.fillTriangle(x + 3, y + 8, x + 11, y + 8, x + 7, y + 1, TFT_ORANGE);
      d.fillCircle(x + 7, y + 10, 2, TFT_YELLOW);
      break;
  }
}

static void drawRoleIcon(int x, int y, uint8_t roleId, uint16_t bg = TFT_BLACK) {
  auto& d = M5Cardputer.Display;
  switch (roleId) {
    case ROLE_LUPO:
      d.fillTriangle(x + 1, y + 0, x + 5, y + 5, x + 1, y + 7, TFT_RED);
      d.fillTriangle(x + 12, y + 0, x + 8, y + 5, x + 12, y + 7, TFT_RED);
      d.fillRect(x + 2, y + 5, 10, 6, TFT_RED);
      d.fillTriangle(x + 2, y + 11, x + 11, y + 11, x + 7, y + 13, TFT_RED);
      d.fillRect(x + 4, y + 7, 2, 2, TFT_YELLOW);
      d.fillRect(x + 8, y + 7, 2, 2, TFT_YELLOW);
      break;
    case ROLE_VEGGENTE:
      d.fillCircle(x + 7, y + 6, 5, TFT_CYAN);
      d.fillRect(x + 5, y + 3, 2, 2, TFT_WHITE);
      d.fillRect(x + 3, y + 11, 8, 2, TFT_LIGHTGREY);
      break;
    case ROLE_GUARDIA:
      d.fillRect(x + 2, y + 1, 10, 7, TFT_BLUE);
      d.fillTriangle(x + 2, y + 8, x + 11, y + 8, x + 7, y + 13, TFT_BLUE);
      d.drawFastVLine(x + 7, y + 3, 8, TFT_WHITE);
      d.drawFastHLine(x + 4, y + 6, 7, TFT_WHITE);
      break;
    case ROLE_CACCIATORE:
      d.drawCircle(x + 7, y + 7, 5, TFT_ORANGE);
      d.drawFastVLine(x + 7, y + 0, 14, TFT_ORANGE);
      d.drawFastHLine(x + 0, y + 7, 14, TFT_ORANGE);
      d.fillRect(x + 6, y + 6, 2, 2, TFT_WHITE);
      break;
    case ROLE_STREGA:
      d.fillRect(x + 5, y + 1, 4, 2, COL_CORK);
      d.fillRect(x + 6, y + 3, 2, 2, TFT_LIGHTGREY);
      d.fillCircle(x + 7, y + 9, 4, TFT_MAGENTA);
      d.fillRect(x + 5, y + 8, 2, 2, TFT_WHITE);
      break;
    case ROLE_BAMBINA:
      d.fillTriangle(x + 1, y + 3, x + 7, y + 7, x + 1, y + 11, COL_PINK);
      d.fillTriangle(x + 13, y + 3, x + 7, y + 7, x + 13, y + 11, COL_PINK);
      d.fillCircle(x + 7, y + 7, 2, TFT_WHITE);
      break;
    case ROLE_CUPIDO:
      d.fillCircle(x + 4, y + 5, 3, COL_PINK);
      d.fillCircle(x + 10, y + 5, 3, COL_PINK);
      d.fillTriangle(x + 1, y + 6, x + 13, y + 6, x + 7, y + 13, COL_PINK);
      d.drawLine(x + 2, y + 12, x + 12, y + 2, TFT_YELLOW);
      break;
    case ROLE_SINDACO:
      d.fillRect(x + 2, y + 9, 10, 3, COL_GOLD);
      d.fillTriangle(x + 2, y + 9, x + 2, y + 4, x + 5, y + 9, COL_GOLD);
      d.fillTriangle(x + 5, y + 9, x + 7, y + 2, x + 9, y + 9, COL_GOLD);
      d.fillTriangle(x + 9, y + 9, x + 12, y + 4, x + 12, y + 9, COL_GOLD);
      break;
    case ROLE_VILLICO:
      d.fillTriangle(x + 1, y + 6, x + 7, y + 1, x + 13, y + 6, TFT_GREEN);
      d.fillRect(x + 3, y + 6, 8, 7, TFT_DARKGREEN);
      d.fillRect(x + 6, y + 9, 2, 4, TFT_BLACK);
      break;
    default:
      if (isCustomRole(roleId)) {
        drawCustomIconByIdx(x, y, save.customRoles[roleId - ROLE_CUSTOM_BASE].iconIdx, bg);
      } else {
        drawCustomIconByIdx(x, y, 0, bg);
      }
      break;
  }
}

static void drawHeader(const char* title, uint16_t bg, int batt) {
  auto& d = M5Cardputer.Display;
  d.fillRect(0, 0, 240, 19, bg);
  d.setTextSize(1);
  d.setTextColor(TFT_WHITE, bg);
  d.setCursor(4, 6);
  d.print(title);
  d.setCursor(198, 6);
  if (batt >= 0) d.printf("B:%d%%", batt);
  else d.print("B:--");
}

static void drawFooter(const char* line1, const char* line2 = nullptr) {
  auto& d = M5Cardputer.Display;
  d.drawFastHLine(0, 111, 240, TFT_DARKGREY);
  d.setTextSize(1);
  if (flashMsg.length() > 0 && (long)(millis() - flashMsgUntilMs) < 0) {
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
  auto& d = M5Cardputer.Display;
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

static void drawPlayerRow(int y, int idx, bool sel, bool highlightWolves) {
  auto& d = M5Cardputer.Display;
  const Player& p = save.players[idx];
  uint16_t bg = sel ? COL_SELECT : TFT_BLACK;
  d.fillRect(2, y, 232, 14, bg);
  drawRoleIcon(4, y, p.roleId, bg);

  bool isWolf = (getRoleFaction(p.roleId) == F_WOLF);
  uint16_t nameCol = p.alive ? (sel ? TFT_WHITE : TFT_LIGHTGREY) : TFT_DARKGREY;
  uint16_t roleCol = !p.alive ? TFT_DARKGREY : (highlightWolves && isWolf ? TFT_RED : TFT_CYAN);

  d.setTextSize(1);
  d.setTextColor(nameCol, bg);
  d.setCursor(21, y + 3);
  d.print(fitStr(String(p.name), 10));

  int bx = 81;
  if (p.mayor) {
    d.setTextColor(COL_GOLD, bg);
    d.setCursor(bx, y + 3);
    d.print("S");
    bx += 7;
  }
  if (p.lover) {
    d.setTextColor(COL_PINK, bg);
    d.setCursor(bx, y + 3);
    d.print("<");
    bx += 7;
  }
  if (save.guardIdx == idx) {
    d.setTextColor(COL_SKY, bg);
    d.setCursor(bx, y + 3);
    d.print("D");
    bx += 7;
  }
  if (save.stregaHealIdx == idx) {
    d.setTextColor(TFT_GREEN, bg);
    d.setCursor(bx, y + 3);
    d.print("C");
    bx += 7;
  }
  if (save.stregaPoisonIdx == idx) {
    d.setTextColor(TFT_MAGENTA, bg);
    d.setCursor(bx, y + 3);
    d.print("V");
  }

  d.setTextColor(roleCol, bg);
  d.setCursor(116, y + 3);
  d.print(fitStr(String(getRoleName(p.roleId)), 11));

  d.setTextColor(p.alive ? TFT_GREEN : TFT_RED, bg);
  d.setCursor(190, y + 3);
  d.print(p.alive ? "[VIVO]" : "[MORT]");
}

static void drawOptions() {
  auto& d = M5Cardputer.Display;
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
      "Giocatori",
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
      case OI_BRIGHT:  val = "< " + String((int)save.brightPct) + "% >"; break;
      case OI_VOLUME:  val = save.volPct == 0 ? "< MUTO >" : ("< " + String((int)save.volPct) + "% >"); break;
      case OI_TIMEOUT: val = String("< ") + SCREEN_TIMEOUTS[save.timeoutIdx].label + " >"; break;
      case OI_ROT:     val = "< " + String((int)save.displayRot) + " >"; break;
      case OI_LED:     val = String("< ") + (save.ledEnabled ? "ON" : "OFF") + " >"; break;
      case OI_WIFI:    val = String("< ") + (save.wifiEnabled ? "ON" : "OFF") + " >"; break;
      case OI_DESC:    val = String("< ") + (save.showDesc ? "ON" : "OFF") + " >"; break;
      case OI_QR:      val = "[Ent: QR]"; break;
      case OI_PLAYERS: val = "[Ent: Apri]"; break;
      case OI_TO_LOBBY:
        val = (optConfirmAction == OI_TO_LOBBY) ? "[Ent: SICURO?]" : "[Ent: Reset]";
        break;
      case OI_TO_SETUP:
        val = (optConfirmAction == OI_TO_SETUP) ? "[Ent: SICURO?]" : "[Ent: Setup]";
        break;
      case OI_CLOSE:   val = "[Opt/Esc]"; break;
    }
    d.setTextColor(sel ? TFT_YELLOW : TFT_GREENYELLOW, bg);
    d.setCursor(116, y + 3);
    d.print(val);
  }
  drawScrollbar(21, VIS * 14, OI_COUNT, VIS, optScroll);
  drawFooter("Su/Giu:; . Mod:, / Esci:Opt/Esc");
}

static void drawSetup() {
  auto& d = M5Cardputer.Display;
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
      else if (i == 7) { rId = ROLE_SINDACO; qt = save.sindacoCount; }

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
  auto& d = M5Cardputer.Display;
  d.fillScreen(TFT_BLACK);
  drawHeader("NUOVO RUOLO EXTRA", COL_HDR_SETUP, lastBatt);
  d.setTextSize(1);

  d.setTextColor(addRoleField == 0 ? TFT_YELLOW : TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(6, 22);
  d.print("Nome ruolo:");
  d.drawRect(6, 31, 228, 16, addRoleField == 0 ? TFT_YELLOW : TFT_DARKGREY);
  d.setTextColor(TFT_GREENYELLOW, TFT_BLACK);
  d.setCursor(10, 35);
  d.print(editName);
  if (addRoleField == 0) d.print("_");

  d.setTextColor(addRoleField == 1 ? TFT_YELLOW : TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(6, 51);
  d.printf("Quando:   < %s >", wakeLabel(addRoleWake));

  d.setTextColor(addRoleField == 2 ? TFT_YELLOW : TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(6, 65);
  d.printf("Fazione:  < %s >", factionLabel(addRoleFaction));

  d.setTextColor(addRoleField == 3 ? TFT_YELLOW : TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(6, 79);
  d.printf("Quantita: < %d >", (int)addRoleCount);

  d.setTextColor(addRoleField == 4 ? TFT_YELLOW : TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(6, 93);
  d.printf("Icona:    < %s >", CUSTOM_ICONS[addRoleIcon % NUM_CUSTOM_ICONS].label);

  d.fillRect(194, 88, 18, 18, COL_INFO_BAR);
  d.drawRect(194, 88, 18, 18, addRoleField == 4 ? TFT_YELLOW : TFT_DARKGREY);
  drawCustomIconByIdx(196, 90, addRoleIcon, COL_INFO_BAR);

  if (addRoleField == 0) drawFooter("Scrivi nome  Tab:Av  Esc:Annulla");
  else if (addRoleField == 4) drawFooter(",/:Icona  Ent:SALVA  Tab:Su  Esc:Ann");
  else drawFooter(",/:Cambia  Tab/Ent:Av  Esc:Ann");
}

static void drawLobby() {
  auto& d = M5Cardputer.Display;
  d.fillScreen(TFT_BLACK);
  int stNum = apRunning ? (int)WiFi.softAPgetStationNum() : 0;
  char hdr[28];
  if (save.wifiEnabled) snprintf(hdr, sizeof(hdr), "LOBBY WiFi:%d/%d", stNum, MAX_AP_CONNS);
  else snprintf(hdr, sizeof(hdr), "LOBBY (WiFi OFF)");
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
}

static void drawAddPlayer() {
  auto& d = M5Cardputer.Display;
  d.fillScreen(TFT_BLACK);
  drawHeader("AGGIUNGI GIOCATORE", COL_HDR_LOBBY, lastBatt);
  d.setTextSize(1);
  d.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(6, 32);
  d.print("Nome (per chi e' senza telefono):");
  d.drawRect(6, 48, 228, 22, TFT_YELLOW);
  d.setTextSize(2);
  d.setTextColor(TFT_GREENYELLOW, TFT_BLACK);
  d.setCursor(10, 52);
  d.print(editName);
  d.print("_");
  drawFooter("Ent:Aggiungi  Bksp:Canc  Esc:Ann");
}

static void drawQR() {
  auto& d = M5Cardputer.Display;
  d.fillScreen(TFT_BLACK);
  d.fillRect(6, 11, 112, 112, TFT_WHITE);

  const char* qrData = (qrMode == 0)
                           ? "http://192.168.4.1"
                           : "WIFI:T:nopass;S:Lupus-CardputerADV;;";
  d.qrcode(qrData, 12, 17, 100, 0);

  d.setTextSize(1);
  d.setTextColor(TFT_CYAN, TFT_BLACK);
  d.setCursor(124, 14);
  d.print(qrMode == 0 ? "QR 1/2: PAGINA" : "QR 2/2: WI-FI");

  d.setTextColor(TFT_WHITE, TFT_BLACK);
  if (qrMode == 0) {
    d.setCursor(124, 30); d.print("Scansiona DOPO");
    d.setCursor(124, 41); d.print("esserti unito");
    d.setCursor(124, 52); d.print("al Wi-Fi:");
    d.setTextColor(TFT_GREENYELLOW, TFT_BLACK);
    d.setCursor(124, 66); d.print("192.168.4.1");
  } else {
    d.setCursor(124, 30); d.print("Scansiona con");
    d.setCursor(124, 41); d.print("fotocamera per");
    d.setCursor(124, 52); d.print("unirti a:");
    d.setTextColor(TFT_GREENYELLOW, TFT_BLACK);
    d.setCursor(124, 65); d.print("Lupus-");
    d.setCursor(124, 75); d.print("CardputerADV");
  }

  if (!save.wifiEnabled) {
    d.setTextColor(TFT_ORANGE, TFT_BLACK);
    d.setCursor(124, 88); d.print("WiFi OFF![Ent:ON]");
  } else if (!save.assigned) {
    d.setTextColor(TFT_CYAN, TFT_BLACK);
    d.setCursor(124, 88); d.printf("Giocatori: %d", (int)save.playerCount);
  }

  d.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(124, 104);
  d.print(qrMode == 0 ? "Tab: QR Wi-Fi" : "Tab: QR Pagina");
  d.setCursor(124, 115);
  d.print("Esc/Q: Chiudi");
  lastQrPlayers = save.playerCount;
}

static void drawNight() {
  auto& d = M5Cardputer.Display;
  d.fillScreen(TFT_BLACK);
  if (nightSteps.empty()) buildNightSteps();

  int nSteps = (int)nightSteps.size();
  int checkedCount = 0;
  for (int i = 0; i < nSteps; ++i) {
    if (save.nightCheckedMask & (1UL << i)) checkedCount++;
  }

  char hdr[28];
  snprintf(hdr, sizeof(hdr), "NOTTE %d (%d/%d)", (int)save.nightNum, checkedCount, nSteps);
  drawHeader(hdr, COL_HDR_NIGHT, lastBatt);

  d.setTextSize(1);
  if (!save.wifiEnabled) {
    d.setTextColor(TFT_ORANGE, COL_HDR_NIGHT);
    d.setCursor(150, 6);
    d.print("AP:OFF");
  } else {
    int stNum = apRunning ? (int)WiFi.softAPgetStationNum() : 0;
    d.setTextColor(TFT_CYAN, COL_HDR_NIGHT);
    d.setCursor(160, 6);
    d.printf("W:%d", stNum);
  }

  int total = nSteps + 2;
  const int VIS = 5;
  if (nightSelIdx >= total) nightSelIdx = total - 1;
  if (nightSelIdx < nightSelScroll) nightSelScroll = nightSelIdx;
  if (nightSelIdx >= nightSelScroll + VIS) nightSelScroll = nightSelIdx - VIS + 1;

  for (int row = 0; row < VIS; ++row) {
    int i = nightSelScroll + row;
    if (i >= total) break;
    int y = 20 + row * 15;
    bool sel = (i == nightSelIdx);
    uint16_t bg = sel ? COL_SELECT : TFT_BLACK;
    d.fillRect(2, y, 232, 14, bg);

    if (i < nSteps) {
      NightStep st = nightSteps[i];
      uint8_t rId = st.roleId;
      bool done = (save.nightCheckedMask & (1UL << i)) != 0;
      int aliveCnt = countAliveRole(rId);

      d.setTextColor(done ? TFT_GREEN : (sel ? TFT_YELLOW : TFT_LIGHTGREY), bg);
      d.setCursor(4, y + 3);
      d.print(done ? "[x]" : "[ ]");

      drawRoleIcon(25, y, rId, bg);

      String label = getRoleName(rId);
      if (st.isPrep) label = String("P:") + label;
      else if (rId == ROLE_LUPO && save.bambinaCount > 0) label += "+B";

      d.setTextColor(aliveCnt > 0 ? (done ? TFT_DARKGREY : (sel ? TFT_WHITE : TFT_LIGHTGREY)) : TFT_DARKGREY, bg);
      d.setCursor(42, y + 3);
      d.print(fitStr(label, 10));

      d.setCursor(108, y + 3);
      if (st.isPrep) {
        d.setTextColor(done ? TFT_DARKGREY : COL_GOLD, bg);
        d.print(fitStr(roleOwnersString(rId, true), 20));
      } else if (aliveCnt == 0) {
        d.setTextColor(TFT_ORANGE, bg);
        d.print("[MORTO-finta]");
      } else if (rId == ROLE_STREGA) {
        d.setTextColor(done ? TFT_DARKGREY : TFT_MAGENTA, bg);
        String txt = stregaPotionsShort() + " " + roleOwnersString(rId, true);
        d.print(fitStr(txt, 20));
      } else {
        d.setTextColor(done ? TFT_DARKGREY : TFT_CYAN, bg);
        d.print(fitStr(roleOwnersString(rId, true), 20));
      }
    } else if (i == nSteps) {
      d.setTextColor(sel ? TFT_YELLOW : TFT_GREENYELLOW, bg);
      d.setCursor(8, y + 3);
      d.print(">> Giocatori e Ruoli [P]");
    } else {
      d.setTextColor(sel ? TFT_YELLOW : TFT_CYAN, bg);
      d.setCursor(8, y + 3);
      d.printf(">> FINE NOTTE -> GIORNO %d", (int)save.dayNum);
    }
  }
  drawScrollbar(20, VIS * 15, total, VIS, nightSelScroll);

  d.fillRect(0, 96, 240, 14, COL_INFO_BAR);
  d.setTextColor(TFT_WHITE, COL_INFO_BAR);
  d.setCursor(4, 99);
  if (nightSelIdx < nSteps) {
    NightStep st = nightSteps[nightSelIdx];
    uint8_t rId = st.roleId;
    String line = String(st.isPrep ? "PREP " : "") + getRoleName(rId) + ": " + roleOwnersString(rId, true);
    if (!st.isPrep && rId == ROLE_STREGA) {
      line += " | " + stregaPotionsShort();
    } else if (!st.isPrep && rId == ROLE_LUPO && save.bambinaCount > 0) {
      line += " | Bamb:" + roleOwnersString(ROLE_BAMBINA, true);
    } else if (rId == ROLE_CUPIDO) {
      line += " | P+L: <3";
    }
    if (!st.isPrep && countAliveRole(rId) == 0) line += " (finta!)";
    d.print(fitStr(line, 38));
  } else if (nightSelIdx == nSteps) {
    d.print("Lista ruoli (D=Dif C=Cur V=Vel)");
  } else {
    d.print("Passa al Giorno (dopo le chiamate)");
  }

  if (nightSelIdx < nSteps && !nightSteps[nightSelIdx].isPrep && nightSteps[nightSelIdx].roleId == ROLE_STREGA) {
    drawFooter("Ent:Segna  P:Ruoli  Opt:Opzioni", ",:Cura  /:Veleno  (Strega)");
  } else {
    drawFooter("Ent:Segna/Vai  P:Ruoli  Q:QR  Opt:Opz", "Su/Giu:; .");
  }
}

static void drawDay() {
  auto& d = M5Cardputer.Display;
  d.fillScreen(TFT_BLACK);
  int mm = dayTimerSec / 60;
  int ss = dayTimerSec % 60;
  char hdr[32];
  snprintf(hdr, sizeof(hdr), "GIORNO %d [%02d:%02d]%s",
           (int)save.dayNum, mm, ss, dayTimerRunning ? "*" : "");
  drawHeader(hdr, COL_HDR_DAY, lastBatt);

  d.setTextSize(1);
  d.setTextColor(TFT_CYAN, TFT_BLACK);
  d.setCursor(4, 21);
  d.printf("Vivi:%d Lupi:%d", countAliveAll(), countAliveWolves());
  if (save.lastKillIdx >= 0 && save.lastKillIdx < save.playerCount) {
    d.setTextColor(TFT_ORANGE, TFT_BLACK);
    String lk = String("  Ult:") + save.players[save.lastKillIdx].name;
    d.print(fitStr(lk, 22));
  }
  d.drawFastHLine(0, 31, 240, TFT_DARKGREY);

  int total = (int)save.playerCount + 1;
  const int VIS = 5;
  if (daySelIdx >= total) daySelIdx = total - 1;
  if (daySelIdx < dayScroll) dayScroll = daySelIdx;
  if (daySelIdx >= dayScroll + VIS) dayScroll = daySelIdx - VIS + 1;

  for (int row = 0; row < VIS; ++row) {
    int i = dayScroll + row;
    if (i >= total) break;
    int y = 33 + row * 15;
    if (i < (int)save.playerCount) {
      drawPlayerRow(y, i, i == daySelIdx, false);
    } else {
      bool sel = (i == daySelIdx);
      uint16_t bg = sel ? COL_SELECT : TFT_BLACK;
      d.fillRect(2, y, 232, 14, bg);
      d.setTextColor(sel ? TFT_YELLOW : TFT_CYAN, bg);
      d.setCursor(8, y + 3);
      d.printf(">> PASSA A NOTTE %d", (int)save.nightNum + 1);
    }
  }
  drawScrollbar(33, VIS * 15, total, VIS, dayScroll);
  drawFooter("Ent:Morto  L:<3  S:Sind  Tab:Timer", "R:3m  P:Ruoli  Opt:Opzioni");
}

static void drawConfirmKill() {
  auto& d = M5Cardputer.Display;
  d.fillScreen(TFT_BLACK);
  drawHeader("CONFERMA ELIMINAZIONE", COL_HDR_ALERT, lastBatt);
  if (killTargetIdx >= 0 && killTargetIdx < save.playerCount) {
    const Player& p = save.players[killTargetIdx];
    drawRoleIcon(14, 34, p.roleId, TFT_BLACK);
    d.setTextSize(2);
    d.setTextColor(TFT_WHITE, TFT_BLACK);
    d.setCursor(36, 33);
    d.print(p.name);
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

static void drawPlayers() {
  auto& d = M5Cardputer.Display;
  d.fillScreen(TFT_BLACK);
  char hdr[28];
  snprintf(hdr, sizeof(hdr), "RUOLI (%d/%d vivi)", countAliveAll(), (int)save.playerCount);
  drawHeader(hdr, prevPhaseBeforePlayers == ST_NIGHT ? COL_HDR_NIGHT : COL_HDR_SETUP, lastBatt);

  const int VIS = 5;
  if (playersIdx >= save.playerCount && playersIdx > 0) playersIdx = save.playerCount - 1;
  if (playersIdx < playersScroll) playersScroll = playersIdx;
  if (playersIdx >= playersScroll + VIS) playersScroll = playersIdx - VIS + 1;

  for (int row = 0; row < VIS; ++row) {
    int i = playersScroll + row;
    if (i >= save.playerCount) break;
    int y = 22 + row * 17;
    drawPlayerRow(y + 1, i, i == playersIdx, true);
  }
  drawScrollbar(22, VIS * 17, save.playerCount, VIS, playersScroll);
  drawFooter("Ent:Morto  L:<3  S:Sind  P/Esc:Ind", "D=Dif  C=Cur  V=Vel");
}

static void drawGameOver() {
  auto& d = M5Cardputer.Display;
  d.fillScreen(TFT_BLACK);
  drawHeader("FINE PARTITA", save.winner == WIN_WOLVES ? COL_HDR_ALERT : COL_HDR_LOBBY, lastBatt);

  if (!gameOverShowRoles) {
    d.setTextSize(2);
    if (save.winner == WIN_LOVERS) {
      d.setTextColor(COL_PINK, TFT_BLACK);
      d.setCursor(14, 38);
      d.print("VINCONO AMANTI!");
    } else if (save.winner == WIN_WOLVES) {
      d.setTextColor(TFT_RED, TFT_BLACK);
      d.setCursor(16, 38);
      d.print("VINCONO I LUPI!");
    } else {
      d.setTextColor(TFT_GREENYELLOW, TFT_BLACK);
      d.setCursor(16, 38);
      d.print("VINCE VILLAGGIO!");
    }
    d.setTextSize(1);
    d.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    d.setCursor(16, 70);
    d.printf("Notte: %d   Vivi: %d   Lupi vivi: %d",
             (int)save.nightNum, countAliveAll(), countAliveWolves());
    d.setCursor(16, 86);
    d.print("Premi P per rivedere tutti i ruoli.");
    drawFooter("Ent:Nuova (Lobby)  P:Ruoli  Opt:Opz");
  } else {
    const int VIS = 5;
    int maxSc = ((int)save.playerCount > VIS) ? ((int)save.playerCount - VIS) : 0;
    if (gameOverScroll > maxSc) gameOverScroll = maxSc;
    for (int row = 0; row < VIS; ++row) {
      int i = gameOverScroll + row;
      if (i >= save.playerCount) break;
      drawPlayerRow(22 + row * 17, i, false, true);
    }
    drawScrollbar(22, VIS * 17, save.playerCount, VIS, gameOverScroll);
    drawFooter("Su/Giu:; .  P:Esito  Ent:Nuova Lobby");
  }
}

static void drawCurrentView() {
  if (screenOff) return;
  lastBatt = readBatteryPct();
  lastStations = apRunning ? (int)WiFi.softAPgetStationNum() : 0;
  if (optOpen) {
    drawOptions();
    return;
  }
  switch (save.phase) {
    case ST_SETUP:        drawSetup(); break;
    case ST_ADD_ROLE:     drawAddRole(); break;
    case ST_LOBBY:        drawLobby(); break;
    case ST_ADD_PLAYER:   drawAddPlayer(); break;
    case ST_NIGHT:        drawNight(); break;
    case ST_DAY:          drawDay(); break;
    case ST_CONFIRM_KILL: drawConfirmKill(); break;
    case ST_PLAYERS:      drawPlayers(); break;
    case ST_QR:           drawQR(); break;
    case ST_GAMEOVER:     drawGameOver(); break;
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

static void toggleLoverAt(int idx) {
  if (idx < 0 || idx >= save.playerCount) return;
  if (save.players[idx].lover) {
    save.players[idx].lover = 0;
    persistSave();
    showFlash("Rimosso da Innamorati");
  } else {
    if (countLoversAll() >= 2) {
      showFlash("Ci sono gia 2 Innamorati!");
      return;
    }
    save.players[idx].lover = 1;
    persistSave();
    showFlash(countLoversAll() == 2 ? "Coppia <3 completata!" : "Innamorato 1/2 segnato");
  }
}

static void toggleMayorAt(int idx) {
  if (idx < 0 || idx >= save.playerCount) return;
  bool wasMayor = save.players[idx].mayor != 0;
  for (uint8_t i = 0; i < save.playerCount; ++i) save.players[i].mayor = 0;
  if (!wasMayor) {
    save.players[idx].mayor = 1;
    showFlash("Sindaco assegnato");
  } else {
    showFlash("Sindaco rimosso");
  }
  persistSave();
}

static void toggleGuardMark(int idx) {
  if (idx < 0 || idx >= save.playerCount) return;
  save.guardIdx = (save.guardIdx == idx) ? -1 : (int8_t)idx;
  persistSave();
  showFlash(save.guardIdx == idx ? "Difeso [D] segnato" : "Difesa [D] rimossa");
}

static void toggleHealMark(int idx) {
  if (idx < 0 || idx >= save.playerCount) return;
  save.stregaHealIdx = (save.stregaHealIdx == idx) ? -1 : (int8_t)idx;
  persistSave();
  showFlash(save.stregaHealIdx == idx ? "Cura [C] segnata" : "Cura [C] rimossa");
}

static void togglePoisonMark(int idx) {
  if (idx < 0 || idx >= save.playerCount) return;
  save.stregaPoisonIdx = (save.stregaPoisonIdx == idx) ? -1 : (int8_t)idx;
  persistSave();
  showFlash(save.stregaPoisonIdx == idx ? "Veleno [V] segnato" : "Veleno [V] rimosso");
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

static void toggleOrConfirmPlayer(int idx, AppState returnPhase) {
  if (idx < 0 || idx >= save.playerCount) return;
  if (save.players[idx].alive) {
    killTargetIdx = idx;
    prevPhaseBeforeKill = returnPhase;
    save.phase = ST_CONFIRM_KILL;
    updateLed();
  } else {
    save.players[idx].alive = 1;
    persistSave();
    showFlash("Rimesso in gioco");
  }
}

static void handleConfirmAction() {
  if (optOpen) {
    if (optIdx == OI_QR) {
      optOpen = false;
      optConfirmAction = -1;
      AppState from = (save.phase == ST_QR) ? prevPhaseBeforeQR : (AppState)save.phase;
      openQRView(from);
    } else if (optIdx == OI_PLAYERS) {
      optOpen = false;
      if (save.phase != ST_PLAYERS && save.phase != ST_CONFIRM_KILL && save.phase != ST_QR) {
        prevPhaseBeforePlayers = (AppState)save.phase;
      }
      save.phase = ST_PLAYERS;
      playersIdx = 0;
      playersScroll = 0;
      optConfirmAction = -1;
      updateLed();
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
        save.sindacoCount = save.sindacoCount ? 0 : 1;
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
      p.mayor = 0;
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
    case ST_NIGHT: {
      int nSteps = (int)nightSteps.size();
      if (nightSelIdx < nSteps) {
        uint32_t bit = (1UL << nightSelIdx);
        bool nowChecked = (save.nightCheckedMask & bit) == 0;
        save.nightCheckedMask ^= bit;
        if (nowChecked && nightSelIdx < nSteps) {
          nightSelIdx++;
        }
        persistSave();
      } else if (nightSelIdx == nSteps) {
        prevPhaseBeforePlayers = ST_NIGHT;
        save.phase = ST_PLAYERS;
        playersIdx = 0;
        playersScroll = 0;
        updateLed();
      } else {
        enterDay();
      }
      break;
    }
    case ST_DAY: {
      if (daySelIdx < (int)save.playerCount) {
        toggleOrConfirmPlayer(daySelIdx, ST_DAY);
      } else {
        Winner w = checkWinner();
        if (w != WIN_NONE) {
          save.winner = w;
          save.phase = ST_GAMEOVER;
          gameOverShowRoles = false;
          gameOverScroll = 0;
          persistSave();
          updateLed();
        } else {
          save.nightNum++;
          save.dayNum++;
          enterNight();
        }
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
        save.phase = prevPhaseBeforeKill;
        persistSave();
        updateLed();
        break;
      }
      Winner w = checkWinner();
      if (w != WIN_NONE) {
        save.winner = w;
        save.phase = ST_GAMEOVER;
        gameOverShowRoles = false;
        gameOverScroll = 0;
        persistSave();
        updateLed();
      } else {
        save.phase = prevPhaseBeforeKill;
        persistSave();
        updateLed();
      }
      break;
    }
    case ST_PLAYERS: {
      if (playersIdx >= 0 && playersIdx < save.playerCount) {
        toggleOrConfirmPlayer(playersIdx, ST_PLAYERS);
      }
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
    save.sindacoCount = save.sindacoCount ? 0 : 1;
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

  M5Cardputer.Speaker.begin();
  M5Cardputer.Speaker.setVolume(pctToRaw(save.volPct));

  if (save.phase == ST_ADD_ROLE) save.phase = ST_SETUP;
  if (save.phase == ST_ADD_PLAYER || save.phase == ST_QR) save.phase = save.assigned ? ST_NIGHT : ST_LOBBY;
  if (save.phase == ST_CONFIRM_KILL) save.phase = ST_DAY;
  if (save.phase == ST_NIGHT) buildNightSteps();

  syncWiFiForPhase();
  updateLed();
  drawCurrentView();
  lastActivityMs = millis();
  lastRefreshMs = lastActivityMs;
  lastTimerTickMs = lastActivityMs;
}

void loop() {
  M5Cardputer.update();

  if (apRunning) {
    dnsServer.processNextRequest();
    server.handleClient();
  }

  unsigned long now = millis();

  if (save.phase == ST_DAY && dayTimerRunning && (now - lastTimerTickMs >= 1000UL)) {
    lastTimerTickMs += 1000UL;
    if (dayTimerSec > 0) {
      dayTimerSec--;
      if (dayTimerSec <= 3 && dayTimerSec > 0) beep(1000, 50);
      if (dayTimerSec == 0) {
        dayTimerRunning = false;
        beep(1500, 260);
      }
      if (!screenOff && !optOpen) drawCurrentView();
    }
  }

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
    bool curR = hasKeyIn(st.word, st.hid_keys, 'r', 'R', 0x15, 0x00);
    bool curP = hasKeyIn(st.word, st.hid_keys, 'p', 'P', 0x13, 0x00);
    bool curQ = hasKeyIn(st.word, st.hid_keys, 'q', 'Q', 0x14, 0x00);
    bool curL = hasKeyIn(st.word, st.hid_keys, 'l', 'L', 0x0F, 0x00);
    bool curS = hasKeyIn(st.word, st.hid_keys, 's', 'S', 0x16, 0x00);

    if (wakeKeyHeld) {
      if (!anyPressed) wakeKeyHeld = false;
      pOpt = curOpt; pEsc = curEsc; pUp = curUp; pDown = curDown;
      pLeft = curLeft; pRight = curRight; pEnter = curEnter; pTab = curTab;
      pDel = curDel; pPlus = curPlus; pR = curR; pP = curP; pQ = curQ; pL = curL; pS = curS;
      delay(5);
      return;
    }

    if (screenOff) {
      pOpt = curOpt; pEsc = curEsc; pUp = curUp; pDown = curDown;
      pLeft = curLeft; pRight = curRight; pEnter = curEnter; pTab = curTab;
      pDel = curDel; pPlus = curPlus; pR = curR; pP = curP; pQ = curQ; pL = curL; pS = curS;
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
        addRoleField = (addRoleField + 1) % 5;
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
          else if (curTab && !pTab) { addRoleField = (addRoleField + 1) % 5; redraw = true; }
          else if (curUp && !pUp) { addRoleField = (addRoleField + 4) % 5; redraw = true; }
          else if (curDown && !pDown) { addRoleField = (addRoleField + 1) % 5; redraw = true; }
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
        case ST_NIGHT: {
          int nSteps = (int)nightSteps.size();
          int total = nSteps + 2;
          if (curUp && !pUp) { nightSelIdx = (nightSelIdx + total - 1) % total; redraw = true; }
          else if (curDown && !pDown) { nightSelIdx = (nightSelIdx + 1) % total; redraw = true; }
          else if (curLeft && !pLeft && nightSelIdx < nSteps && !nightSteps[nightSelIdx].isPrep && nightSteps[nightSelIdx].roleId == ROLE_STREGA) {
            save.stregaCuraUsed = save.stregaCuraUsed ? 0 : 1;
            persistSave();
            showFlash(save.stregaCuraUsed ? "Strega: Cura USATA" : "Strega: Cura OK");
            redraw = true;
          } else if (curRight && !pRight && nightSelIdx < nSteps && !nightSteps[nightSelIdx].isPrep && nightSteps[nightSelIdx].roleId == ROLE_STREGA) {
            save.stregaVelenoUsed = save.stregaVelenoUsed ? 0 : 1;
            persistSave();
            showFlash(save.stregaVelenoUsed ? "Strega: Veleno USATO" : "Strega: Veleno OK");
            redraw = true;
          } else if (curQ && !pQ) {
            openQRView(ST_NIGHT);
            redraw = true;
          } else if (curP && !pP) {
            prevPhaseBeforePlayers = ST_NIGHT;
            save.phase = ST_PLAYERS;
            playersIdx = 0;
            playersScroll = 0;
            updateLed();
            redraw = true;
          } else if (curEnter && !pEnter) { handleConfirmAction(); redraw = true; }
          break;
        }
        case ST_DAY: {
          int total = (int)save.playerCount + 1;
          if (curUp && !pUp) { daySelIdx = (daySelIdx + total - 1) % total; redraw = true; }
          else if (curDown && !pDown) { daySelIdx = (daySelIdx + 1) % total; redraw = true; }
          else if (curL && !pL && daySelIdx < (int)save.playerCount) {
            toggleLoverAt(daySelIdx);
            redraw = true;
          } else if (curS && !pS && daySelIdx < (int)save.playerCount) {
            toggleMayorAt(daySelIdx);
            redraw = true;
          } else if (curTab && !pTab) {
            dayTimerRunning = !dayTimerRunning;
            lastTimerTickMs = millis();
            beep(dayTimerRunning ? 1050 : 700, 50);
            redraw = true;
          } else if (curR && !pR) {
            dayTimerSec = DEFAULT_DAY_TIMER_SEC;
            dayTimerRunning = false;
            redraw = true;
          } else if (curQ && !pQ) {
            openQRView(ST_DAY);
            redraw = true;
          } else if (curP && !pP) {
            prevPhaseBeforePlayers = ST_DAY;
            save.phase = ST_PLAYERS;
            playersIdx = 0;
            playersScroll = 0;
            updateLed();
            redraw = true;
          } else if (curEnter && !pEnter) { handleConfirmAction(); redraw = true; }
          break;
        }
        case ST_CONFIRM_KILL: {
          if (curEsc && !pEsc) {
            save.phase = prevPhaseBeforeKill;
            updateLed();
            redraw = true;
          } else if (curEnter && !pEnter) {
            handleConfirmAction();
            redraw = true;
          }
          break;
        }
        case ST_PLAYERS: {
          if ((curEsc && !pEsc) || (curLeft && !pLeft) || (curP && !pP)) {
            save.phase = prevPhaseBeforePlayers;
            updateLed();
            redraw = true;
          } else if (curUp && !pUp && save.playerCount > 0) {
            playersIdx = (playersIdx + save.playerCount - 1) % save.playerCount;
            redraw = true;
          } else if (curDown && !pDown && save.playerCount > 0) {
            playersIdx = (playersIdx + 1) % save.playerCount;
            redraw = true;
          } else if (curL && !pL && save.playerCount > 0) {
            toggleLoverAt(playersIdx);
            redraw = true;
          } else if (curS && !pS && save.playerCount > 0) {
            toggleMayorAt(playersIdx);
            redraw = true;
          } else if (curR && !pR && save.playerCount > 0) {
            toggleGuardMark(playersIdx);
            redraw = true;
          } else if (curQ && !pQ && save.playerCount > 0) {
            toggleHealMark(playersIdx);
            redraw = true;
          } else if (curPlus && !pPlus && save.playerCount > 0) {
            togglePoisonMark(playersIdx);
            redraw = true;
          } else if (curEnter && !pEnter) {
            handleConfirmAction();
            redraw = true;
          }
          break;
        }
        case ST_GAMEOVER: {
          if (curP && !pP) { gameOverShowRoles = !gameOverShowRoles; redraw = true; }
          else if (curUp && !pUp && gameOverShowRoles && gameOverScroll > 0) { gameOverScroll--; redraw = true; }
          else if (curDown && !pDown && gameOverShowRoles && gameOverScroll + 5 < (int)save.playerCount) { gameOverScroll++; redraw = true; }
          else if (curEnter && !pEnter) { handleConfirmAction(); redraw = true; }
          break;
        }
        default:
          break;
      }
    }

    pOpt = curOpt; pEsc = curEsc; pUp = curUp; pDown = curDown;
    pLeft = curLeft; pRight = curRight; pEnter = curEnter; pTab = curTab;
    pDel = curDel; pPlus = curPlus; pR = curR; pP = curP; pQ = curQ; pL = curL; pS = curS;

    if (redraw) drawCurrentView();
  }

  uint32_t toutMs = SCREEN_TIMEOUTS[save.timeoutIdx].ms;
  if (!screenOff && toutMs > 0 && (now - lastActivityMs >= toutMs)) {
    sleepScreen();
  }

  if (!screenOff && (now - lastRefreshMs >= 2000UL)) {
    lastRefreshMs = now;
    int b = readBatteryPct();
    int st = apRunning ? (int)WiFi.softAPgetStationNum() : 0;
    if (b != lastBatt ||
        (save.phase == ST_LOBBY) ||
        (save.phase == ST_NIGHT && st != lastStations) ||
        (save.phase == ST_QR && !save.assigned && save.playerCount != lastQrPlayers)) {
      drawCurrentView();
    }
  }

  delay(5);
}
