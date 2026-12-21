#include <Arduino.h>
#include <cstring>
#include <WiFi.h>
#include <WebServer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>

// FATME Jukebox 86 - V2.2: radio web + buzzer BPT-14X con notifiche Wi-Fi in Morse.
// Disco (contatto normalmente chiuso) GPIO4-GND; forcella GPIO5-GND.
// Usare solo i contatti isolati dalla linea telefonica e dalla suoneria.
// Configurazione privata: copiare secrets.example.h in secrets.h e
// inserire le proprie credenziali SOLO in quel file (escluso da Git).
// Senza configurazione locale, il compilatore chiede di crearla.
#if !__has_include("secrets.h")
#error "Copia secrets.example.h in secrets.h e configura la rete Wi-Fi."
#endif
#include "secrets.h"

const char* WIFI_SSID = FATME_WIFI_SSID;
const char* WIFI_PASSWORD = FATME_WIFI_PASSWORD;
const char* AP_SSID = FATME_AP_SSID;
const char* AP_PASSWORD = FATME_AP_PASSWORD;

const int PIN_DISCO = 4;
const int PIN_FORCELLA = 5;
const int PIN_BUZZER = 6;  // buzzer attivo a bassa corrente, positivo GPIO6
// Opzioni dei segnali acustici (frequenza fissa del BPT-14X).
const bool BEEP_AVVIO = true;
const bool BEEP_SOLLEVATA = true;
const bool BEEP_CIFRA = true;
const bool BEEP_RIAGGANCIO = true;
const bool BEEP_WIFI_CONNESSO = true;  // C: -.-.
const bool BEEP_WIFI_PERSO = true;     // S: ...
const uint32_t TIMEOUT_WIFI_MS = 25000;
const uint32_t INTERVALLO_WIFI_MS = 250;
const uint32_t DEBOUNCE_DISCO = 5;
const uint32_t DEBOUNCE_FORCELLA = 30;
const uint32_t FINE_CIFRA = 300;

WebServer server(80);
bool modalitaAP = false;
// Il monitor rimane attivo solo se l'avvio in modalita STA e' riuscito.
bool monitorReteDomestica = false;
bool reteConnessa = false;

struct Stato {
  bool sollevata = false;
  int cifra = -1;
  char numero[33] = {};
  uint32_t totaleCifre = 0;
  uint32_t revisione = 0;
};

Stato statoCondiviso;
portMUX_TYPE mutexStato = portMUX_INITIALIZER_UNLOCKED;

Stato copiaStato() {
  portENTER_CRITICAL(&mutexStato);
  Stato s = statoCondiviso;
  portEXIT_CRITICAL(&mutexStato);
  return s;
}

void pubblicaStato(const Stato& stato) {
  portENTER_CRITICAL(&mutexStato);
  statoCondiviso = stato;
  portEXIT_CRITICAL(&mutexStato);
}

// Decoder indipendente dal server web.
class Decoder {
public:
  Stato stato;
  void begin(uint32_t ora, int disco, int forcella) {
    rawForcella = stabileForcella = forcella;
    cambioForcella = ora;
    stato.sollevata = forcella == HIGH;
    resetSessione(ora, disco);
  }

  // Restituisce true se cambia lo stato disponibile al web.
  bool tick(uint32_t ora, int disco, int forcella) {
    if (forcella != rawForcella) {
      rawForcella = forcella;
      cambioForcella = ora;
    }

    if (forcella != stabileForcella &&
        ora - cambioForcella >= DEBOUNCE_FORCELLA) {
      stabileForcella = forcella;
      stato.sollevata = forcella == HIGH;
      resetSessione(ora, disco);
      stato.revisione++;
      return true;
    }

    if (!stato.sollevata) return false;

    if (disco != rawDisco) {
      rawDisco = disco;
      cambioDisco = ora;
    }

    if (disco != stabileDisco &&
        ora - cambioDisco >= DEBOUNCE_DISCO) {
      stabileDisco = disco;
      ultimaTransizione = ora;
      if (stabileDisco == HIGH && impulsi < 11) impulsi++;
    }

    if (impulsi > 0 && stabileDisco == LOW &&
        ora - ultimaTransizione >= FINE_CIFRA) {
      int n = impulsi;
      impulsi = 0;
      if (n <= 10) {
        stato.cifra = n % 10;
        if (lunghezza < sizeof(stato.numero) - 1) {
          stato.numero[lunghezza++] = char('0' + stato.cifra);
          stato.numero[lunghezza] = '\0';
        }
        stato.totaleCifre++;
        stato.revisione++;
        return true;
      }
    }
    return false;
  }

private:
  int rawDisco = LOW, stabileDisco = LOW;
  int rawForcella = LOW, stabileForcella = LOW;
  int impulsi = 0;
  size_t lunghezza = 0;
  uint32_t cambioDisco = 0, cambioForcella = 0, ultimaTransizione = 0;

  void resetSessione(uint32_t ora, int disco) {
    stato.cifra = -1;
    stato.numero[0] = '\0';
    lunghezza = 0;
    impulsi = 0;
    rawDisco = stabileDisco = disco;
    cambioDisco = ultimaTransizione = ora;
  }
};

Decoder decoder;

// Un solo task pilota il GPIO, anche se gli eventi provengono dal loop.
// La coda FIFO impedisce che una cifra o la cornetta interrompano il Morse.
enum class SegnaleBuzzer : uint8_t {
  Sollevata, Cifra, Riaggancio, WifiConnesso, WifiPerso
};

class Buzzer {
public:
  bool begin() {
    pinMode(PIN_BUZZER, OUTPUT);
    digitalWrite(PIN_BUZZER, LOW);
    coda = xQueueCreate(16, sizeof(SegnaleBuzzer));
    return coda != nullptr;
  }

  bool accoda(SegnaleBuzzer segnale) {
    // Mai attendere: il task deve poter leggere gli impulsi del disco.
    return coda && xQueueSend(coda, &segnale, 0) == pdPASS;
  }

  void tick(uint32_t ora) {
    if (durate && ora - inizioFase >= durate[fase]) {
      ++fase;
      if (fase == numeroFasi) {
        durate = nullptr;
        digitalWrite(PIN_BUZZER, LOW);
      } else {
        inizioFase = ora;
        digitalWrite(PIN_BUZZER, (fase % 2 == 0) ? HIGH : LOW);
      }
    }
    if (durate || !coda) return;
    SegnaleBuzzer prossimo;
    if (xQueueReceive(coda, &prossimo, 0) == pdPASS)
      avvia(ora, prossimo);
  }

private:
  QueueHandle_t coda = nullptr;
  const uint16_t* durate = nullptr;
  uint8_t fase = 0, numeroFasi = 0;
  uint32_t inizioFase = 0;

  void avvia(uint32_t ora, SegnaleBuzzer segnale) {
    // Fasi alternate ON/OFF. L'ultima fase OFF separa due notifiche.
    static const uint16_t sollevata[] = {100, 100, 100, 360};
    static const uint16_t cifra[] = {60, 360};
    static const uint16_t riaggancio[] = {180, 360};
    // Morse: punto 120 ms, linea 360 ms, spazi interni 120 ms.
    static const uint16_t connesso[] = {360, 120, 120, 120, 360, 120, 120, 360};
    static const uint16_t perso[] = {120, 120, 120, 120, 120, 360};
    switch (segnale) {
      case SegnaleBuzzer::Sollevata:    durate = sollevata;  numeroFasi = 4; break;
      case SegnaleBuzzer::Cifra:       durate = cifra;      numeroFasi = 2; break;
      case SegnaleBuzzer::Riaggancio:  durate = riaggancio; numeroFasi = 2; break;
      case SegnaleBuzzer::WifiConnesso: durate = connesso;  numeroFasi = 8; break;
      case SegnaleBuzzer::WifiPerso:    durate = perso;     numeroFasi = 6; break;
    }
    fase = 0;
    inizioFase = ora;
    digitalWrite(PIN_BUZZER, HIGH);
  }
};
Buzzer buzzer;

void letturaContatti(void*) {
  // Task separato: il server HTTP non deve fermare il conteggio degli impulsi.
  const TickType_t pausa = pdMS_TO_TICKS(1) > 0 ? pdMS_TO_TICKS(1) : 1;
  for (;;) {
    const uint32_t ora = millis();
    const bool eraSollevata = decoder.stato.sollevata;
    const uint32_t totalePrima = decoder.stato.totaleCifre;

    if (decoder.tick(ora, digitalRead(PIN_DISCO),
                     digitalRead(PIN_FORCELLA))) {
      pubblicaStato(decoder.stato);

      if (decoder.stato.sollevata != eraSollevata) {
        if (decoder.stato.sollevata && BEEP_SOLLEVATA)
          buzzer.accoda(SegnaleBuzzer::Sollevata);
        else if (!decoder.stato.sollevata && BEEP_RIAGGANCIO)
          buzzer.accoda(SegnaleBuzzer::Riaggancio);
      } else if (BEEP_CIFRA && decoder.stato.totaleCifre != totalePrima) {
        buzzer.accoda(SegnaleBuzzer::Cifra);
      }
    }
    buzzer.tick(ora);
    vTaskDelay(pausa);
  }
}

const char PAGINA[] PROGMEM = R"FATMEWEB(
<!doctype html>
<html lang="it">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>FATME Jukebox 86</title>
<style>
:root{color-scheme:dark;--bg:#181c18;--panel:#282d25;--line:#4b5245;--ink:#f4eddd;--muted:#b9bbab;--amber:#e5b771;--green:#a4d39d}
*{box-sizing:border-box}
body{margin:0;background:radial-gradient(ellipse at 70% 0%,#384030 0,transparent 58%),var(--bg);color:var(--ink);font:16px/1.5 system-ui,-apple-system,sans-serif;min-height:100vh}
main{width:min(820px,100%);margin:auto;padding:30px 20px 36px}
header{display:flex;justify-content:space-between;align-items:flex-start;gap:12px;margin-bottom:24px}
h1{font:500 clamp(36px,8vw,60px)/1 Georgia,serif;letter-spacing:-.05em;margin:0}h1 strong{color:var(--amber);font-weight:500}
.sub{margin:7px 0 0;color:var(--muted);font-size:14px}
.connection{display:flex;align-items:center;gap:7px;white-space:nowrap;border:1px solid var(--line);border-radius:24px;padding:8px 12px;font-size:12px;color:var(--muted)}
.dot{width:9px;height:9px;border-radius:50%;background:#c78d60}
.connection.online .dot{background:var(--green)}.connection.online{color:var(--green)}
.panel{padding:22px;border:1px solid var(--line);border-radius:18px;background:var(--panel);margin-bottom:14px}
.player{display:grid;grid-template-columns:112px 1fr;gap:20px;align-items:center}
.wheel{aspect-ratio:1;border:8px solid #625744;border-radius:50%;background:#191d18;display:grid;place-items:center;box-shadow:inset 0 0 0 1px #776747}
.wheel span{font:66px/1 Georgia,serif;color:var(--amber)}
.hook{font-size:13px;color:var(--muted);margin:0 0 8px}.hook.lifted{color:var(--green)}
h2{font:500 clamp(23px,5vw,36px)/1.15 Georgia,serif;margin:0 0 7px}
.status{color:var(--muted);font-size:14px;margin:0}
button{border:0;border-radius:10px;padding:12px 19px;font:inherit;font-weight:700;color:#241e14;background:var(--amber);cursor:pointer}
button:disabled{opacity:.42;cursor:default}
.actions{margin-top:20px;display:flex;align-items:center;gap:12px;flex-wrap:wrap}
.hint{font-size:13px;color:var(--muted);margin:0;flex:1;min-width:170px}
.grid{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:8px}
.tile{border:1px solid var(--line);border-radius:11px;padding:11px;background:#1d221c;display:flex;align-items:center;gap:10px;min-width:0}
.tile.active{border-color:var(--amber);background:#453b27}
.num{font:26px/1 Georgia,serif;color:var(--amber);flex-shrink:0;min-width:20px;text-align:center}
.name{font-size:13px;font-weight:650;overflow-wrap:anywhere;line-height:1.35}
.kind{display:block;color:var(--muted);font-size:11px;font-weight:400;margin-top:3px}
.stop{grid-column:1/-1}
footer{color:var(--muted);font-size:13px}
@media(max-width:520px){main{padding:22px 14px 30px}.panel{padding:16px}.player{grid-template-columns:82px 1fr;gap:14px}.wheel{border-width:5px}.wheel span{font-size:49px}.grid{grid-template-columns:repeat(2,minmax(0,1fr))}.connection{padding:7px 8px}.tile{padding:10px}.stop{grid-column:auto}}
</style>
</head>
<body><main>
<header><div><h1>FATME <strong>86</strong></h1><p class="sub">Jukebox &middot; Web radio</p></div><div class="connection" id="connection"><span class="dot"></span><span id="connText">In attesa</span></div></header>
<section class="panel">
<div class="player">
<div class="wheel"><span id="digit">–</span></div>
<div aria-live="polite">
<p class="hook" id="hook">Cornetta: in attesa</p>
<h2 id="station">Solleva la cornetta</h2>
<p class="status" id="status">Connessione al telefono...</p>
</div></div>
<div class="actions"><button id="play" disabled>Ascolta</button><p class="hint">Se l'audio non parte da solo, tocca Ascolta. Il volume si regola sul dispositivo.</p></div>
<audio id="audio" preload="none"></audio>
</section>
<section class="panel"><div class="grid" id="stations" aria-label="Stazioni disponibili"></div></section>
<footer>Componi 1–9 per cambiare stazione, 0 per fermarla. Appoggia la cornetta per interrompere l'ascolto. Mantieni aperta questa pagina.</footer>
</main>
<script>
// Modificare qui nome, genere e URL diretto per personalizzare le nove stazioni.
// Gli URL sono consultati dal browser del dispositivo, non dall'ESP32.
const stations=[
  null,
  {name:'Underground 80s',kind:'Anni 80 · New wave',url:'https://ice5.somafm.com/u80s-128-mp3'},
  {name:'Virgin Radio',kind:'Rock',url:'https://icecast.unitedradio.it/Virgin.mp3'},
  {name:'Radio 105',kind:'Pop e hit',url:'https://icecast.unitedradio.it/Radio105.mp3'},
  {name:'Radio Monte Carlo',kind:'Chill e soul',url:'https://icy.unitedradio.it/RMC.mp3'},
  {name:'R101',kind:'Pop',url:'https://icecast.unitedradio.it/r101'},
  {name:'Radio Subasio',kind:'Musica italiana e pop',url:'https://icy.unitedradio.it/Subasio.mp3'},
  {name:'Radio Swiss Jazz',kind:'Jazz',url:'https://stream.srg-ssr.ch/srgssr/rsj/mp3/128'},
  {name:'Groove Salad',kind:'Ambient · Downtempo',url:'https://ice5.somafm.com/groovesalad-128-mp3'},
  {name:'Secret Agent',kind:'Lounge · Cinematico',url:'https://ice5.somafm.com/secretagent-128-mp3'}
];
const $=id=>document.getElementById(id);
const audio=$('audio'), play=$('play');
let current=0, connected=false, lifted=false, lastRevision=null, lastTotal=null, attempt=0, requested=false;
const tiles=[];
function addTile(n,name,kind){
  const tile=document.createElement('div');tile.className='tile'+(n===0?' stop':'');
  const number=document.createElement('span');number.className='num';number.textContent=n;
  const label=document.createElement('span');label.className='name';label.textContent=name;
  if(kind){const detail=document.createElement('span');detail.className='kind';detail.textContent=kind;label.append(detail);}
  tile.append(number,label);$('stations').append(tile);tiles[n]=tile;
}
for(let n=1;n<=9;n++)addTile(n,stations[n].name,stations[n].kind);
addTile(0,'Stop','Interrompi la radio');
function status(msg){$('status').textContent=msg;}
function setPlaying(on){play.textContent=on?'Pausa':'Ascolta';}
function mark(n){tiles.forEach((tile,i)=>tile.classList.toggle('active',i===n));}
function connection(ok){
  connected=ok;$('connection').classList.toggle('online',ok);$('connText').textContent=ok?'C3 connesso':'Non connesso';
}
function stop(title,message,digit='–'){
  attempt++;requested=false;current=0;audio.pause();audio.removeAttribute('src');audio.load();
  play.disabled=true;setPlaying(false);
  $('station').textContent=title;$('digit').textContent=digit;status(message);mark(digit===0?0:-1);
}
function startAudio(){
  if(!connected||!lifted||!current)return;
  const id=++attempt;requested=true;setPlaying(true);status('Connessione alla radio...');
  // Dopo uno stop/errore, carica nuovamente lo stream dal vivo.
  if(!audio.getAttribute('src')||audio.error){audio.src=stations[current].url;audio.load();}
  audio.play().then(()=>{
    if(id===attempt&&requested)status('In riproduzione');
  }).catch(err=>{
    if(id!==attempt)return;
    requested=false;setPlaying(false);
    status(err.name==='NotAllowedError'?'Tocca Ascolta per avviare l’audio.':'Radio non disponibile. Riprova con Ascolta.');
  });
}
function select(n){
  if(n===0){stop('Radio fermata','Componi un numero da 1 a 9.',0);return;}
  if(n<1||n>9){stop('Scegli una stazione','Componi un numero da 1 a 9.');return;}
  attempt++;requested=false;audio.pause();audio.removeAttribute('src');audio.load();
  current=n;$('digit').textContent=n;$('station').textContent=stations[n].name;
  play.disabled=false;mark(n);startAudio();
}
play.addEventListener('click',()=>{
  if(!connected||!lifted||!current)return;
  if(requested){
    attempt++;requested=false;audio.pause();audio.removeAttribute('src');audio.load();
    setPlaying(false);status('In pausa');
  }else startAudio();
});
audio.addEventListener('playing',()=>{if(current&&requested)status('In riproduzione');});
audio.addEventListener('waiting',()=>{if(current&&requested)status('Caricamento della radio...');});
audio.addEventListener('error',()=>{
  if(current&&requested&&audio.error){attempt++;requested=false;setPlaying(false);status('Radio non disponibile. Riprova con Ascolta.');}
});
audio.addEventListener('ended',()=>{
  if(current&&requested){attempt++;requested=false;setPlaying(false);status('Streaming terminato. Tocca Ascolta per riprovare.');}
});
function render(s){
  const wasConnected=connected, wasLifted=lifted;
  connection(true);lifted=Boolean(s.sollevata);
  $('hook').textContent=lifted?'Cornetta sollevata':'Cornetta appoggiata';
  $('hook').classList.toggle('lifted',lifted);
  const changed=!wasConnected||wasLifted!==lifted||lastRevision!==s.revisione||lastTotal!==s.totaleCifre;
  lastRevision=s.revisione;lastTotal=s.totaleCifre;
  if(!changed)return;
  if(!lifted)stop('Solleva la cornetta','Radio in attesa.');
  else select(Number(s.cifra));
}
function offline(){
  if(connected||lastRevision===null){
    connection(false);lifted=false;lastRevision=null;lastTotal=null;
    $('hook').textContent='Cornetta: stato non disponibile';$('hook').classList.remove('lifted');
    stop('Telefono non connesso','Verifico di nuovo la connessione...');
  }
}
async function aggiorna(){
  const controller=new AbortController();
  const timeout=setTimeout(()=>controller.abort(),2500);
  try{
    const response=await fetch('/api/state',{cache:'no-store',signal:controller.signal});
    if(!response.ok)throw Error(response.status);
    render(await response.json());
  }catch(e){offline();}
  finally{clearTimeout(timeout);setTimeout(aggiorna,350);}
}
aggiorna();
</script>
</body></html>
)FATMEWEB";

void segnalaRete(bool connessa) {
  Serial.println(connessa ? "Wi-Fi connesso (C -.-.)" : "Wi-Fi non connesso (S ...)");
  if ((connessa && BEEP_WIFI_CONNESSO) || (!connessa && BEEP_WIFI_PERSO)) {
    if (!buzzer.accoda(connessa ? SegnaleBuzzer::WifiConnesso : SegnaleBuzzer::WifiPerso))
      Serial.println("Coda buzzer piena: notifica Wi-Fi non riprodotta.");
  }
}

bool avviaRete() {
  if (WIFI_SSID[0] != '\0') {
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    delay(500);
    WiFi.setTxPower(WIFI_POWER_8_5dBm);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    // Stessa impostazione che ha risolto il problema sul Super Mini.
    bool potenzaOK = WiFi.setTxPower(WIFI_POWER_8_5dBm);
    Serial.print("Potenza TX (dBm): ");
    Serial.println(WiFi.getTxPower() / 4.0);
    if (!potenzaOK) Serial.println("Attenzione: impostazione TX non confermata.");
    Serial.print("Connessione alla rete domestica");
    uint32_t inizio = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - inizio < TIMEOUT_WIFI_MS) {
      delay(250);
      Serial.print(".");
    }
    Serial.println();
    if (WiFi.status() == WL_CONNECTED) {
      monitorReteDomestica = true;
      reteConnessa = true;
      WiFi.setAutoReconnect(true);
      segnalaRete(true);
      return true;
    }
    Serial.println("Rete domestica non disponibile.");
    WiFi.setAutoReconnect(false);
    WiFi.disconnect();
  }
  // Il fallback AP non equivale a una connessione al router.
  // Segnala S anche se l'AP parte o se manca una rete domestica configurata.
  segnalaRete(false);
  // Mai avviare un access point aperto o con una password pubblica di default.
  const size_t lunghezzaPassword = strlen(AP_PASSWORD);
  if (lunghezzaPassword < 8 || lunghezzaPassword > 63) {
    Serial.println("Access point non configurato: imposta una password privata (8-63 caratteri) in secrets.h.");
    WiFi.mode(WIFI_OFF);
    return false;
  }
  Serial.println("Avvio access point di ripiego.");
  WiFi.mode(WIFI_AP);
  bool ok = WiFi.softAP(AP_SSID, AP_PASSWORD, 6);
  modalitaAP = ok;
  if (ok) WiFi.setTxPower(WIFI_POWER_8_5dBm);
  return ok;
}

void stampaIndirizzo() {
  if (modalitaAP) {
    Serial.print("Rete Wi-Fi: ");
    Serial.println(AP_SSID);
    Serial.print("Apri http://");
    Serial.println(WiFi.softAPIP());
    Serial.println("Modalita AP: lo streaming richiede Internet sul browser.");
  } else if (WiFi.status() == WL_CONNECTED) {
    Serial.print("Apri http://");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("Rete Wi-Fi non connessa.");
  }
}

void aggiornaRete(uint32_t ora) {
  static uint32_t ultimaVerifica = 0;
  if (!monitorReteDomestica || ora - ultimaVerifica < INTERVALLO_WIFI_MS) return;
  ultimaVerifica = ora;
  const bool connessa = WiFi.status() == WL_CONNECTED;
  if (connessa == reteConnessa) return;
  reteConnessa = connessa;
  segnalaRete(connessa);
  if (connessa) stampaIndirizzo();  // L'IP potrebbe essere cambiato.
}

void setup() {
  const bool codaBuzzerOK = buzzer.begin();
  // Beep una sola volta all'accensione/reset, prima di rete e lettura disco.
  if (BEEP_AVVIO) {
    digitalWrite(PIN_BUZZER, HIGH);
    delay(120);
    digitalWrite(PIN_BUZZER, LOW);
  }
  Serial.begin(115200);
  delay(1500);
  if (!codaBuzzerOK) Serial.println("Attenzione: coda buzzer non disponibile.");
  pinMode(PIN_DISCO, INPUT_PULLUP);
  pinMode(PIN_FORCELLA, INPUT_PULLUP);

  decoder.begin(millis(), digitalRead(PIN_DISCO), digitalRead(PIN_FORCELLA));
  pubblicaStato(decoder.stato);
  if (xTaskCreate(letturaContatti, "FATME-input", 4096,
                  nullptr, 2, nullptr) != pdPASS) {
    Serial.println("Errore: impossibile avviare il task di lettura.");
    for (;;) delay(1000);
  }

  Serial.println("FATME Jukebox 86 - Radio V2.2 + Morse Wi-Fi");
  bool reteOK = avviaRete();
  if (!reteOK) Serial.println("Rete non disponibile. Controlla secrets.h e riavvia.");

  server.on("/", HTTP_GET, []() {
    server.sendHeader("Cache-Control", "no-store");
    server.send_P(200, "text/html; charset=utf-8", PAGINA);
  });
  server.on("/api/state", HTTP_GET, []() {
    Stato s = copiaStato();
    char json[192];
    snprintf(json, sizeof(json),
             "{\"sollevata\":%s,\"cifra\":%d,\"numero\":\"%s\","
             "\"totaleCifre\":%lu,\"revisione\":%lu}",
             s.sollevata ? "true" : "false", s.cifra, s.numero,
             (unsigned long)s.totaleCifre, (unsigned long)s.revisione);
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json", json);
  });
  server.onNotFound([]() {
    server.send(404, "text/plain; charset=utf-8", "Pagina non trovata");
  });
  server.begin();
  stampaIndirizzo();
}

void loop() {
  aggiornaRete(millis());
  server.handleClient();
  static Stato precedente;
  static bool primaLettura = true;
  static uint32_t ultimaStampaIP = millis();
  Stato s = copiaStato();
  if (primaLettura || s.revisione != precedente.revisione) {
    if (primaLettura || s.sollevata != precedente.sollevata) {
      Serial.println(s.sollevata ? "Cornetta sollevata" : "Cornetta appoggiata");
    }
    if (s.cifra >= 0 && s.totaleCifre != precedente.totaleCifre) {
      Serial.print("Cifra: ");
      Serial.println(s.cifra);
      Serial.print("Numero composto: ");
      Serial.println(s.numero);
    }
    precedente = s;
    primaLettura = false;
  }
  if (millis() - ultimaStampaIP >= 15000) {
    ultimaStampaIP = millis();
    stampaIndirizzo();
  }
  delay(2);
}
