# UNADDRESSED — firmware

Sketch Arduino per ESP32-C3: `unaddressed/unaddressed.ino`.
Versione verificata sulla scheda reale il 1 gennaio 2027 (vedi
"Verifiche fatte e limiti"). Credenziali WiFi solo segnaposto:
i valori veri stanno solo in una copia locale personale.

## Decisione sul display: TFT superfluo, OLED integrato solo macchina

Il TFT 1.8" resta fuori. La scheda disponibile pero' ha gia' un OLED
integrato da 1,3" e Guido ha chiesto di sfruttarla: controller
**SH1106 128x64**, libreria **U8g2** (HW I2C), **SDA su GPIO5, SCL su
GPIO6**, pulsante BOOT su GPIO9 — verificati sullo sketch
LEAVE ME A THOUGHT gia' caricato su quella stessa scheda, non dalla
pagina del venditore (che non dichiarava controller ne' risoluzione).

L'OLED mostra solo informazione di macchina, estremamente minimale:
nome, stato di emissione (emette / prova / silenzio / stantia), canale,
data. **Mai le frasi**: la riflessione e la poetica stanno negli SSID
emanati, nella lista WiFi del telefono; un display che mostrasse le
frasi chiuderebbe l'opera in didascalia. Contrasto tenue (25), il
display si spegne da solo dopo 2 minuti e si riaccende col pulsante
BOOT: in pubblico la macchina resta senza faccia. Con
`DISPLAY_OLED 0` lo sketch torna senza display e senza U8g2,
manutenzione solo via seriale (comandi `i` = stato, `u` = aggiorna
ora) e LED opzionale spento di default.

## Come funziona

1. All'avvio carica da LittleFS l'ultimo pacchetto valido e l'ultima
   data nota, sceglie la terzina e comincia subito a emettere:
   la presenza non aspetta la rete.
2. Emette tre beacon 802.11 grezzi con `esp_wifi_80211_tx` su
   interfaccia STA scollegata: tre SSID, tre BSSID stabili
   localmente amministrati (`02:55:4E:41:44:01/02/03`), stesso canale
   fisso (default 6), potenza ridotta (default 11 dBm), intervallo
   dichiarato 100 TU per nome (~102 ms, standard di un access point),
   tre beacon in sequenza ravvicinata a ogni intervallo. Taratura
   2027-01-01 dopo prova hardware a 30 cm: con 300 TU sfalsati Android
   mostrava i nomi intermittenti e quasi mai insieme, perche' senza
   risposte alle probe la scansione intercettava un nome alla volta.
   Sicurezza dichiarata RSN WPA2-PSK/CCMP: lucchetto nella lista,
   nessuna rete vera dietro, nessuna password puo' riuscire.
   Nessuna risposta alle probe request, niente modo promiscuo,
   nessuna raccolta di MAC o presenze: emette e non ascolta.
3. Finestra breve di aggiornamento: all'avvio (dopo ~15–20 s, se
   `AGGIORNA_ALL_AVVIO`) e ogni giorno alle 04:17 Europe/Rome, con
   riprove distanziate (6 ore, massimo 4 al giorno) se il pacchetto
   non copre oggi. Durante la finestra i beacon sono in pausa:
   interruzione di secondi o, se la WiFi non risponde, fino al
   timeout (20 s). Nella finestra: connessione STA alla WiFi
   conosciuta, data via NTP, scaricamento HTTPS del pacchetto con
   verifica del certificato radice, validazione completa,
   salvataggio in LittleFS (temporaneo, rilettura, rotazione con
   copia `.bak`), scollegamento, canale e potenza riapplicati.
4. Scelta del giorno: giorno esatto nel pacchetto; se manca,
   l'ultimo giorno passato (stantio segnalato solo in seriale);
   mai un giorno futuro anticipato. Senza data certa (niente NTP,
   niente RTC): ultima data nota persistita, altrimenti primo
   giorno del pacchetto. Il cambio terzina avviene da solo a
   mezzanotte locale se il pacchetto copre i giorni prossimi.
5. Fallimento di rete o scaricamento: resta il pacchetto precedente.
   Pacchetto scaricato non valido: rifiutato intero, resta il
   precedente. La presenza non sparisce per un fetch fallito.

### Fallback senza pacchetto: nomi di prova dichiarati

Nessuna terzina e' ancora approvata, quindi il firmware non contiene
frasi poetiche di riserva. Senza nessun pacchetto valido emette
`UNADDRESSED TEST 1/2/3`: nomi che dichiarano in chiaro lo stato di
prova, cosi' la macchina si puo' verificare in lista senza fingere
l'opera. Con `EMETTI_NOMI_DI_PROVA = false` invece tace finche' non
ha un pacchetto valido. I nomi di prova non vanno presentati come
frasi dell'opera in nessun contesto.

## Formato del pacchetto JSON

E' `prossimi.json` come lo genera il repository: pubblico, sola
lettura, nessun token sulla scheda. Massimo 31 giorni accettati
(il repository ne pubblica 14), massimo 16 KB. Esempio con nomi di
prova:

```json
{
  "stato": "pronta",
  "da": "2027-01-02",
  "giorni": [
    {"data": "2027-01-02", "id": "t001",
     "frasi": ["UNADDRESSED TEST 1", "UNADDRESSED TEST 2", "UNADDRESSED TEST 3"],
     "hash": "..."},
    {"data": "2027-01-03", "id": "t002",
     "frasi": ["UNADDRESSED TEST 4", "UNADDRESSED TEST 5", "UNADDRESSED TEST 6"],
     "hash": "..."}
  ]
}
```

Validazione sulla scheda (parser interno, nessuna libreria JSON):
`stato` esattamente `"pronta"` (un pacchetto `"in attesa"` con
`giorni` vuoti viene rifiutato e restano pacchetto precedente o
nomi di prova: la macchina non inventa nomi); 1–31 giorni; date
reali `AAAA-MM-GG` senza duplicati (ordinate dalla scheda se fuori
ordine); `id` facoltativo `[A-Za-z0-9._-]` fino a 32 caratteri;
esattamente 3 frasi per giorno, distinte, ciascuna 1–32 **byte**
UTF-8 (accentate = 2 byte), niente spazi ai bordi, niente
caratteri di controllo, UTF-8 stretto (niente overlong ne'
surrogati spaiati, escape `\uXXXX` compresi). Chiavi sconosciute
ignorate, `hash` compreso (la scheda non lo ricalcola: la
coerenza del pacchetto e' responsabilita' del repository).
Qualsiasi violazione rifiuta l'intero pacchetto.

## Parametri che Guido deve impostare

Tutti nella sezione 1 dello sketch. La copia con valori veri resta
locale e non entra nel repository.

| Parametro | Da impostare |
|---|---|
| `WIFI_SSID`, `WIFI_PASSWORD` | WiFi conosciuta per la finestra di aggiornamento |
| `URL_PACCHETTO` | URL HTTPS pubblico del pacchetto JSON |
| `CA_RADICE_PEM` | Gia' inserite le radici pubbliche ISRG Root X1 + X2 (Let's Encrypt) per `raw.githubusercontent.com`; aggiornarle se la catena ruota (niente `setInsecure` silenzioso) |
| `CANALE` | 1, 6 o 11, il meno affollato nel luogo; poi fisso |
| `POTENZA_TX_QDBM` | Potenza in unita' da 0,25 dBm (default 44 = 11 dBm): raggio come soglia formale, da tarare sul luogo |
| `BSSID` | Gia' propri e localmente amministrati; cambiarli solo consapevolmente |
| `EMETTI_NOMI_DI_PROVA` | `true` per il banco; decidere prima di un luogo vero |
| `AGGIORNA_ALL_AVVIO` | `false` se il pacchetto e' precaricato lungo e nel luogo non c'e' WiFi conosciuta |
| `ORA_AGGIORNAMENTO`, `MINUTO_AGGIORNAMENTO` | Default 04:17 Europe/Rome |
| `DISPLAY_OLED` | 1 = OLED integrato solo info macchina (default), 0 = nessun display |
| `OLED_SDA`, `OLED_SCL`, `PIN_PULSANTE` | GPIO5, GPIO6, GPIO9 sulla scheda disponibile; cambiare solo con scheda diversa |
| `OLED_CONTRASTO`, `DISPLAY_ACCESO_MS` | Contrasto tenue (25) e spegnimento automatico (2 minuti) |
| `PIN_LED`, `LED_ATTIVO_BASSO` | Solo se si vuole un LED di stato (default nessuno) |

Finche' credenziali o URL restano segnaposto, la finestra di
aggiornamento viene saltata e la macchina emette pacchetto locale o
nomi di prova. `CONSENTI_HTTP` resta `false` salvo prove locali
consapevoli.

Impostazioni scheda in Arduino IDE: ESP32-C3 (es. "ESP32C3 Dev
Module"), schema di partizione **con filesystem** (LittleFS) — lo
sketch LEAVE ME A THOUGHT sulla stessa scheda usa LittleFS senza
partizione dichiarata nel codice, quindi schema di default con
filesystem — "USB CDC On Boot" **Enabled** (verificato: senza, il monitor
seriale via USB resta vuoto). Libreria U8g2 richiesta se `DISPLAY_OLED 1`. Al primo avvio
`LittleFS.begin(true)` formatta la partizione filesystem se non e'
montabile.

## Verifiche fatte e limiti dichiarati

- **Verificato sulla macchina il 1 gennaio 2027.** Sketch compilato
  e caricato sulla scheda ESP32-C3 con OLED SH1106: nomi di prova e
  poi terzina vera in lista WiFi Android con lucchetto, OLED con sole
  informazioni di macchina e spegnimento dopo 2 minuti, scaricamento
  HTTPS del pacchetto di 14 giorni da questo repository e cambio
  terzina. Resta da osservare iOS e la stabilita' su piu' giorni.
  Prima, compilato e testato su host con mock delle API Arduino/ESP-IDF
  (`g++ -std=c++17 -Wall -Wextra`, nessun warning): parser del
  pacchetto (accenti, escape `\u`, rifiuti: stato non pronta, data
  impossibile, duplicati, 33 byte, spazi ai bordi, surrogati
  spaiati, residui), validazione UTF-8/byte, struttura del frame
  beacon (broadcast, SA/BSSID, intervallo, capacita' con Privacy,
  IE SSID, RSN WPA2-PSK in coda, sequenza che incrementa).
- `esp_wifi_80211_tx(WIFI_IF_STA, ...)` trasmette con la STA
  scollegata sul core installato (verificato 1 gennaio 2027):
  Android mostra i tre nomi con lucchetto, insieme per lunghi tratti
  a 30 cm e a circa 3 m, con qualche caduta tra scansioni. iOS
  ancora da osservare.
- Senza risposte alle probe la scoperta puo' essere piu' lenta o
  irregolare in lista: e' il prezzo dichiarato di "emette e non
  ascolta", da osservare dal vivo prima di correggerlo.
- Il certificato radice va preso dall'host reale al momento
  dell'installazione e puo' ruotare: se ruota, lo scaricamento
  fallisce in modo sicuro e resta il pacchetto locale, ma va
  aggiornato il firmware. E' il punto fragile noto della finestra
  HTTPS senza bundle CA.
- Salvataggio "quasi atomico": temporaneo + rilettura + rotazione
  con `.bak`; un taglio di corrente nell'istante della rotazione
  puo' lasciare solo il `.bak`, che all'avvio viene usato. Non e'
  una garanzia transazionale.
- Orologio: niente RTC. Senza NTP all'avvio la data e' l'ultima
  nota; una macchina spenta per giorni e riaccesa senza rete emette
  la terzina dell'ultima data nota finche' non ottiene la data.
- In luogo pubblico o altrui serve il permesso di chi ospita; mai
  impersonare reti esistenti; tre soli nomi, ritmo ordinario,
  potenza ordinaria o ridotta.

## Prova minima consigliata

1. Caricare lo sketch cosi' com'e' (segnaposto): devono comparire
   `UNADDRESSED TEST 1/2/3` con lucchetto su Android e iOS, canale
   e potenza come impostati; seriale `i` per lo stato.
2. Osservare comparsa, permanenza, ordine in lista e comportamento
   al tocco (richiesta password, nessuna riuscita) per una sera;
   verificare che le reti domestiche non ne risentano.
3. Tarare canale e potenza sul luogo (raggio = soglia formale).
4. Solo dopo: credenziali solo nella copia locale (CA gia' nello
   sketch), verifica finestra di aggiornamento e fallback staccando
   la rete.
