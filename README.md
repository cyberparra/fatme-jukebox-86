# FATME Jukebox 86

Un vecchio telefono SIP FATME E65 trasformato in un jukebox Wi-Fi, conservando il disco combinatore e il meccanismo della cornetta. Il progetto usa una **ESP32-C3 Super Mini** e un buzzer attivo BPT-14X. Le webradio si ascoltano dallo smartphone o dal PC, senza utilizzare l'altoparlante della cornetta.

**Versione: 2.2 (in prova)** — aggiunge notifiche Wi-Fi in codice Morse al prototipo 2.1. La variante pubblicabile separa le credenziali Wi-Fi dal sorgente; questa versione richiede ancora una prova sul C3 reale.

## Come funziona

![Schema concettuale del FATME Jukebox 86](docs/schema-concettuale.svg)

- Sollevare la cornetta per abilitare il disco.
- Comporre un numero da **1 a 9** per selezionare una webradio.
- Comporre **0** oppure riagganciare per interrompere la riproduzione.
- Il buzzer conferma gli eventi locali e lo stato della connessione Wi-Fi, anche senza browser aperto.
- La pagina web è ospitata sul C3. Il browser interroga l'endpoint locale `/api/state` circa ogni 350 ms a richiesta completata.
- Lo smartphone o il PC scarica direttamente il flusso audio da Internet. Il C3 non decodifica l'audio.

## Hardware

| Componente | Funzione |
|---|---|
| Telefono SIP FATME E65 | Controlli meccanici originali |
| ESP32-C3 Super Mini | Decodifica impulsi, Wi-Fi e web server |
| Buzzer BESTAR BPT-14X | Segnalazione acustica locale |
| Cavo USB-C e alimentazione USB 5 V | Alimentazione della scheda |
| Cavetti, morsetti e multimetro | Collegamenti e verifiche |
| Router Wi-Fi 2,4 GHz | Rete locale e accesso a Internet |
| Smartphone / tablet / PC | Interfaccia web e riproduzione |

## Collegamenti elettrici

I colori indicati sono quelli del prototipo FATME documentato qui: **verificare sempre i contatti con il multimetro** prima di usare questa piedinatura su un altro esemplare.

| Origine | Filo / terminale | Destinazione |
|---|---|---|
| Disco combinatore isolato | Bianco | GPIO 4 |
| Disco combinatore isolato | Rosso | GND |
| Contatto meccanico della forcella | Morsetto bianco | GPIO 5 |
| Contatto meccanico della forcella | Morsetto blu | GND |
| Buzzer attivo BPT-14X | Positivo (+) | GPIO 6 |
| Buzzer attivo BPT-14X | Negativo (−) | GND |
| ESP32-C3 | Connettore USB-C | Alimentazione USB 5 V |

Tutte le masse sono comuni. Il firmware abilita le resistenze di pull-up interne sui GPIO 4 e 5. Il disco normalmente chiuso genera impulsi di apertura; dieci impulsi corrispondono alla cifra 0. La forcella è LOW con la cornetta appoggiata e HIGH con la cornetta sollevata.

Il buzzer del prototipo funziona a 3,3 V; verificare che l'assorbimento misurato in serie sia compatibile con il GPIO (il BPT-14X è specificato a 7 mA). Se il dispositivo richiede più corrente, una tensione superiore o presenta un tipo diverso, utilizzare un driver/transistor adeguato invece di collegarlo direttamente al pin.

> [!WARNING]
> Scollegare completamente il telefono dalla linea telefonica e isolare i contatti usati dalla circuiteria originale. Non collegare la vecchia suoneria elettromeccanica, la linea telefonica o tensioni di 5 V/12 V direttamente ai GPIO. La suoneria originale e le capsule audio sono conservate ma non utilizzate in questa versione.

## Firmware e configurazione privata

### 1. Preparare Arduino IDE

- Installare **Arduino IDE** e il pacchetto schede **esp32 by Espressif Systems**.
- Selezionare **ESP32C3 Dev Module**.
- Impostare **USB CDC On Boot: Enabled**.
- Monitor seriale: **115200 baud**.
- Non sono necessarie librerie extra oltre al core Arduino-ESP32 (`WiFi.h`, `WebServer.h`, FreeRTOS).

### 2. Impostare il Wi-Fi senza pubblicare le password

Nella cartella [firmware/FATME_Jukebox_86](firmware/FATME_Jukebox_86), copiare `secrets.example.h` con il nome `secrets.h`:

```bash
cd firmware/FATME_Jukebox_86
cp secrets.example.h secrets.h
```

In Windows si può fare la stessa copia con Esplora file. Modificare **solo** il file privato `secrets.h`:

```cpp
#define FATME_WIFI_SSID "NOME_DELLA_TUA_RETE"
#define FATME_WIFI_PASSWORD "LA_TUA_PASSWORD"
#define FATME_AP_SSID "FATME-Jukebox-86"
#define FATME_AP_PASSWORD ""  // Facoltativa; lascia vuoto per disabilitare AP.
```

I valori sopra sono esempi, non credenziali reali. Se si desidera una rete di ripiego, impostare una password privata di 8–63 caratteri in `FATME_AP_PASSWORD`. Se manca il file locale, il firmware segnala cosa fare in fase di compilazione.

**Mai caricare `secrets.h` o il firmware compilato su GitHub**: le credenziali possono essere incluse nel binario. Il file `.gitignore` esclude questi file dal normale flusso Git; un caricamento manuale via browser non applica automaticamente tale protezione.

### 3. Caricare il programma

Aprire [FATME_Jukebox_86.ino](firmware/FATME_Jukebox_86/FATME_Jukebox_86.ino), collegare il C3 via USB e caricare lo sketch.

La potenza Wi-Fi è limitata a **8,5 dBm** tramite `WiFi.setTxPower(WIFI_POWER_8_5dBm)`: questa impostazione ha risolto i problemi di autenticazione riscontrati con il Super Mini del prototipo.

### 4. Usare il jukebox

1. Aprire il monitor seriale e attendere l'indirizzo IP assegnato alla scheda.
2. Collegare smartphone o PC alla stessa rete locale.
3. Aprire `http://<IP-DEL-C3>/` nel browser.
4. Sollevare la cornetta e comporre una cifra.
5. Se l'autoplay viene bloccato, premere **Ascolta** sulla pagina.
6. Lasciare la pagina aperta durante l'uso.

La rete di ripiego AP, se abilitata, serve per raggiungere la pagina all'indirizzo `http://192.168.4.1/`; il browser deve comunque avere accesso a Internet per riprodurre le radio. Il server è progettato per la rete locale, senza autenticazione applicativa: non esporre la porta 80 su Internet.

## Stazioni preimpostate

| Cifra | Stazione | Genere |
|---:|---|---|
| 1 | Underground 80s | Anni '80, new wave |
| 2 | Virgin Radio | Rock |
| 3 | Radio 105 | Pop e hit |
| 4 | Radio Monte Carlo | Chill e soul |
| 5 | R101 | Pop |
| 6 | Radio Subasio | Musica italiana e pop |
| 7 | Radio Swiss Jazz | Jazz |
| 8 | Groove Salad | Ambient, downtempo |
| 9 | Secret Agent | Lounge |
| 0 | Stop | Arresto riproduzione |

Le stazioni si modificano nell'array JavaScript `stations` incorporato nello sketch. È possibile sostituire i nomi e gli URL con altri flussi audio compatibili con il browser. Le radio e i contenuti restano dei rispettivi titolari; gli URL pubblici possono cambiare o essere limitati geograficamente.

## Buzzer

| Evento | Segnale |
|---|---|
| Accensione / reset | Un beep da 120 ms |
| Cornetta sollevata | Due beep da 100 ms, intervallo 100 ms |
| Cifra riconosciuta | Un beep da 60 ms |
| Cornetta appoggiata | Un beep da 180 ms |
| Connessione Wi-Fi riuscita / ripristinata | C (`-.-.`): lungo, corto, lungo, corto |
| Perdita Wi-Fi / timeout iniziale (25 s) | S (`...`): tre beep corti |

I segnali Morse usano un punto da 120 ms, una linea da 360 ms e pause interne da 120 ms. Gli eventi sono accodati in ordine di arrivo, separati da 360 ms di silenzio: non si interrompono tra loro e non bloccano la lettura del disco. Il beep iniziale resta indipendente, prima dell'inizializzazione.

I sei segnali si possono disabilitare singolarmente con `BEEP_AVVIO`, `BEEP_SOLLEVATA`, `BEEP_CIFRA`, `BEEP_RIAGGANCIO`, `BEEP_WIFI_CONNESSO` e `BEEP_WIFI_PERSO`.

### Notifiche Wi-Fi

- All'avvio, il C3 tenta la connessione alla rete domestica per un massimo di 25 secondi. Il Morse **C** indica l'avvenuta connessione al router; il Morse **S** indica il timeout o la mancanza di una rete configurata.
- Dopo una connessione riuscita, lo stato viene controllato circa ogni 250 ms e la riconnessione automatica è abilitata. Il Morse **S** suona solo quando la connessione risulta persa; quando torna, suona **C**. Il buzzer non ripete l'avviso finché lo stato non cambia.
- Se il primo tentativo fallisce, rimane il comportamento originale: access point di ripiego se configurato, altrimenti Wi-Fi spento. Anche se l'AP si avvia, suona **S** (non è una connessione al router); riavviare il C3 per riprovare la rete domestica.
- Il Morse segnala la connessione Wi-Fi del C3, non la disponibilità di Internet o dello streaming radio.
- La coda è limitata a 16 eventi; in caso di sovraccarico un segnale può essere scartato senza bloccare il disco.

## Risoluzione problemi

- **Nessun output seriale:** controllare USB CDC On Boot, porta e velocità del monitor seriale; premere RESET.
- **Wi-Fi non connesso:** verificare configurazione privata, rete 2,4 GHz e segnale; conservare la limitazione TX a 8,5 dBm sul Super Mini del prototipo.
- **Pagina non visibile:** usare l'IP aggiornato dal monitor seriale e verificare che il dispositivo sia sulla stessa LAN, senza isolamento tra client.
- **Nessun audio:** verificare Internet sul dispositivo, premere Ascolta e controllare che lo stream della stazione sia ancora disponibile.
- **Buzzer non udibile:** controllare polarità e tensione con il multimetro. Non superare la tensione e la corrente ammissibili dal GPIO.

## Stato del progetto

- [x] Lettura disco e cornetta, test su Arduino UNO R4 WiFi e migrazione a ESP32-C3.
- [x] Web server, connessione alla LAN e nove webradio funzionanti sul prototipo.
- [x] Buzzer con conferma evento e beep di accensione.
- [ ] Notifiche Wi-Fi C/S in Morse (V2.2: da verificare su hardware).
- [x] Separazione credenziali e documentazione per la pubblicazione.
- [ ] Configurazione delle stazioni dalla pagina web e memoria persistente.
- [ ] Eventuale recupero del suono della campanella meccanica mediante un circuito dedicato o azionamento a bassa tensione.

La variante con `secrets.h` e le notifiche Morse V2.2 va caricata e verificata sulla scheda. Il decoder e il player restano invariati.

## Struttura del repository

```text
fatme-jukebox-86/
├── README.md
├── LICENSE
├── .gitignore
├── docs/
│   └── schema-concettuale.svg
└── firmware/
    └── FATME_Jukebox_86/
        ├── FATME_Jukebox_86.ino
        └── secrets.example.h
```

Il file locale `secrets.h` non fa parte del repository.

## Riferimenti tecnici

- [ESP32-C3 — datasheet Espressif](https://documentation.espressif.com/ESP32-C3_Datasheet_en.pdf)
- [BESTAR BPT-14X — datasheet](https://ormix.lv/en/catalog/showpdf/name/0f11f020ce7612aa8d92685aa56c2ac0.PDF)
- [MDN — politiche di autoplay audio](https://developer.mozilla.org/en-US/docs/Web/Media/Guides/Autoplay)

## Licenza

Il codice e la documentazione originali del progetto sono distribuiti con la [licenza MIT](LICENSE). È possibile utilizzarli, modificarli e ridistribuirli conservando le note di copyright e di licenza, senza garanzia.

I marchi, le stazioni radio e i contenuti audio di terzi non sono coperti dalla licenza del progetto.
