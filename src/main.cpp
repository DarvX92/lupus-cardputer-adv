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
static constexpr uint8_t LED_PIN = 21; // RGB LED integrato StampS3 / StampS3A
static constexpr int MAX_AP_CONNS = 15;
static constexpr size_t MAX_PLAYERS = 20;
static constexpr size_t MAX_CUSTOM = 8;
static constexpr size_t NAME_LEN = 16;   // 15 caratteri + '\0'
static constexpr size_t TOKEN_LEN = 9;   // 8 hex + '\0'
static constexpr uint32_t SAVE_MAGIC = 0x4C555031UL;
static constexpr uint16_t SAVE_VERSION = 1;
static constexpr int DEFAULT_DAY_TIMER_SEC = 180; // 3 minuti

static constexpr uint16_t COL_HDR_SETUP = 0x096B;
static constexpr uint16_t COL_HDR_LOBBY = 0x03E8;
static constexpr uint16_t COL_HDR_NIGHT = 0x10B2;
static constexpr uint16_t COL_HDR_DAWN  = 0x9280;
static constexpr uint16_t COL_HDR_DAY   = 0x6280;
static constexpr uint16_t COL_HDR_ALERT = 0x8800;
static constexpr uint16_t COL_SELECT    = 0x1B8F;

// ===================== ENUM E STRUCT =====================
enum RoleId : uint8_t {
  ROLE_VILLICO = 0,
  ROLE_LUPO = 1,
  ROLE_VEGGENTE = 2,
  ROLE_GUARDIA = 3,
  ROLE_CACCIATORE = 4,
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
  ST_DAWN,
  ST_HUNTER,
  ST_DAY,
  ST_CONFIRM_LYNCH,
  ST_PLAYERS,
  ST_GAMEOVER
};

enum Winner : uint8_t {
  WIN_NONE = 0,
  WIN_VILLAGE = 1,
  WIN_WOLVES = 2
};

enum OptItem : int {
  OI_BRIGHT = 0,
  OI_VOLUME,
  OI_TIMEOUT,
  OI_ROT,
  OI_LED,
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

struct CustomRole {
  char name[NAME_LEN];
  uint8_t count;
  uint8_t wake;
  uint8_t faction;
};

struct Player {
  char name[NAME_LEN];
  char token[TOKEN_LEN];
  uint8_t roleId;
  uint8_t alive;
};

struct SaveState {
  uint32_t magic;
  uint16_t version;
  uint16_t reserved;
  uint32_t gameId;

  uint8_t phase;
  uint8_t assigned;
  uint8_t winner;
  uint8_t dawnProcessed;
  uint8_t hunterPending;
  uint8_t pad0;

  uint8_t lupiCount;
  uint8_t veggenteCount;
  uint8_t guardiaCount;
  uint8_t cacciatoreCount;
  uint8_t customCount;
  uint8_t playerCount;

  uint16_t nightNum;
  uint16_t dayNum;

  int8_t protectedIdx;
  int8_t prevProtectedIdx;
  int8_t wolfTargetIdx;
  int8_t dawnVictimIdx;
  int8_t lastLynchIdx;
  int8_t nightStepIdx;

  // Opzioni persistenti
  int8_t brightPct;
  int8_t volPct;
  uint8_t timeoutIdx;
  uint8_t displayRot;
  uint8_t ledEnabled;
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
int optConfirmAction = -1; // evita reset accidentali
AppState prevPhaseBeforePlayers = ST_DAY;

// Cursori e UI dinamica
int setupIdx = 0;
int setupScroll = 0;
int lobbyIdx = 0;
int lobbyScroll = 0;
int nightSelIdx = 0;
int nightSelScroll = 0;
bool seerResultShown = false;
int seerCheckedIdx = -1;
int hunterSelIdx = 0;
int hunterScroll = 0;
int daySelIdx = 0;
int dayScroll = 0;
int lynchTargetIdx = -1;
int playersIdx = 0;
int playersScroll = 0;
int gameOverScroll = 0;
bool gameOverShowRoles = false;

// Inserimento testo (ruolo custom / giocatore manuale)
String editName = "";
uint8_t addRoleField = 0; // 0=nome, 1=quando, 2=fazione, 3=qta
uint8_t addRoleWake = W_EVERY;
uint8_t addRoleFaction = F_VILLAGE;
uint8_t addRoleCount = 1;

// Lista dinamica step notturni
std::vector<uint8_t> nightSteps;

// Timer giorno
int dayTimerSec = DEFAULT_DAY_TIMER_SEC;
bool dayTimerRunning = false;
unsigned long lastTimerTickMs = 0;

// Schermo / batteria
bool screenOff = false;
unsigned long lastActivityMs = 0;
unsigned long lastBattCheckMs = 0;
int lastBatt = -2;
String flashMsg = "";
unsigned long flashMsgUntilMs = 0;

// Stato tasti per edge-detection
bool pOpt = false, pEsc = false, pUp = false, pDown = false;
bool pLeft = false, pRight = false, pEnter = false, pTab = false;
bool pDel = false, pPlus = false, pR = false, pP = false;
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
button.warn{background:#b91c1c}
.icon{width:104px;height:104px;margin:8px auto 14px;display:flex;align-items:center;justify-content:center;border-radius:50%;background:#0f172a;border:2px solid #334155}
.role-name{font-size:1.7rem;font-weight:800;margin:6px 0}
.badge{display:inline-block;padding:4px 12px;border-radius:999px;font-size:.78rem;font-weight:700;letter-spacing:.6px;margin-bottom:12px}
.b-vil{background:#14532d;color:#86efac}
.b-lup{background:#7f1d1d;color:#fca5a5}
.b-neu{background:#713f12;color:#fde047}
.desc{font-size:.94rem;color:#cbd5e1;line-height:1.4;margin-bottom:14px}
.note{font-size:.8rem;color:#94a3b8;margin-top:14px;line-height:1.35}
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
    <button class="sec" id="btn-refresh">Aggiorna stato</button>
    <p class="note">La carta resta salvata su questo telefono.<br>Se siete in pi&ugrave; di 15 puoi anche scollegarti dal Wi-Fi dopo averla letta.</p>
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
  villico: '<svg viewBox="0 0 64 64" width="66" height="66"><polygon points="8,32 32,10 56,32" fill="#22c55e"/><rect x="15" y="31" width="34" height="25" rx="2" fill="#16a34a"/><rect x="27" y="41" width="10" height="15" fill="#052e16"/></svg>',
  custom: '<svg viewBox="0 0 64 64" width="66" height="66"><polygon points="32,6 39,24 58,25 43,38 48,57 32,46 16,57 21,38 6,25 25,24" fill="#eab308" stroke="#fef08a" stroke-width="2"/></svg>'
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
function clearSession(){
  try {
    localStorage.removeItem('lupus_token');
    localStorage.removeItem('lupus_gid');
  } catch(e){}
}
function getToken(){
  try { return localStorage.getItem('lupus_token') || ''; } catch(e){ return ''; }
}

function renderRole(d){
  $('role-player').textContent = d.name + (d.alive ? '' : ' (ELIMINATO)');
  $('role-icon').innerHTML = ICONS[d.icon] || ICONS.custom;
  $('role-title').textContent = d.role;
  var b = $('role-badge');
  b.className = 'badge ' + (d.faction === 1 ? 'b-lup' : (d.faction === 2 ? 'b-neu' : 'b-vil'));
  b.textContent = d.faction === 1 ? 'FAZIONE LUPI' : (d.faction === 2 ? 'NEUTRO' : 'FAZIONE VILLAGGIO');
  $('role-desc').textContent = d.desc || '';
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
        $('wait-player').textContent = 'Ciao, ' + d.name;
        $('wait-count').textContent = 'Giocatori collegati: ' + d.total;
        showView('v-wait');
        schedulePoll(3000);
      } else if(d.phase === 'GAME'){
        stopPoll();
        renderRole(d);
      } else if(d.phase === 'GAMEOVER'){
        stopPoll();
        $('over-winner').textContent = d.winner === 1 ? 'Vince il Villaggio!' : 'Vincono i Lupi!';
        $('over-role').textContent = 'Il tuo ruolo era: ' + d.role;
        showView('v-over');
      }
    })
    .catch(function(){
      schedulePoll(4000);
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

$('btn-refresh').onclick = checkStatus;
$('btn-over-refresh').onclick = checkStatus;
$('inp-name').addEventListener('keydown', function(e){
  if(e.key === 'Enter') $('btn-join').click();
});

checkStatus();
</script>
</body>
</html>
)rawliteral";

// ===================== HELPER RUOLI / STATO =====================
static uint8_t pctToRaw(int pct) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  return (uint8_t)((pct * 255) / 100);
}

static void beep(uint16_t freq, uint16_t durMs) {
  if (save.volPct <= 0) return;
  M5Cardputer.Speaker.setVolume(pctToRaw(save.volPct));
  M5Cardputer.Speaker.tone(freq, durMs);
}

static void showFlash(const char* msg, uint32_t ms = 1600) {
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
  save.lupiCount = 2;
  save.veggenteCount = 1;
  save.guardiaCount = 1;
  save.cacciatoreCount = 1;
  save.customCount = 0;
  save.playerCount = 0;
  save.nightNum = 1;
  save.dayNum = 1;
  save.protectedIdx = -1;
  save.prevProtectedIdx = -1;
  save.wolfTargetIdx = -1;
  save.dawnVictimIdx = -1;
  save.lastLynchIdx = -1;
  save.nightStepIdx = 0;
  save.brightPct = 50;
  save.volPct = 60;
  save.timeoutIdx = 4; // 2m default per Master
  save.displayRot = 0;
  save.ledEnabled = 1;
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
      }
    }
    prefs.end();
  }
}

static void updateLed() {
  if (!save.ledEnabled || screenOff) {
    neopixelWrite(LED_PIN, 0, 0, 0);
    return;
  }
  switch (save.phase) {
    case ST_LOBBY:
      neopixelWrite(LED_PIN, 0, 35, 0); // verde: lobby aperta
      break;
    case ST_NIGHT:
      neopixelWrite(LED_PIN, 0, 0, 42); // blu: notte
      break;
    case ST_DAWN:
    case ST_HUNTER:
      neopixelWrite(LED_PIN, 45, 0, 0); // rosso: alba / sparo
      break;
    case ST_DAY:
    case ST_CONFIRM_LYNCH:
      neopixelWrite(LED_PIN, 38, 30, 0); // giallo: giorno
      break;
    case ST_GAMEOVER:
      neopixelWrite(LED_PIN, 35, 0, 40); // viola: fine partita
      break;
    default:
      neopixelWrite(LED_PIN, 0, 20, 25); // ciano tenue: setup
      break;
  }
}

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
    default:              return "custom";
  }
}

static uint8_t getRoleFaction(uint8_t id) {
  switch (id) {
    case ROLE_LUPO:       return F_WOLF;
    case ROLE_VILLICO:
    case ROLE_VEGGENTE:
    case ROLE_GUARDIA:
    case ROLE_CACCIATORE: return F_VILLAGE;
    default:
      if (isCustomRole(id)) return save.customRoles[id - ROLE_CUSTOM_BASE].faction;
      return F_VILLAGE;
  }
}

static uint8_t getRoleWake(uint8_t id) {
  switch (id) {
    case ROLE_LUPO:
    case ROLE_VEGGENTE:
    case ROLE_GUARDIA:    return W_EVERY;
    case ROLE_VILLICO:
    case ROLE_CACCIATORE: return W_PASSIVE;
    default:
      if (isCustomRole(id)) return save.customRoles[id - ROLE_CUSTOM_BASE].wake;
      return W_PASSIVE;
  }
}

static const char* getRoleDesc(uint8_t id) {
  switch (id) {
    case ROLE_VILLICO:
      return "Nessun potere notturno. Discuti di giorno e aiuta a scoprire i Lupi.";
    case ROLE_LUPO:
      return "Ogni notte ti svegli col branco e scegli una vittima da eliminare.";
    case ROLE_VEGGENTE:
      return "Ogni notte puoi indicare un giocatore al Master per sapere se e' un Lupo.";
    case ROLE_GUARDIA:
      return "Ogni notte proteggi un giocatore (non lo stesso per due notti di fila).";
    case ROLE_CACCIATORE:
      return "Se vieni eliminato o linciato, puoi eliminare subito un altro giocatore.";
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
  int t = save.lupiCount + save.veggenteCount + save.guardiaCount + save.cacciatoreCount;
  for (uint8_t i = 0; i < save.customCount; ++i) {
    t += save.customRoles[i].count;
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

static std::vector<int> getAliveIndices() {
  std::vector<int> v;
  for (uint8_t i = 0; i < save.playerCount; ++i) {
    if (save.players[i].alive) v.push_back((int)i);
  }
  return v;
}

static Winner checkWinner() {
  if (save.playerCount == 0 || !save.assigned) return WIN_NONE;
  int wolves = countAliveWolves();
  int others = countAliveAll() - wolves;
  if (wolves == 0) return WIN_VILLAGE;
  if (wolves >= others) return WIN_WOLVES;
  return WIN_NONE;
}

static void buildNightSteps() {
  nightSteps.clear();
  if (save.guardiaCount > 0) nightSteps.push_back(ROLE_GUARDIA);
  if (save.lupiCount > 0) nightSteps.push_back(ROLE_LUPO);
  if (save.veggenteCount > 0) nightSteps.push_back(ROLE_VEGGENTE);
  for (uint8_t i = 0; i < save.customCount; ++i) {
    uint8_t w = save.customRoles[i].wake;
    if (w == W_EVERY || (w == W_NIGHT1 && save.nightNum == 1)) {
      nightSteps.push_back((uint8_t)(ROLE_CUSTOM_BASE + i));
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

static void enterDawn();
static void enterDay();
static void enterNight(bool resetStep);

static void assignRolesAndStart() {
  std::vector<uint8_t> deck;
  for (int i = 0; i < save.lupiCount; ++i) deck.push_back(ROLE_LUPO);
  for (int i = 0; i < save.veggenteCount; ++i) deck.push_back(ROLE_VEGGENTE);
  for (int i = 0; i < save.guardiaCount; ++i) deck.push_back(ROLE_GUARDIA);
  for (int i = 0; i < save.cacciatoreCount; ++i) deck.push_back(ROLE_CACCIATORE);
  for (uint8_t c = 0; c < save.customCount; ++c) {
    for (uint8_t q = 0; q < save.customRoles[c].count; ++q) {
      deck.push_back((uint8_t)(ROLE_CUSTOM_BASE + c));
    }
  }
  while (deck.size() < save.playerCount) {
    deck.push_back(ROLE_VILLICO);
  }
  // Mescolamento Fisher-Yates con RNG hardware
  for (int i = (int)deck.size() - 1; i > 0; --i) {
    int j = (int)(esp_random() % (uint32_t)(i + 1));
    uint8_t tmp = deck[i];
    deck[i] = deck[j];
    deck[j] = tmp;
  }
  for (uint8_t i = 0; i < save.playerCount; ++i) {
    save.players[i].roleId = deck[i];
    save.players[i].alive = 1;
  }

  save.assigned = 1;
  save.winner = WIN_NONE;
  save.nightNum = 1;
  save.dayNum = 1;
  save.protectedIdx = -1;
  save.prevProtectedIdx = -1;
  save.wolfTargetIdx = -1;
  save.dawnVictimIdx = -1;
  save.lastLynchIdx = -1;
  save.dawnProcessed = 0;
  save.hunterPending = 0;
  enterNight(true);
}

static void enterNight(bool resetStep) {
  save.phase = ST_NIGHT;
  save.dawnProcessed = 0;
  save.hunterPending = 0;
  save.protectedIdx = -1;
  save.wolfTargetIdx = -1;
  save.dawnVictimIdx = -1;
  seerResultShown = false;
  seerCheckedIdx = -1;
  nightSelIdx = 0;
  nightSelScroll = 0;
  buildNightSteps();
  if (resetStep) save.nightStepIdx = 0;
  if (nightSteps.empty()) {
    enterDawn();
    return;
  }
  if (save.nightStepIdx >= (int)nightSteps.size()) save.nightStepIdx = 0;
  persistSave();
  updateLed();
}

static void enterDawn() {
  save.phase = ST_DAWN;
  if (!save.dawnProcessed) {
    save.dawnVictimIdx = -1;
    save.hunterPending = 0;
    if (save.wolfTargetIdx >= 0 && save.wolfTargetIdx < save.playerCount &&
        save.players[save.wolfTargetIdx].alive) {
      if (save.wolfTargetIdx != save.protectedIdx) {
        save.players[save.wolfTargetIdx].alive = 0;
        save.dawnVictimIdx = save.wolfTargetIdx;
        if (save.players[save.wolfTargetIdx].roleId == ROLE_CACCIATORE) {
          save.hunterPending = 1;
        }
        beep(600, 180);
      } else {
        beep(1100, 100);
      }
    }
    save.prevProtectedIdx = save.protectedIdx;
    save.dawnProcessed = 1;
    persistSave();
  }
  updateLed();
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

static void resetToLobbyKeepPlayers() {
  save.phase = ST_LOBBY;
  save.assigned = 0;
  save.winner = WIN_NONE;
  save.dawnProcessed = 0;
  save.hunterPending = 0;
  save.nightNum = 1;
  save.dayNum = 1;
  save.protectedIdx = -1;
  save.prevProtectedIdx = -1;
  save.wolfTargetIdx = -1;
  save.dawnVictimIdx = -1;
  save.lastLynchIdx = -1;
  for (uint8_t i = 0; i < save.playerCount; ++i) {
    save.players[i].alive = 1;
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

  if (save.phase != ST_LOBBY) {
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
  j += ",\"alive\":";
  j += p.alive ? "true" : "false";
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
  appendJsonEscaped(j, getRoleDesc(p.roleId));
  j += "\"}";
  sendJson(200, j);
}

static void handleLeave() {
  if (save.phase == ST_LOBBY) {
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
  if (save.phase == ST_SETUP || save.phase == ST_ADD_ROLE) {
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

static void drawRoleIcon(int x, int y, uint8_t roleId) {
  auto& d = M5Cardputer.Display;
  switch (roleId) {
    case ROLE_LUPO: // Testa di lupo rossa + occhi gialli
      d.fillTriangle(x + 1, y + 0, x + 5, y + 5, x + 1, y + 7, TFT_RED);
      d.fillTriangle(x + 12, y + 0, x + 8, y + 5, x + 12, y + 7, TFT_RED);
      d.fillRect(x + 2, y + 5, 10, 6, TFT_RED);
      d.fillTriangle(x + 2, y + 11, x + 11, y + 11, x + 7, y + 13, TFT_RED);
      d.fillRect(x + 4, y + 7, 2, 2, TFT_YELLOW);
      d.fillRect(x + 8, y + 7, 2, 2, TFT_YELLOW);
      break;
    case ROLE_VEGGENTE: // Sfera di cristallo ciano
      d.fillCircle(x + 7, y + 6, 5, TFT_CYAN);
      d.fillRect(x + 5, y + 3, 2, 2, TFT_WHITE);
      d.fillRect(x + 3, y + 11, 8, 2, TFT_LIGHTGREY);
      break;
    case ROLE_GUARDIA: // Scudo blu
      d.fillRect(x + 2, y + 1, 10, 7, TFT_BLUE);
      d.fillTriangle(x + 2, y + 8, x + 11, y + 8, x + 7, y + 13, TFT_BLUE);
      d.drawFastVLine(x + 7, y + 3, 8, TFT_WHITE);
      d.drawFastHLine(x + 4, y + 6, 7, TFT_WHITE);
      break;
    case ROLE_CACCIATORE: // Mirino arancione
      d.drawCircle(x + 7, y + 7, 5, TFT_ORANGE);
      d.drawFastVLine(x + 7, y + 0, 14, TFT_ORANGE);
      d.drawFastHLine(x + 0, y + 7, 14, TFT_ORANGE);
      d.fillRect(x + 6, y + 6, 2, 2, TFT_WHITE);
      break;
    case ROLE_VILLICO: // Casetta verde
      d.fillTriangle(x + 1, y + 6, x + 7, y + 1, x + 13, y + 6, TFT_GREEN);
      d.fillRect(x + 3, y + 6, 8, 7, TFT_DARKGREEN);
      d.fillRect(x + 6, y + 9, 2, 4, TFT_BLACK);
      break;
    default: // Stella/diamante giallo per ruoli custom
      d.fillTriangle(x + 7, y + 0, x + 2, y + 9, x + 12, y + 9, TFT_YELLOW);
      d.fillTriangle(x + 7, y + 13, x + 2, y + 4, x + 12, y + 4, TFT_YELLOW);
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

static int setupRowCount() {
  return 4 + (int)save.customCount + 2; // 4 base + custom + (+Ruolo) + (Lobby)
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

    if (i < 4) {
      uint8_t rId = ROLE_LUPO;
      int qt = 0;
      if (i == 0) { rId = ROLE_LUPO; qt = save.lupiCount; }
      else if (i == 1) { rId = ROLE_VEGGENTE; qt = save.veggenteCount; }
      else if (i == 2) { rId = ROLE_GUARDIA; qt = save.guardiaCount; }
      else if (i == 3) { rId = ROLE_CACCIATORE; qt = save.cacciatoreCount; }

      drawRoleIcon(5, y + 1, rId);
      d.setTextColor(sel ? TFT_WHITE : TFT_LIGHTGREY, bg);
      d.setCursor(23, y + 5);
      d.print(getRoleName(rId));
      d.setTextColor(sel ? TFT_YELLOW : TFT_GREENYELLOW, bg);
      d.setCursor(166, y + 5);
      d.printf("< %d >", qt);
    } else if (i < 4 + (int)save.customCount) {
      int ci = i - 4;
      const CustomRole& cr = save.customRoles[ci];
      drawRoleIcon(5, y + 1, (uint8_t)(ROLE_CUSTOM_BASE + ci));
      d.setTextColor(sel ? TFT_WHITE : TFT_LIGHTGREY, bg);
      d.setCursor(23, y + 5);
      d.print(cr.name);
      d.setTextColor(TFT_CYAN, bg);
      d.setCursor(124, y + 5);
      d.printf("%s/%s", wakeShort(cr.wake), factionShort(cr.faction));
      d.setTextColor(sel ? TFT_YELLOW : TFT_GREENYELLOW, bg);
      d.setCursor(172, y + 5);
      d.printf("< %d >", (int)cr.count);
    } else if (i == 4 + (int)save.customCount) {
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
  if (setupIdx >= 4 && setupIdx < 4 + (int)save.customCount) {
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

  int y0 = 24;
  d.setTextColor(addRoleField == 0 ? TFT_YELLOW : TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(6, y0);
  d.print("Nome ruolo:");
  d.drawRect(6, y0 + 11, 228, 19, addRoleField == 0 ? TFT_YELLOW : TFT_DARKGREY);
  d.setTextColor(TFT_GREENYELLOW, TFT_BLACK);
  d.setCursor(10, y0 + 17);
  d.print(editName);
  if (addRoleField == 0) d.print("_");

  d.setTextColor(addRoleField == 1 ? TFT_YELLOW : TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(6, 61);
  d.printf("Quando:   < %s >", wakeLabel(addRoleWake));

  d.setTextColor(addRoleField == 2 ? TFT_YELLOW : TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(6, 76);
  d.printf("Fazione:  < %s >", factionLabel(addRoleFaction));

  d.setTextColor(addRoleField == 3 ? TFT_YELLOW : TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(6, 91);
  d.printf("Quantita: < %d >", (int)addRoleCount);

  if (addRoleField == 0) drawFooter("Scrivi nome  Tab:Av  Esc:Annulla");
  else if (addRoleField == 3) drawFooter(",/:Qt  Ent:SALVA  Tab:Su  Esc:Ann");
  else drawFooter(",/:Cambia  Tab/Ent:Av  Esc:Ann");
}

static void drawLobby() {
  auto& d = M5Cardputer.Display;
  d.fillScreen(TFT_BLACK);
  char hdr[28];
  snprintf(hdr, sizeof(hdr), "LOBBY WiFi:%d/%d", (int)WiFi.softAPgetStationNum(), MAX_AP_CONNS);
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
    d.print("Collegatevi al Wi-Fi o premi +");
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

  drawFooter("Ent:AVVIA  +:Agg  Del:Rim  Esc:Set", "Opt:Opzioni (Nomi dal telefono)");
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

static void drawNight() {
  auto& d = M5Cardputer.Display;
  d.fillScreen(TFT_BLACK);
  if (nightSteps.empty()) buildNightSteps();
  if (nightSteps.empty()) return;

  uint8_t rId = nightSteps[save.nightStepIdx];
  char hdr[32];
  snprintf(hdr, sizeof(hdr), "NOTTE %d (%d/%d)", (int)save.nightNum, save.nightStepIdx + 1, (int)nightSteps.size());
  drawHeader(hdr, COL_HDR_NIGHT, lastBatt);

  drawRoleIcon(5, 22, rId);
  d.setTextSize(1);
  int aliveCnt = countAliveRole(rId);
  d.setTextColor(aliveCnt > 0 ? TFT_WHITE : TFT_DARKGREY, TFT_BLACK);
  d.setCursor(23, 22);
  d.print(getRoleName(rId));
  if (aliveCnt == 0) {
    d.setTextColor(TFT_ORANGE, TFT_BLACK);
    d.print(" [MORTO-finta!]");
  }

  // Mostra i proprietari del ruolo
  String owners = "";
  for (uint8_t i = 0; i < save.playerCount; ++i) {
    if (save.players[i].roleId == rId) {
      if (owners.length() > 0) owners += ", ";
      owners += save.players[i].name;
      if (!save.players[i].alive) owners += "(M)";
    }
  }
  if (owners.length() > 35) owners = owners.substring(0, 34) + ".";
  d.setTextColor(TFT_CYAN, TFT_BLACK);
  d.setCursor(23, 32);
  d.print(owners);
  d.drawFastHLine(0, 42, 240, TFT_DARKGREY);

  // Caso Veggente: risultato controllo
  if (rId == ROLE_VEGGENTE && seerResultShown && seerCheckedIdx >= 0 && seerCheckedIdx < save.playerCount) {
    bool isWolf = (getRoleFaction(save.players[seerCheckedIdx].roleId) == F_WOLF);
    d.fillRoundRect(16, 49, 208, 52, 6, isWolf ? 0x6000 : 0x0320);
    d.setTextSize(1);
    d.setTextColor(TFT_WHITE, isWolf ? 0x6000 : 0x0320);
    d.setCursor(28, 57);
    d.printf("Hai controllato: %s", save.players[seerCheckedIdx].name);
    d.setTextSize(2);
    d.setTextColor(isWolf ? TFT_YELLOW : TFT_GREENYELLOW, isWolf ? 0x6000 : 0x0320);
    d.setCursor(isWolf ? 64 : 48, 74);
    d.print(isWolf ? "E' LUPO!" : "NON LUPO");
    drawFooter("Ent/G0: Avanti   Esc: Indietro");
    return;
  }

  // Ruolo morto (promemoria per finta) o ruolo custom generico
  if (aliveCnt == 0 || isCustomRole(rId)) {
    d.setTextSize(1);
    d.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    d.setCursor(8, 55);
    if (aliveCnt == 0) {
      d.print("Ruolo eliminato.");
      d.setCursor(8, 69);
      d.print("Fingi di chiamarlo, poi premi Enter.");
    } else {
      const CustomRole& cr = save.customRoles[rId - ROLE_CUSTOM_BASE];
      d.printf("Ruolo custom (%s / %s)", wakeLabel(cr.wake), factionLabel(cr.faction));
      d.setCursor(8, 69);
      d.print("Chiama il giocatore, poi Ent:Avanti");
      d.setCursor(8, 83);
      d.print("(Premi P se devi segnare un morto)");
    }
    drawFooter("Ent/G0:Avanti  ,:Ind  P:Gioc  Opt:Opz");
    return;
  }

  // Lista selezionabile per Guardia / Lupi / Veggente
  std::vector<int> alive = getAliveIndices();
  int total = (int)alive.size() + 1; // +1 = "Salta / Nessuno"
  const int VIS = 5;
  if (nightSelIdx >= total) nightSelIdx = total - 1;
  if (nightSelIdx < nightSelScroll) nightSelScroll = nightSelIdx;
  if (nightSelIdx >= nightSelScroll + VIS) nightSelScroll = nightSelIdx - VIS + 1;

  d.setTextSize(1);
  for (int row = 0; row < VIS; ++row) {
    int i = nightSelScroll + row;
    if (i >= total) break;
    int y = 44 + row * 13;
    bool sel = (i == nightSelIdx);
    uint16_t bg = sel ? COL_SELECT : TFT_BLACK;
    d.fillRect(2, y, 232, 12, bg);
    d.setCursor(6, y + 2);

    if (i == (int)alive.size()) {
      d.setTextColor(sel ? TFT_YELLOW : TFT_DARKGREY, bg);
      d.print(sel ? "> [Salta / Nessuno]" : "  [Salta / Nessuno]");
    } else {
      int pi = alive[i];
      d.setTextColor(sel ? TFT_WHITE : TFT_LIGHTGREY, bg);
      d.print(sel ? "> " : "  ");
      d.print(save.players[pi].name);

      if (rId == ROLE_GUARDIA && pi == save.prevProtectedIdx) {
        d.setTextColor(TFT_ORANGE, bg);
        d.setCursor(148, y + 2);
        d.print("[IERI!]");
      } else if (rId == ROLE_LUPO && save.players[pi].roleId == ROLE_LUPO) {
        d.setTextColor(TFT_RED, bg);
        d.setCursor(148, y + 2);
        d.print("[LUPO]");
      } else if (rId == ROLE_LUPO && pi == save.protectedIdx) {
        d.setTextColor(TFT_CYAN, bg);
        d.setCursor(148, y + 2);
        d.print("[PROTETTO]");
      }
    }
  }
  drawScrollbar(44, VIS * 13, total, VIS, nightSelScroll);

  if (rId == ROLE_GUARDIA) drawFooter("Guardia protegge: Ent:Ok ,:Ind P:Lista");
  else if (rId == ROLE_LUPO) drawFooter("Lupi attaccano: Ent:Ok ,:Ind P:Lista");
  else drawFooter("Veggente guarda: Ent:Vedi ,:Ind P:Lista");
}

static void drawDawn() {
  auto& d = M5Cardputer.Display;
  d.fillScreen(TFT_BLACK);
  char hdr[28];
  snprintf(hdr, sizeof(hdr), "ALBA - NOTTE %d", (int)save.nightNum);
  drawHeader(hdr, COL_HDR_DAWN, lastBatt);

  d.setTextSize(1);
  if (save.dawnVictimIdx >= 0 && save.dawnVictimIdx < save.playerCount) {
    const Player& v = save.players[save.dawnVictimIdx];
    drawRoleIcon(12, 34, v.roleId);
    d.setTextColor(TFT_RED, TFT_BLACK);
    d.setTextSize(2);
    d.setCursor(34, 33);
    d.print("MORTO:");
    d.setTextColor(TFT_WHITE, TFT_BLACK);
    d.setCursor(12, 56);
    d.print(v.name);
    d.setTextSize(1);
    d.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    d.setCursor(12, 78);
    d.printf("Ruolo: %s", getRoleName(v.roleId));
    if (save.hunterPending) {
      d.setTextColor(TFT_YELLOW, TFT_BLACK);
      d.setCursor(12, 92);
      d.print("!! CACCIATORE: deve sparare !!");
    }
  } else if (save.wolfTargetIdx >= 0 && save.wolfTargetIdx == save.protectedIdx) {
    d.setTextSize(2);
    d.setTextColor(TFT_CYAN, TFT_BLACK);
    d.setCursor(18, 40);
    d.print("SALVATO!");
    d.setTextSize(1);
    d.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    d.setCursor(18, 66);
    d.printf("Guardia ha protetto %s", save.players[save.wolfTargetIdx].name);
  } else {
    d.setTextSize(2);
    d.setTextColor(TFT_GREENYELLOW, TFT_BLACK);
    d.setCursor(18, 44);
    d.print("NESSUN MORTO");
    d.setTextSize(1);
    d.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    d.setCursor(18, 70);
    d.print("Notte tranquilla al villaggio.");
  }

  drawFooter(save.hunterPending ? "Ent/G0: Scegli sparo Cacciatore" : "Ent/G0: Vai al Giorno   Opt:Menu");
}

static void drawHunter() {
  auto& d = M5Cardputer.Display;
  d.fillScreen(TFT_BLACK);
  drawHeader("CACCIATORE SPARA!", COL_HDR_ALERT, lastBatt);

  std::vector<int> alive = getAliveIndices();
  int total = (int)alive.size() + 1;
  const int VIS = 6;
  if (hunterSelIdx >= total) hunterSelIdx = total - 1;
  if (hunterSelIdx < hunterScroll) hunterScroll = hunterSelIdx;
  if (hunterSelIdx >= hunterScroll + VIS) hunterScroll = hunterSelIdx - VIS + 1;

  d.setTextSize(1);
  for (int row = 0; row < VIS; ++row) {
    int i = hunterScroll + row;
    if (i >= total) break;
    int y = 22 + row * 14;
    bool sel = (i == hunterSelIdx);
    uint16_t bg = sel ? COL_SELECT : TFT_BLACK;
    d.fillRect(2, y, 232, 13, bg);
    d.setCursor(6, y + 3);
    if (i == (int)alive.size()) {
      d.setTextColor(sel ? TFT_YELLOW : TFT_DARKGREY, bg);
      d.print(sel ? "> [Nessuno / Salta]" : "  [Nessuno / Salta]");
    } else {
      int pi = alive[i];
      d.setTextColor(sel ? TFT_WHITE : TFT_LIGHTGREY, bg);
      d.print(sel ? "> " : "  ");
      d.print(save.players[pi].name);
      d.setTextColor(TFT_ORANGE, bg);
      d.setCursor(146, y + 3);
      d.print(getRoleName(save.players[pi].roleId));
    }
  }
  drawScrollbar(22, VIS * 14, total, VIS, hunterScroll);
  drawFooter("Su/Giu:; .  Ent/G0:Elimina bersaglio");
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
  d.printf("Vivi:%d  Lupi:%d", countAliveAll(), countAliveWolves());
  if (save.lastLynchIdx >= 0 && save.lastLynchIdx < save.playerCount) {
    d.setTextColor(TFT_ORANGE, TFT_BLACK);
    d.printf("  Ult:%s", save.players[save.lastLynchIdx].name);
  }
  d.drawFastHLine(0, 31, 240, TFT_DARKGREY);

  std::vector<int> alive = getAliveIndices();
  int total = (int)alive.size() + 2; // + Prossima Notte + Tutti i Giocatori
  const int VIS = 5;
  if (daySelIdx >= total) daySelIdx = total - 1;
  if (daySelIdx < dayScroll) dayScroll = daySelIdx;
  if (daySelIdx >= dayScroll + VIS) dayScroll = daySelIdx - VIS + 1;

  for (int row = 0; row < VIS; ++row) {
    int i = dayScroll + row;
    if (i >= total) break;
    int y = 33 + row * 15;
    bool sel = (i == daySelIdx);
    uint16_t bg = sel ? COL_SELECT : TFT_BLACK;
    d.fillRect(2, y, 232, 14, bg);

    if (i < (int)alive.size()) {
      int pi = alive[i];
      drawRoleIcon(5, y + 0, save.players[pi].roleId);
      d.setTextColor(sel ? TFT_WHITE : TFT_LIGHTGREY, bg);
      d.setCursor(23, y + 3);
      d.print(save.players[pi].name);
      d.setTextColor(TFT_DARKGREY, bg);
      d.setCursor(135, y + 3);
      String rn = getRoleName(save.players[pi].roleId);
      if (rn.length() > 14) rn = rn.substring(0, 14);
      d.print(rn);
    } else if (i == (int)alive.size()) {
      d.setTextColor(sel ? TFT_YELLOW : TFT_CYAN, bg);
      d.setCursor(8, y + 3);
      d.printf(">> PASSA A NOTTE %d", (int)save.nightNum + 1);
    } else {
      d.setTextColor(sel ? TFT_YELLOW : TFT_GREENYELLOW, bg);
      d.setCursor(8, y + 3);
      d.print(">> Lista completa giocatori (V/M)");
    }
  }
  drawScrollbar(33, VIS * 15, total, VIS, dayScroll);
  drawFooter("Ent:Lincia/Apri  Tab:Timer  R:3m", "Su/Giu:; .  P:Lista  Opt:Opzioni");
}

static void drawConfirmLynch() {
  auto& d = M5Cardputer.Display;
  d.fillScreen(TFT_BLACK);
  drawHeader("CONFERMA LINCIAGGIO", COL_HDR_ALERT, lastBatt);
  if (lynchTargetIdx >= 0 && lynchTargetIdx < save.playerCount) {
    const Player& p = save.players[lynchTargetIdx];
    drawRoleIcon(14, 34, p.roleId);
    d.setTextSize(2);
    d.setTextColor(TFT_WHITE, TFT_BLACK);
    d.setCursor(36, 33);
    d.print(p.name);
    d.setTextSize(1);
    d.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    d.setCursor(14, 62);
    d.printf("Ruolo: %s", getRoleName(p.roleId));
    d.setTextColor(TFT_YELLOW, TFT_BLACK);
    d.setCursor(14, 80);
    d.print("Confermi il linciaggio del villaggio?");
  }
  drawFooter("Ent/G0: SI, ELIMINA   Esc: ANNULLA");
}

static void drawPlayers() {
  auto& d = M5Cardputer.Display;
  d.fillScreen(TFT_BLACK);
  char hdr[28];
  snprintf(hdr, sizeof(hdr), "GIOCATORI (%d/%d vivi)", countAliveAll(), (int)save.playerCount);
  drawHeader(hdr, COL_HDR_SETUP, lastBatt);

  const int VIS = 5;
  if (playersIdx >= save.playerCount && playersIdx > 0) playersIdx = save.playerCount - 1;
  if (playersIdx < playersScroll) playersScroll = playersIdx;
  if (playersIdx >= playersScroll + VIS) playersScroll = playersIdx - VIS + 1;

  d.setTextSize(1);
  for (int row = 0; row < VIS; ++row) {
    int i = playersScroll + row;
    if (i >= save.playerCount) break;
    int y = 22 + row * 17;
    bool sel = (i == playersIdx);
    uint16_t bg = sel ? COL_SELECT : TFT_BLACK;
    d.fillRect(2, y, 232, 16, bg);
    const Player& p = save.players[i];
    drawRoleIcon(4, y + 1, p.roleId);
    d.setTextColor(p.alive ? (sel ? TFT_WHITE : TFT_LIGHTGREY) : TFT_DARKGREY, bg);
    d.setCursor(22, y + 4);
    d.print(p.name);
    d.setTextColor(TFT_CYAN, bg);
    d.setCursor(116, y + 4);
    String rn = getRoleName(p.roleId);
    if (rn.length() > 11) rn = rn.substring(0, 11);
    d.print(rn);
    d.setTextColor(p.alive ? TFT_GREEN : TFT_RED, bg);
    d.setCursor(192, y + 4);
    d.print(p.alive ? "[VIVO]" : "[MORT]");
  }
  drawScrollbar(22, VIS * 17, save.playerCount, VIS, playersScroll);
  drawFooter("Ent:Cambia Vivo/Morto  Esc:Indietro");
}

static void drawGameOver() {
  auto& d = M5Cardputer.Display;
  d.fillScreen(TFT_BLACK);
  drawHeader("FINE PARTITA", save.winner == WIN_WOLVES ? COL_HDR_ALERT : COL_HDR_LOBBY, lastBatt);

  if (!gameOverShowRoles) {
    d.setTextSize(2);
    d.setTextColor(save.winner == WIN_WOLVES ? TFT_RED : TFT_GREENYELLOW, TFT_BLACK);
    d.setCursor(16, 38);
    d.print(save.winner == WIN_WOLVES ? "VINCONO I LUPI!" : "VINCE VILLAGGIO!");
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
    if (gameOverScroll > (int)save.playerCount - VIS) {
      gameOverScroll = max(0, (int)save.playerCount - VIS);
    }
    d.setTextSize(1);
    for (int row = 0; row < VIS; ++row) {
      int i = gameOverScroll + row;
      if (i >= save.playerCount) break;
      int y = 22 + row * 17;
      const Player& p = save.players[i];
      drawRoleIcon(4, y + 1, p.roleId);
      d.setTextColor(p.alive ? TFT_WHITE : TFT_DARKGREY, TFT_BLACK);
      d.setCursor(22, y + 4);
      d.print(p.name);
      d.setTextColor(TFT_YELLOW, TFT_BLACK);
      d.setCursor(118, y + 4);
      d.print(getRoleName(p.roleId));
    }
    drawScrollbar(22, VIS * 17, save.playerCount, VIS, gameOverScroll);
    drawFooter("Su/Giu:; .  P:Esito  Ent:Nuova Lobby");
  }
}

static void drawCurrentView() {
  if (screenOff) return;
  lastBatt = readBatteryPct();
  if (optOpen) {
    drawOptions();
    return;
  }
  switch (save.phase) {
    case ST_SETUP:         drawSetup(); break;
    case ST_ADD_ROLE:      drawAddRole(); break;
    case ST_LOBBY:         drawLobby(); break;
    case ST_ADD_PLAYER:    drawAddPlayer(); break;
    case ST_NIGHT:         drawNight(); break;
    case ST_DAWN:          drawDawn(); break;
    case ST_HUNTER:        drawHunter(); break;
    case ST_DAY:           drawDay(); break;
    case ST_CONFIRM_LYNCH: drawConfirmLynch(); break;
    case ST_PLAYERS:       drawPlayers(); break;
    case ST_GAMEOVER:      drawGameOver(); break;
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
      updateLed();
      changed = true;
      break;
    default:
      break;
  }
  if (changed) persistSave();
}

static void handleConfirmAction() {
  if (optOpen) {
    if (optIdx == OI_PLAYERS) {
      optOpen = false;
      prevPhaseBeforePlayers = (AppState)save.phase;
      save.phase = ST_PLAYERS;
      playersIdx = 0;
      playersScroll = 0;
      optConfirmAction = -1;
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
      int custAddRow = 4 + (int)save.customCount;
      int lobbyRow = custAddRow + 1;
      if (setupIdx == custAddRow) {
        if (save.customCount < MAX_CUSTOM) {
          editName = "";
          addRoleField = 0;
          addRoleWake = W_EVERY;
          addRoleFaction = F_VILLAGE;
          addRoleCount = 1;
          save.phase = ST_ADD_ROLE;
        } else {
          showFlash("Max 8 ruoli custom raggiunti!");
        }
      } else if (setupIdx == lobbyRow) {
        save.phase = ST_LOBBY;
        save.assigned = 0;
        syncWiFiForPhase();
        persistSave();
        updateLed();
      } else if (setupIdx == 0) {
        save.lupiCount = (save.lupiCount >= 6) ? 1 : (uint8_t)(save.lupiCount + 1);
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
      } else if (setupIdx >= 4 && setupIdx < custAddRow) {
        CustomRole& cr = save.customRoles[setupIdx - 4];
        cr.count = (cr.count >= 4) ? 1 : (uint8_t)(cr.count + 1);
        persistSave();
      }
      break;
    }
    case ST_ADD_ROLE: {
      if (addRoleField < 3) {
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
      save.playerCount++;
      persistSave();
      save.phase = ST_LOBBY;
      showFlash("Giocatore aggiunto!");
      break;
    }
    case ST_NIGHT: {
      if (nightSteps.empty()) {
        enterDawn();
        break;
      }
      uint8_t rId = nightSteps[save.nightStepIdx];
      int aliveCnt = countAliveRole(rId);

      if (rId == ROLE_VEGGENTE && seerResultShown) {
        seerResultShown = false;
        seerCheckedIdx = -1;
        save.nightStepIdx++;
        nightSelIdx = 0;
        nightSelScroll = 0;
        if (save.nightStepIdx >= (int)nightSteps.size()) enterDawn();
        else persistSave();
        break;
      }

      if (aliveCnt > 0 && !isCustomRole(rId)) {
        std::vector<int> alive = getAliveIndices();
        int chosen = (nightSelIdx < (int)alive.size()) ? alive[nightSelIdx] : -1;
        if (rId == ROLE_GUARDIA) {
          save.protectedIdx = (int8_t)chosen;
        } else if (rId == ROLE_LUPO) {
          save.wolfTargetIdx = (int8_t)chosen;
        } else if (rId == ROLE_VEGGENTE && chosen >= 0) {
          seerCheckedIdx = chosen;
          seerResultShown = true;
          beep(1200, 60);
          return;
        }
      }

      save.nightStepIdx++;
      nightSelIdx = 0;
      nightSelScroll = 0;
      if (save.nightStepIdx >= (int)nightSteps.size()) enterDawn();
      else persistSave();
      break;
    }
    case ST_DAWN: {
      if (save.hunterPending) {
        save.hunterPending = 0;
        save.phase = ST_HUNTER;
        hunterSelIdx = 0;
        hunterScroll = 0;
        persistSave();
        updateLed();
      } else {
        enterDay();
      }
      break;
    }
    case ST_HUNTER: {
      std::vector<int> alive = getAliveIndices();
      if (hunterSelIdx < (int)alive.size()) {
        int ti = alive[hunterSelIdx];
        save.players[ti].alive = 0;
        save.lastLynchIdx = (int8_t)ti;
        beep(500, 200);
        showFlash("Colpito!");
      }
      enterDay();
      break;
    }
    case ST_DAY: {
      std::vector<int> alive = getAliveIndices();
      if (daySelIdx < (int)alive.size()) {
        lynchTargetIdx = alive[daySelIdx];
        save.phase = ST_CONFIRM_LYNCH;
        updateLed();
      } else if (daySelIdx == (int)alive.size()) {
        save.nightNum++;
        save.dayNum++;
        enterNight(true);
      } else {
        prevPhaseBeforePlayers = ST_DAY;
        save.phase = ST_PLAYERS;
        playersIdx = 0;
        playersScroll = 0;
      }
      break;
    }
    case ST_CONFIRM_LYNCH: {
      if (lynchTargetIdx >= 0 && lynchTargetIdx < save.playerCount) {
        save.players[lynchTargetIdx].alive = 0;
        save.lastLynchIdx = (int8_t)lynchTargetIdx;
        beep(550, 180);
        if (save.players[lynchTargetIdx].roleId == ROLE_CACCIATORE) {
          save.phase = ST_HUNTER;
          hunterSelIdx = 0;
          hunterScroll = 0;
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
          break;
        }
      }
      save.phase = ST_DAY;
      daySelIdx = 0;
      dayScroll = 0;
      persistSave();
      updateLed();
      break;
    }
    case ST_PLAYERS: {
      if (playersIdx >= 0 && playersIdx < save.playerCount) {
        save.players[playersIdx].alive = save.players[playersIdx].alive ? 0 : 1;
        persistSave();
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
  int custAddRow = 4 + (int)save.customCount;
  if (setupIdx == 0) {
    int n = (int)save.lupiCount + delta;
    if (n < 1) n = 1;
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
  } else if (setupIdx >= 4 && setupIdx < custAddRow) {
    CustomRole& cr = save.customRoles[setupIdx - 4];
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
  if (save.phase == ST_ADD_PLAYER) save.phase = ST_LOBBY;
  if (save.phase == ST_NIGHT) buildNightSteps();

  syncWiFiForPhase();
  updateLed();
  drawCurrentView();
  lastActivityMs = millis();
  lastBattCheckMs = lastActivityMs;
  lastTimerTickMs = lastActivityMs;
}

void loop() {
  M5Cardputer.update();

  if (apRunning) {
    dnsServer.processNextRequest();
    server.handleClient();
  }

  unsigned long now = millis();

  // Aggiorna contatore timer giorno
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

  // Pulsante hardware G0 (BTN 0 in alto a destra) = Enter / OK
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

    if (wakeKeyHeld) {
      if (!anyPressed) wakeKeyHeld = false;
      pOpt = curOpt; pEsc = curEsc; pUp = curUp; pDown = curDown;
      pLeft = curLeft; pRight = curRight; pEnter = curEnter; pTab = curTab;
      pDel = curDel; pPlus = curPlus; pR = curR; pP = curP;
      delay(5);
      return;
    }

    if (screenOff) {
      pOpt = curOpt; pEsc = curEsc; pUp = curUp; pDown = curDown;
      pLeft = curLeft; pRight = curRight; pEnter = curEnter; pTab = curTab;
      pDel = curDel; pPlus = curPlus; pR = curR; pP = curP;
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
        addRoleField = (addRoleField + 1) % 4;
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
          else if (curDel && !pDel && setupIdx >= 4 && setupIdx < 4 + (int)save.customCount) {
            removeCustomRoleAt(setupIdx - 4);
            showFlash("Ruolo rimosso");
            redraw = true;
          } else if (curEnter && !pEnter) { handleConfirmAction(); redraw = true; }
          break;
        }
        case ST_ADD_ROLE: {
          if (curEsc && !pEsc) { save.phase = ST_SETUP; redraw = true; }
          else if (curTab && !pTab) { addRoleField = (addRoleField + 1) % 4; redraw = true; }
          else if (curUp && !pUp) { addRoleField = (addRoleField + 3) % 4; redraw = true; }
          else if (curDown && !pDown) { addRoleField = (addRoleField + 1) % 4; redraw = true; }
          else if ((curLeft && !pLeft) || (curRight && !pRight)) {
            int dlt = (curRight && !pRight) ? 1 : -1;
            if (addRoleField == 1) addRoleWake = (uint8_t)(((int)addRoleWake + dlt + 3) % 3);
            else if (addRoleField == 2) addRoleFaction = (uint8_t)(((int)addRoleFaction + dlt + 3) % 3);
            else if (addRoleField == 3) {
              int n = (int)addRoleCount + dlt;
              if (n < 1) n = 1;
              if (n > 4) n = 4;
              addRoleCount = (uint8_t)n;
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
        case ST_NIGHT: {
          int total = (int)getAliveIndices().size() + 1;
          if (curUp && !pUp && !seerResultShown) { nightSelIdx = (nightSelIdx + total - 1) % total; redraw = true; }
          else if (curDown && !pDown && !seerResultShown) { nightSelIdx = (nightSelIdx + 1) % total; redraw = true; }
          else if (curLeft && !pLeft) {
            if (seerResultShown) { seerResultShown = false; redraw = true; }
            else if (save.nightStepIdx > 0) {
              save.nightStepIdx--;
              nightSelIdx = 0; nightSelScroll = 0;
              persistSave();
              redraw = true;
            }
          } else if (curEsc && !pEsc && seerResultShown) {
            seerResultShown = false;
            redraw = true;
          } else if (curP && !pP) {
            prevPhaseBeforePlayers = ST_NIGHT;
            save.phase = ST_PLAYERS;
            playersIdx = 0; playersScroll = 0;
            redraw = true;
          } else if (curEnter && !pEnter) { handleConfirmAction(); redraw = true; }
          break;
        }
        case ST_DAWN: {
          if (curEnter && !pEnter) { handleConfirmAction(); redraw = true; }
          break;
        }
        case ST_HUNTER: {
          int total = (int)getAliveIndices().size() + 1;
          if (curUp && !pUp) { hunterSelIdx = (hunterSelIdx + total - 1) % total; redraw = true; }
          else if (curDown && !pDown) { hunterSelIdx = (hunterSelIdx + 1) % total; redraw = true; }
          else if (curEnter && !pEnter) { handleConfirmAction(); redraw = true; }
          break;
        }
        case ST_DAY: {
          int total = (int)getAliveIndices().size() + 2;
          if (curUp && !pUp) { daySelIdx = (daySelIdx + total - 1) % total; redraw = true; }
          else if (curDown && !pDown) { daySelIdx = (daySelIdx + 1) % total; redraw = true; }
          else if (curTab && !pTab) {
            dayTimerRunning = !dayTimerRunning;
            lastTimerTickMs = millis();
            beep(dayTimerRunning ? 1050 : 700, 50);
            redraw = true;
          } else if (curR && !pR) {
            dayTimerSec = DEFAULT_DAY_TIMER_SEC;
            dayTimerRunning = false;
            redraw = true;
          } else if (curP && !pP) {
            prevPhaseBeforePlayers = ST_DAY;
            save.phase = ST_PLAYERS;
            playersIdx = 0; playersScroll = 0;
            redraw = true;
          } else if (curEnter && !pEnter) { handleConfirmAction(); redraw = true; }
          break;
        }
        case ST_CONFIRM_LYNCH: {
          if (curEsc && !pEsc) { save.phase = ST_DAY; updateLed(); redraw = true; }
          else if (curEnter && !pEnter) { handleConfirmAction(); redraw = true; }
          break;
        }
        case ST_PLAYERS: {
          if ((curEsc && !pEsc) || (curLeft && !pLeft)) {
            save.phase = prevPhaseBeforePlayers;
            redraw = true;
          } else if (curUp && !pUp && save.playerCount > 0) {
            playersIdx = (playersIdx + save.playerCount - 1) % save.playerCount;
            redraw = true;
          } else if (curDown && !pDown && save.playerCount > 0) {
            playersIdx = (playersIdx + 1) % save.playerCount;
            redraw = true;
          } else if (curEnter && !pEnter) { handleConfirmAction(); redraw = true; }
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
    pDel = curDel; pPlus = curPlus; pR = curR; pP = curP;

    if (redraw) drawCurrentView();
  }

  // Cooldown spegnimento schermo
  uint32_t toutMs = SCREEN_TIMEOUTS[save.timeoutIdx].ms;
  if (!screenOff && toutMs > 0 && (now - lastActivityMs >= toutMs)) {
    sleepScreen();
  }

  // Refresh batteria e lobby Wi-Fi periodico
  if (!screenOff && (now - lastBattCheckMs >= 4000UL)) {
    lastBattCheckMs = now;
    int b = readBatteryPct();
    if (b != lastBatt || save.phase == ST_LOBBY) {
      lastBatt = b;
      drawCurrentView();
    }
  }

  delay(5);
}
