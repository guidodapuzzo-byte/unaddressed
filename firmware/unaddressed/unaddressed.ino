/*
  UNADDRESSED — Guido D'Apuzzo / Nymorix
  Firmware ESP32-C3 (Arduino-ESP32), prima versione da banco.

  Che cosa fa la macchina
  -----------------------
  Emette tre nomi SSID fantasma con beacon 802.11 grezzi
  (esp_wifi_80211_tx), BSSID stabili localmente amministrati, canale
  fisso, potenza ridotta, sicurezza dichiarata WPA2-PSK (lucchetto):
  nessuna rete vera dietro i nomi, nessuna password puo' riuscire.
  Non risponde alle probe request, non ascolta in promiscuo, non
  raccoglie MAC ne' presenze. Emette e basta.

  Una volta al giorno (e all'avvio, se serve) apre una breve finestra
  in modalita' stazione: si collega alla WiFi conosciuta, prende la
  data via NTP, scarica in HTTPS un pacchetto JSON di terzine
  (oggi + giorni prossimi), lo valida, lo salva in LittleFS, si
  scollega e riprende i beacon sullo stesso canale. Durante la
  finestra i beacon sono in pausa: interruzione breve, dichiarata.

  Se rete o scaricamento falliscono, restano le frasi salvate; il
  pacchetto locale fa avanzare i giorni da solo. Se non c'e' nessun
  pacchetto valido (primo avvio, memoria vuota), emette tre nomi di
  PROVA dichiarati come tali: nessuna frase poetica di riserva e'
  approvata, e la presenza non sparisce in silenzio. Vedi
  EMETTI_NOMI_DI_PROVA nei parametri.

  Display: nessuno. Il TFT e' giudicato superfluo per questa opera:
  l'opera sta nella lista WiFi del telefono, un display sulla
  macchina la chiuderebbe in didascalia. Manutenzione solo via
  seriale (comandi 'i' e 'u') e, volendo, un LED. Nessun codice TFT,
  nessuna libreria, nessun pin impegnato. Motivazione nel README.

  Nessuna dipendenza esterna oltre al core Arduino-ESP32:
  il JSON del pacchetto e' letto da un parser minimo interno, con
  validazione completa prima del salvataggio.

  ATTENZIONE: credenziali e URL qui sotto sono segnaposto. La copia
  con i valori veri resta locale e non entra nel repository.
*/

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <LittleFS.h>
#include <esp_wifi.h>
#include <esp_timer.h>
#include <time.h>
#include <string.h>
#include <stdint.h>

// =====================================================================
// 1. PARAMETRI — gli unici valori che Guido deve impostare
// =====================================================================

// --- Rete conosciuta per la finestra di aggiornamento (segna­posto) ---
static const char* WIFI_SSID     = "DA_IMPOSTARE";
static const char* WIFI_PASSWORD = "DA_IMPOSTARE";

// --- Pacchetto JSON pubblico (sola lettura, nessun token) ---
// Esempio di forma attesa: vedi firmware/README.md.
// Finche' resta il segnaposto, la macchina non tenta scaricamenti.
static const char* URL_PACCHETTO =
    "https://raw.githubusercontent.com/guidodapuzzo-byte/unaddressed/main/prossimi.json";

// Certificato radice (PEM) dell'host che serve il pacchetto, per la
// verifica TLS. Finche' e' vuoto, lo scaricamento HTTPS viene rifiutato
// (niente setInsecure silenzioso): la presenza continua col pacchetto
// locale o coi nomi di prova. Incollare qui la CA radice dell'host
// (per GitHub Pages / raw.githubusercontent.com va verificata al
// momento dell'installazione: le CA ruotano).
static const char* CA_RADICE_PEM = "";

// Consenti HTTP in chiaro solo per prove locali consapevoli.
// Default: no.
static const bool CONSENTI_HTTP = false;

// --- Radio dei beacon ---
static const uint8_t CANALE = 6;              // fisso: 1, 6 oppure 11
static const int8_t  POTENZA_TX_QDBM = 44;    // unita' 0,25 dBm: 44 = 11 dBm
                                              // (ridotta; max tipico ~84 = 21 dBm)
static const uint16_t INTERVALLO_BEACON_TU = 300;  // per nome: 300 TU ~ 307 ms
                                                   // i tre nomi sono sfalsati di 1/3

// BSSID stabili, localmente amministrati (primo byte 0x02: unicast,
// amministrazione locale), propri, mai di reti reali vicine.
// "UNAD" = 55 4E 41 44. Cambiarli solo consapevolmente: sono
// l'identita' radio dei tre nomi; cambiarli li fa sembrare nuovi.
static const uint8_t BSSID[3][6] = {
  {0x02, 0x55, 0x4E, 0x41, 0x44, 0x01},
  {0x02, 0x55, 0x4E, 0x41, 0x44, 0x02},
  {0x02, 0x55, 0x4E, 0x41, 0x44, 0x03},
};

// --- Nomi di prova (fallback senza pacchetto) ---
// Non sono frasi dell'opera e non vanno pubblicati come tali: dicono
// in chiaro che la macchina e' in prova. Sostituibili solo con nomi
// altrettanto dichiarati, oppure spegnibili: con false, senza
// pacchetto valido la macchina tace finche' non ne scarica uno.
static const bool EMETTI_NOMI_DI_PROVA = true;
static const char* NOMI_DI_PROVA[3] = {
  "UNADDRESSED TEST 1",
  "UNADDRESSED TEST 2",
  "UNADDRESSED TEST 3",
};

// --- Aggiornamento ---
static const uint8_t ORA_AGGIORNAMENTO   = 4;    // ora locale Europe/Rome
static const uint8_t MINUTO_AGGIORNAMENTO = 17;  // sfalsato dai minuti pieni
static const bool AGGIORNA_ALL_AVVIO = true;     // finestra breve a ogni avvio
                                                 // (serve anche per la data NTP);
                                                 // false se pacchetto lungo precaricato
static const uint32_t RITARDO_AVVIO_MS = 15000;  // prima emette, poi aggiorna
static const uint32_t TIMEOUT_WIFI_MS  = 20000;
static const uint32_t TIMEOUT_HTTP_MS  = 15000;
static const uint32_t ATTESA_NTP_MS    = 8000;
static const uint32_t INTERVALLO_RIPROVA_MS = 6UL * 60UL * 60UL * 1000UL;
static const uint8_t  MAX_TENTATIVI_GIORNO = 4;

// --- Pacchetto e memoria ---
static const uint8_t  MAX_GIORNI_PACCHETTO = 31;
static const size_t   MAX_BYTE_PACCHETTO   = 16384;
static const bool FORMATTA_SE_MONTA_FALLISCE = true;  // solo primo uso / guasto FS

// --- Segnalazione locale minima ---
static const int PIN_LED = -1;          // -1 = nessun LED (default)
static const bool LED_ATTIVO_BASSO = true;  // molte C3 SuperMini: LED su GPIO8 attivo basso
static const uint32_t VELOCITA_SERIALE = 115200;

// Fuso Europe/Rome con ora legale (regola POSIX).
static const char* FUSO_ORARIO = "CET-1CEST,M3.5.0,M10.5.0/3";

// =====================================================================
// 2. STRUTTURE E STATO
// =====================================================================

struct Giorno {
  char data[11];      // "AAAA-MM-GG"
  char id[33];        // id terzina, facoltativo ("" se assente)
  String ssid[3];
};

static Giorno pacchetto[MAX_GIORNI_PACCHETTO];
static uint8_t giorniPacchetto = 0;
static bool pacchettoValido = false;

static String ssidCorrenti[3];
static char dataCorrente[11] = "";     // data della terzina emessa
static char idCorrente[33] = "";
static bool emetteNomiDiProva = true;
static bool terzinaStantia = false;    // data emessa < oggi (solo seriale)

static char ultimaDataNota[11] = "";   // persistita in LittleFS
static bool orologioValido = false;

static uint16_t sequenza[3] = {0, 0, 0};
static uint8_t prossimoBeacon = 0;
static uint32_t ultimoBeaconMs = 0;
static uint32_t ultimoControlloMs = 0;
static uint32_t ultimoTentativoMs = 0;
static bool tentativoFatto = false;
static uint8_t tentativiOggi = 0;
static char dataTentativi[11] = "";
static bool aggiornamentoInCorso = false;
static uint32_t avvioMs = 0;

static const char* FILE_PACCHETTO = "/pacchetto.json";
static const char* FILE_PACCHETTO_TMP = "/pacchetto.tmp";
static const char* FILE_PACCHETTO_BAK = "/pacchetto.bak";
static const char* FILE_STATO = "/stato.txt";
static const char* FILE_STATO_TMP = "/stato.tmp";

// =====================================================================
// 3. UTILITA' — date, UTF-8, validazione SSID
// =====================================================================

static bool annoBisestile(int a) {
  return (a % 4 == 0 && a % 100 != 0) || (a % 400 == 0);
}

// Formato stretto AAAA-MM-GG, data reale.
static bool dataValida(const char* s) {
  if (!s || strlen(s) != 10 || s[4] != '-' || s[7] != '-') return false;
  for (int i = 0; i < 10; i++) {
    if (i == 4 || i == 7) continue;
    if (s[i] < '0' || s[i] > '9') return false;
  }
  int anno = (s[0]-'0')*1000 + (s[1]-'0')*100 + (s[2]-'0')*10 + (s[3]-'0');
  int mese = (s[5]-'0')*10 + (s[6]-'0');
  int giorno = (s[8]-'0')*10 + (s[9]-'0');
  if (anno < 2024 || anno > 2100 || mese < 1 || mese > 12) return false;
  static const uint8_t giorniMese[12] =
      {31,28,31,30,31,30,31,31,30,31,30,31};
  int maxG = giorniMese[mese-1] + (mese == 2 && annoBisestile(anno) ? 1 : 0);
  return giorno >= 1 && giorno <= maxG;
}

// UTF-8 stretto: niente overlong, niente surrogati, niente oltre
// U+10FFFF, niente caratteri di controllo ne' DEL.
static bool utf8Valido(const String& s) {
  const uint8_t* p = (const uint8_t*)s.c_str();
  size_t n = s.length(), i = 0;
  while (i < n) {
    uint8_t c = p[i];
    if (c < 0x20 || c == 0x7F) return false;
    if (c < 0x80) { i++; continue; }
    uint32_t cp; size_t extra;
    if ((c & 0xE0) == 0xC0)      { cp = c & 0x1F; extra = 1; if (cp < 2) return false; }
    else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
    else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
    else return false;
    if (i + extra >= n) return false;  // sequenza troncata
    for (size_t k = 1; k <= extra; k++) {
      uint8_t cc = p[i + k];
      if ((cc & 0xC0) != 0x80) return false;
      cp = (cp << 6) | (cc & 0x3F);
    }
    if (extra == 2 && cp < 0x800) return false;
    if (extra == 3 && cp < 0x10000) return false;
    if (cp > 0x10FFFF) return false;
    if (cp >= 0xD800 && cp <= 0xDFFF) return false;
    i += extra + 1;
  }
  return i == n;
}

// Regola SSID: 1..32 BYTE UTF-8 (accentate = 2 byte), niente spazi
// ai bordi, UTF-8 valido, niente controlli.
static bool ssidValido(const String& s) {
  size_t n = s.length();
  if (n < 1 || n > 32) return false;
  if (s[0] == ' ' || s[n-1] == ' ') return false;
  return utf8Valido(s);
}

static bool idValido(const char* s) {
  size_t n = strlen(s);
  if (n > 32) return false;
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
    if (!ok) return false;
  }
  return true;
}

static bool bssidValido(const uint8_t b[6]) {
  // Unicast (bit0 = 0) e localmente amministrato (bit1 = 1), non nullo.
  if (b[0] & 0x01) return false;
  if (!(b[0] & 0x02)) return false;
  bool tuttoZero = true;
  for (int i = 0; i < 6; i++) if (b[i]) tuttoZero = false;
  return !tuttoZero;
}

// =====================================================================
// 4. PARSER JSON MINIMO DEL PACCHETTO (nessuna libreria esterna)
//    Forma attesa: quella di prossimi.json generato dal repository:
//    {"stato":"pronta","da":"2027-01-02","giorni":[
//      {"data":"2027-01-02","id":"t001","frasi":["...","...","..."],
//       "hash":"..."}, ... ]}
//    Chiavi sconosciute ignorate (hash compreso); tutto il resto e'
//    stretto: stato "pronta", 1..31 giorni, date reali senza duplicati,
//    esattamente
//    3 SSID validi e distinti per giorno. Se qualcosa non torna,
//    l'intero pacchetto viene rifiutato e resta quello precedente.
// =====================================================================

struct Parser {
  const char* p;
  const char* fine;

  void saltaSpazi() {
    while (p < fine && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
  }
  bool consuma(char c) {
    saltaSpazi();
    if (p < fine && *p == c) { p++; return true; }
    return false;
  }
  bool attesa(char c) { return consuma(c); }

  static void aggiungiUtf8(String& out, uint32_t cp) {
    if (cp < 0x80) {
      out += (char)cp;
    } else if (cp < 0x800) {
      out += (char)(0xC0 | (cp >> 6));
      out += (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      out += (char)(0xE0 | (cp >> 12));
      out += (char)(0x80 | ((cp >> 6) & 0x3F));
      out += (char)(0x80 | (cp & 0x3F));
    } else {
      out += (char)(0xF0 | (cp >> 18));
      out += (char)(0x80 | ((cp >> 12) & 0x3F));
      out += (char)(0x80 | ((cp >> 6) & 0x3F));
      out += (char)(0x80 | (cp & 0x3F));
    }
  }

  bool leggiHex4(uint32_t& v) {
    if (fine - p < 4) return false;
    v = 0;
    for (int i = 0; i < 4; i++) {
      char c = *p++;
      v <<= 4;
      if (c >= '0' && c <= '9') v |= (uint32_t)(c - '0');
      else if (c >= 'a' && c <= 'f') v |= (uint32_t)(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') v |= (uint32_t)(c - 'A' + 10);
      else return false;
    }
    return true;
  }

  // Stringa JSON con escape, inclusi \uXXXX e coppie surrogate.
  // Rifiuta controlli grezzi e surrogati spaiati.
  bool stringa(String& out) {
    saltaSpazi();
    if (p >= fine || *p != '"') return false;
    p++;
    out = "";
    while (p < fine) {
      uint8_t c = (uint8_t)*p++;
      if (c == '"') return true;
      if (c < 0x20) return false;
      if (c != '\\') { out += (char)c; continue; }
      if (p >= fine) return false;
      char e = *p++;
      switch (e) {
        case '"':  out += '"';  break;
        case '\\': out += '\\'; break;
        case '/':  out += '/';  break;
        case 'b':  out += '\b'; break;
        case 'f':  out += '\f'; break;
        case 'n':  out += '\n'; break;
        case 'r':  out += '\r'; break;
        case 't':  out += '\t'; break;
        case 'u': {
          uint32_t cp;
          if (!leggiHex4(cp)) return false;
          if (cp >= 0xD800 && cp <= 0xDBFF) {
            if (fine - p < 6 || p[0] != '\\' || p[1] != 'u') return false;
            p += 2;
            uint32_t basso;
            if (!leggiHex4(basso)) return false;
            if (basso < 0xDC00 || basso > 0xDFFF) return false;
            cp = 0x10000 + ((cp - 0xD800) << 10) + (basso - 0xDC00);
          } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
            return false;
          }
          aggiungiUtf8(out, cp);
          break;
        }
        default: return false;
      }
      if (out.length() > 512) return false;  // tetto anti-abuso
    }
    return false;
  }


  // Salta un valore qualsiasi (per chiavi sconosciute), profondita' limitata.
  bool saltaValore(int profondita) {
    if (profondita > 8) return false;
    saltaSpazi();
    if (p >= fine) return false;
    if (*p == '"') { String tmp; return stringa(tmp); }
    if (*p == '{') {
      p++;
      if (consuma('}')) return true;
      while (true) {
        String chiave;
        if (!stringa(chiave)) return false;
        if (!attesa(':')) return false;
        if (!saltaValore(profondita + 1)) return false;
        if (consuma(',')) continue;
        return consuma('}');
      }
    }
    if (*p == '[') {
      p++;
      if (consuma(']')) return true;
      while (true) {
        if (!saltaValore(profondita + 1)) return false;
        if (consuma(',')) continue;
        return consuma(']');
      }
    }
    // true / false / null / numero, in forma stretta
    if (fine - p >= 4 && strncmp(p, "true", 4) == 0) { p += 4; return true; }
    if (fine - p >= 5 && strncmp(p, "false", 5) == 0) { p += 5; return true; }
    if (fine - p >= 4 && strncmp(p, "null", 4) == 0) { p += 4; return true; }
    const char* inizio = p;
    if (p < fine && *p == '-') p++;
    bool cifre = false;
    while (p < fine && *p >= '0' && *p <= '9') { p++; cifre = true; }
    if (p < fine && *p == '.') {
      p++;
      bool frazione = false;
      while (p < fine && *p >= '0' && *p <= '9') { p++; frazione = true; }
      if (!frazione) return false;
    }
    if (p < fine && (*p == 'e' || *p == 'E')) {
      p++;
      if (p < fine && (*p == '+' || *p == '-')) p++;
      bool esponente = false;
      while (p < fine && *p >= '0' && *p <= '9') { p++; esponente = true; }
      if (!esponente) return false;
    }
    return cifre && p > inizio;
  }
};

static bool analizzaGiorno(Parser& ps, Giorno& g) {
  g.data[0] = '\0';
  g.id[0] = '\0';
  for (int i = 0; i < 3; i++) g.ssid[i] = "";
  bool haData = false, haSsid = false;
  if (!ps.attesa('{')) return false;
  if (ps.consuma('}')) return false;
  while (true) {
    String chiave;
    if (!ps.stringa(chiave)) return false;
    if (!ps.attesa(':')) return false;
    if (chiave == "data") {
      if (haData) return false;
      String v;
      if (!ps.stringa(v) || v.length() != 10) return false;
      strncpy(g.data, v.c_str(), sizeof(g.data) - 1);
      g.data[sizeof(g.data) - 1] = '\0';
      haData = true;
    } else if (chiave == "id") {
      String v;
      if (!ps.stringa(v) || v.length() > 32) return false;
      strncpy(g.id, v.c_str(), sizeof(g.id) - 1);
      g.id[sizeof(g.id) - 1] = '\0';
    } else if (chiave == "frasi") {
      if (haSsid) return false;
      if (!ps.attesa('[')) return false;
      for (int i = 0; i < 3; i++) {
        if (i > 0 && !ps.attesa(',')) return false;
        if (!ps.stringa(g.ssid[i])) return false;
      }
      if (!ps.attesa(']')) return false;  // esattamente 3
      haSsid = true;
    } else {
      if (!ps.saltaValore(0)) return false;
    }
    if (ps.consuma(',')) continue;
    if (ps.consuma('}')) break;
    return false;
  }
  if (!haData || !haSsid) return false;
  if (!dataValida(g.data) || !idValido(g.id)) return false;
  for (int i = 0; i < 3; i++) if (!ssidValido(g.ssid[i])) return false;
  if (g.ssid[0] == g.ssid[1] || g.ssid[0] == g.ssid[2] ||
      g.ssid[1] == g.ssid[2]) return false;
  return true;
}

// Analizza e valida l'intero pacchetto in un buffer temporaneo;
// lo installa solo se tutto torna. Ritorna il numero di giorni, 0 se rifiutato.
static uint8_t analizzaPacchetto(const String& testo, Giorno* dest) {
  Parser ps{testo.c_str(), testo.c_str() + testo.length()};
  bool haStato = false, haGiorni = false;
  uint8_t n = 0;
  if (!ps.attesa('{')) return 0;
  if (ps.consuma('}')) return 0;
  while (true) {
    String chiave;
    if (!ps.stringa(chiave)) return 0;
    if (!ps.attesa(':')) return 0;
    if (chiave == "stato") {
      if (haStato) return 0;
      String v;
      if (!ps.stringa(v) || v != "pronta") return 0;
      haStato = true;
    } else if (chiave == "da") {
      String v;
      if (!ps.stringa(v) || !dataValida(v.c_str())) return 0;
    } else if (chiave == "giorni") {
      if (haGiorni) return 0;
      if (!ps.attesa('[')) return 0;
      if (ps.consuma(']')) return 0;  // almeno un giorno
      while (true) {
        if (n >= MAX_GIORNI_PACCHETTO) return 0;
        if (!analizzaGiorno(ps, dest[n])) return 0;
        n++;
        if (ps.consuma(',')) continue;
        if (ps.consuma(']')) break;
        return 0;
      }
      haGiorni = true;
    } else {
      if (!ps.saltaValore(0)) return 0;
    }
    if (ps.consuma(',')) continue;
    if (ps.consuma('}')) break;
    return 0;
  }
  ps.saltaSpazi();
  if (ps.p != ps.fine) return 0;          // niente residui
  if (!haStato || !haGiorni || n == 0) return 0;
  // Ordina per data (ordinamento semplice, n <= 31) e rifiuta duplicati.
  for (uint8_t i = 1; i < n; i++) {
    Giorno tmp = dest[i];
    int j = (int)i - 1;
    while (j >= 0 && strcmp(dest[j].data, tmp.data) > 0) {
      dest[j + 1] = dest[j];
      j--;
    }
    dest[j + 1] = tmp;
  }
  for (uint8_t i = 1; i < n; i++) {
    if (strcmp(dest[i-1].data, dest[i].data) == 0) return 0;
  }
  return n;
}

// =====================================================================
// 5. MEMORIA LOCALE (LittleFS) — salvataggio quasi atomico
//    Scrive su .tmp, poi ruota: pacchetto.json -> .bak, .tmp ->
//    pacchetto.json. Se qualcosa si interrompe, all'avvio si prova
//    prima pacchetto.json, poi .bak. Mai un file a meta' in uso.
// =====================================================================

static bool leggiFile(const char* percorso, String& out) {
  File f = LittleFS.open(percorso, "r");
  if (!f) return false;
  size_t dim = f.size();
  if (dim == 0 || dim > MAX_BYTE_PACCHETTO) { f.close(); return false; }
  out = "";
  out.reserve(dim);
  uint8_t buf[512];
  while (f.available()) {
    size_t letti = f.read(buf, sizeof(buf));
    if (letti == 0) break;
    for (size_t i = 0; i < letti; i++) out += (char)buf[i];
    if (out.length() > MAX_BYTE_PACCHETTO) { f.close(); return false; }
  }
  f.close();
  return out.length() == dim;
}

static bool scriviFileTmp(const char* percorsoTmp, const String& contenuto) {
  File f = LittleFS.open(percorsoTmp, "w");
  if (!f) return false;
  size_t scritti = f.write((const uint8_t*)contenuto.c_str(), contenuto.length());
  f.flush();
  f.close();
  return scritti == contenuto.length();
}

static bool salvaPacchetto(const String& testo) {
  if (!scriviFileTmp(FILE_PACCHETTO_TMP, testo)) return false;
  // Verifica rileggendo il temporaneo prima di promuoverlo.
  String riletto;
  if (!leggiFile(FILE_PACCHETTO_TMP, riletto) || riletto != testo) {
    LittleFS.remove(FILE_PACCHETTO_TMP);
    return false;
  }
  LittleFS.remove(FILE_PACCHETTO_BAK);
  if (LittleFS.exists(FILE_PACCHETTO)) {
    if (!LittleFS.rename(FILE_PACCHETTO, FILE_PACCHETTO_BAK)) return false;
  }
  if (!LittleFS.rename(FILE_PACCHETTO_TMP, FILE_PACCHETTO)) {
    // Ripristina il precedente, se esiste.
    if (LittleFS.exists(FILE_PACCHETTO_BAK)) {
      LittleFS.rename(FILE_PACCHETTO_BAK, FILE_PACCHETTO);
    }
    return false;
  }
  return true;
}

// Carica il pacchetto da LittleFS (principale, poi riserva).
static bool caricaPacchettoLocale() {
  const char* percorsi[2] = {FILE_PACCHETTO, FILE_PACCHETTO_BAK};
  for (int i = 0; i < 2; i++) {
    String testo;
    if (!leggiFile(percorsi[i], testo)) continue;
    static Giorno tmp[MAX_GIORNI_PACCHETTO];
    uint8_t n = analizzaPacchetto(testo, tmp);
    if (n == 0) {
      Serial.printf("[memoria] %s presente ma non valido, ignorato\n", percorsi[i]);
      continue;
    }
    for (uint8_t k = 0; k < n; k++) pacchetto[k] = tmp[k];
    giorniPacchetto = n;
    pacchettoValido = true;
    Serial.printf("[memoria] pacchetto caricato da %s: %u giorni, %s .. %s\n",
                  percorsi[i], n, pacchetto[0].data, pacchetto[n-1].data);
    return true;
  }
  pacchettoValido = false;
  giorniPacchetto = 0;
  return false;
}

static void caricaStato() {
  String s;
  // stato.txt e' piccolo: riusa leggiFile col suo tetto, va bene.
  if (leggiFile(FILE_STATO, s) && s.length() >= 10) {
    char buf[11];
    memcpy(buf, s.c_str(), 10);
    buf[10] = '\0';
    if (dataValida(buf)) {
      strncpy(ultimaDataNota, buf, sizeof(ultimaDataNota));
      Serial.printf("[memoria] ultima data nota: %s\n", ultimaDataNota);
    }
  }
}

static void salvaStato(const char* data) {
  if (strcmp(ultimaDataNota, data) == 0) return;
  strncpy(ultimaDataNota, data, sizeof(ultimaDataNota) - 1);
  ultimaDataNota[sizeof(ultimaDataNota) - 1] = '\0';
  if (scriviFileTmp(FILE_STATO_TMP, String(data))) {
    LittleFS.remove(FILE_STATO);
    LittleFS.rename(FILE_STATO_TMP, FILE_STATO);
  }
}

// =====================================================================
// 6. SCELTA DELLA TERZINA DEL GIORNO
//    Data nota: giorno esatto, altrimenti l'ultimo giorno passato
//    (stantio dichiarato solo in seriale), mai un giorno futuro
//    anticipato. Data ignota (niente NTP, niente RTC): ultima data
//    nota se e' nel pacchetto, altrimenti il primo giorno.
//    Senza pacchetto: nomi di prova dichiarati, o silenzio se spenti.
// =====================================================================

static void impostaNomiDiProva() {
  for (int i = 0; i < 3; i++) ssidCorrenti[i] = NOMI_DI_PROVA[i];
  dataCorrente[0] = '\0';
  idCorrente[0] = '\0';
  emetteNomiDiProva = true;
  terzinaStantia = false;
}

static void impostaGiorno(const Giorno& g, bool stantia) {
  for (int i = 0; i < 3; i++) ssidCorrenti[i] = g.ssid[i];
  strncpy(dataCorrente, g.data, sizeof(dataCorrente) - 1);
  dataCorrente[sizeof(dataCorrente) - 1] = '\0';
  strncpy(idCorrente, g.id, sizeof(idCorrente) - 1);
  idCorrente[sizeof(idCorrente) - 1] = '\0';
  emetteNomiDiProva = false;
  terzinaStantia = stantia;
}

static bool dataOggi(char out[11]) {
  struct tm t;
  if (!getLocalTime(&t, 0)) return false;
  if (t.tm_year + 1900 < 2024 || t.tm_year + 1900 > 2100) return false;
  if (t.tm_mon < 0 || t.tm_mon > 11 || t.tm_mday < 1 || t.tm_mday > 31) return false;
  int anno = t.tm_year + 1900, mese = t.tm_mon + 1, giorno = t.tm_mday;
  out[0] = '0' + (anno / 1000) % 10;
  out[1] = '0' + (anno / 100) % 10;
  out[2] = '0' + (anno / 10) % 10;
  out[3] = '0' + anno % 10;
  out[4] = '-';
  out[5] = '0' + (mese / 10) % 10;
  out[6] = '0' + mese % 10;
  out[7] = '-';
  out[8] = '0' + (giorno / 10) % 10;
  out[9] = '0' + giorno % 10;
  out[10] = '\0';
  return dataValida(out);
}

static void scegliTerzina() {
  if (!pacchettoValido || giorniPacchetto == 0) {
    impostaNomiDiProva();
    return;
  }
  char oggi[11];
  if (orologioValido && dataOggi(oggi)) {
    const Giorno* scelto = nullptr;
    for (uint8_t i = 0; i < giorniPacchetto; i++) {
      if (strcmp(pacchetto[i].data, oggi) <= 0) scelto = &pacchetto[i];
      else break;
    }
    if (scelto) {
      impostaGiorno(*scelto, strcmp(scelto->data, oggi) < 0);
      salvaStato(oggi);
      return;
    }
    // Solo giorni futuri: non anticipare le frasi.
    impostaNomiDiProva();
    return;
  }
  // Orologio ignoto: ultima data nota, se presente nel pacchetto.
  if (ultimaDataNota[0]) {
    for (uint8_t i = 0; i < giorniPacchetto; i++) {
      if (strcmp(pacchetto[i].data, ultimaDataNota) == 0) {
        impostaGiorno(pacchetto[i], false);
        return;
      }
    }
  }
  impostaGiorno(pacchetto[0], false);
}

// Il pacchetto copre oggi? (per decidere se serve aggiornare)
static bool pacchettoCopreOggi() {
  if (!pacchettoValido) return false;
  char oggi[11];
  if (!orologioValido || !dataOggi(oggi)) return false;
  for (uint8_t i = 0; i < giorniPacchetto; i++) {
    if (strcmp(pacchetto[i].data, oggi) == 0) return true;
  }
  return false;
}

// =====================================================================
// 7. FRAME BEACON 802.11 GREZZO
//    Beacon di gestione: broadcast, SA = BSSID, capacita' ESS +
//    Privacy (lucchetto) + Short Preamble + Short Slot Time.
//    Elementi: SSID, velocita' supportate, canale DS, ERP, velocita'
//    estese, RSN WPA2-PSK/CCMP. Il FCS lo aggiunge l'hardware.
//    Nessuna risposta alle probe: la radio sta in STA scollegata,
//    niente promiscuo, niente callback di ricezione.
// =====================================================================

static size_t costruisciBeacon(uint8_t indice, uint8_t* buf, size_t cap) {
  const String& ssid = ssidCorrenti[indice];
  size_t lenSsid = ssid.length();
  if (lenSsid < 1 || lenSsid > 32) return 0;
  size_t n = 0;
  auto metti = [&](uint8_t b) { if (n < cap) buf[n++] = b; };
  auto metti16 = [&](uint16_t v) { metti(v & 0xFF); metti((v >> 8) & 0xFF); };

  metti16(0x0080);                       // Frame Control: beacon
  metti16(0);                            // Duration
  for (int i = 0; i < 6; i++) metti(0xFF);          // DA broadcast
  for (int i = 0; i < 6; i++) metti(BSSID[indice][i]);  // SA
  for (int i = 0; i < 6; i++) metti(BSSID[indice][i]);  // BSSID
  metti16((uint16_t)(sequenza[indice] << 4));   // Sequence Control
  sequenza[indice] = (sequenza[indice] + 1) & 0x0FFF;

  uint64_t ts = (uint64_t)esp_timer_get_time();  // microsecondi monotoni
  for (int i = 0; i < 8; i++) metti((uint8_t)(ts >> (8 * i)));
  metti16(INTERVALLO_BEACON_TU);         // intervallo dichiarato, onesto
  metti16(0x0431);                       // ESS | Privacy | ShortPreamble | ShortSlot

  // SSID
  metti(0); metti((uint8_t)lenSsid);
  for (size_t i = 0; i < lenSsid; i++) metti((uint8_t)ssid[i]);

  // Velocita' supportate (unita' 500 kbit/s; bit7 = base):
  // 1, 2, 5.5, 11 base; 6, 9, 12, 18
  static const uint8_t velocita[8] = {0x82, 0x84, 0x8B, 0x96, 0x0C, 0x12, 0x18, 0x24};
  metti(1); metti(8);
  for (int i = 0; i < 8; i++) metti(velocita[i]);

  // Canale (DS Parameter Set)
  metti(3); metti(1); metti(CANALE);

  // ERP: nessuna protezione richiesta
  metti(42); metti(1); metti(0x00);

  // Velocita' estese: 24, 36, 48, 54
  static const uint8_t velocitaEstese[4] = {0x30, 0x48, 0x60, 0x6C};
  metti(50); metti(4);
  for (int i = 0; i < 4; i++) metti(velocitaEstese[i]);

  // RSN: WPA2-PSK, cifratura CCMP (AES). E' la dichiarazione che fa
  // comparire il lucchetto; dietro non c'e' nessuna rete.
  static const uint8_t rsn[22] = {
    48, 20,              // elemento RSN, lunghezza 20
    0x01, 0x00,          // versione 1
    0x00, 0x0F, 0xAC, 0x04,  // group cipher: CCMP
    0x01, 0x00,          // 1 pairwise cipher
    0x00, 0x0F, 0xAC, 0x04,  // pairwise: CCMP
    0x01, 0x00,          // 1 AKM
    0x00, 0x0F, 0xAC, 0x02,  // AKM: PSK
    0x00, 0x00           // capacita' RSN
  };
  for (int i = 0; i < 22; i++) metti(rsn[i]);

  return (n <= cap) ? n : 0;
}

static bool applicaRadioBeacon() {
  esp_err_t e1 = esp_wifi_set_channel(CANALE, WIFI_SECOND_CHAN_NONE);
  int8_t potenza = POTENZA_TX_QDBM;
  if (potenza < 8) potenza = 8;
  if (potenza > 84) potenza = 84;
  esp_err_t e2 = esp_wifi_set_max_tx_power(potenza);
  esp_err_t e3 = esp_wifi_set_ps(WIFI_PS_NONE);
  if (e1 != ESP_OK || e2 != ESP_OK || e3 != ESP_OK) {
    Serial.printf("[radio] impostazioni non applicate: canale=%d potenza=%d ps=%d\n",
                  (int)e1, (int)e2, (int)e3);
    return false;
  }
  return true;
}

static void inviaBeacon(uint8_t indice) {
  if (emetteNomiDiProva && !EMETTI_NOMI_DI_PROVA) return;
  static uint8_t frame[256];
  size_t len = costruisciBeacon(indice, frame, sizeof(frame));
  if (len == 0) return;
  esp_err_t e = esp_wifi_80211_tx(WIFI_IF_STA, frame, (int)len, false);
  if (e != ESP_OK) {
    // Non inondare la seriale: segnala al massimo una volta al minuto.
    static uint32_t ultimoErroreMs = 0;
    uint32_t ora = millis();
    if (ora - ultimoErroreMs > 60000 || ultimoErroreMs == 0) {
      ultimoErroreMs = ora;
      Serial.printf("[radio] esp_wifi_80211_tx errore %d\n", (int)e);
    }
  }
}

// =====================================================================
// 8. FINESTRA DI AGGIORNAMENTO (STA breve, poi di nuovo beacon)
//    Beacon in pausa durante la finestra. Ordine: connessione alla
//    WiFi conosciuta, NTP, scaricamento HTTPS con verifica CA,
//    validazione completa, salvataggio, scollegamento, canale e
//    potenza riapplicati. Qualsiasi fallimento lascia tutto com'era.
// =====================================================================

static bool segnaposto(const char* s) {
  return strstr(s, "DA_IMPOSTARE") != nullptr ||
         strstr(s, "DA-IMPOSTARE") != nullptr;
}

static bool configurazionePronta() {
  if (segnaposto(WIFI_SSID) || segnaposto(WIFI_PASSWORD) ||
      segnaposto(URL_PACCHETTO)) {
    return false;
  }
  bool https = strncmp(URL_PACCHETTO, "https://", 8) == 0;
  bool http = strncmp(URL_PACCHETTO, "http://", 7) == 0;
  if (!https && !(http && CONSENTI_HTTP)) return false;
  if (https && CA_RADICE_PEM[0] == '\0') return false;
  return true;
}

static void lampeggia(uint8_t volte) {
  if (PIN_LED < 0) return;
  for (uint8_t i = 0; i < volte; i++) {
    digitalWrite(PIN_LED, LED_ATTIVO_BASSO ? LOW : HIGH);
    delay(90);
    digitalWrite(PIN_LED, LED_ATTIVO_BASSO ? HIGH : LOW);
    delay(140);
  }
}

static bool scaricaPacchetto(String& out) {
  WiFiClientSecure clientSicuro;
  WiFiClient clientChiaro;
  HTTPClient http;
  bool https = strncmp(URL_PACCHETTO, "https://", 8) == 0;
  bool iniziato;
  if (https) {
    clientSicuro.setCACert(CA_RADICE_PEM);
    clientSicuro.setTimeout(TIMEOUT_HTTP_MS / 1000);
    iniziato = http.begin(clientSicuro, URL_PACCHETTO);
  } else {
    iniziato = http.begin(clientChiaro, URL_PACCHETTO);
  }
  if (!iniziato) {
    Serial.println("[aggiornamento] HTTP begin fallito");
    return false;
  }
  http.setTimeout(TIMEOUT_HTTP_MS);
  http.setUserAgent("UNADDRESSED/1 (ESP32-C3)");
  int codice = http.GET();
  if (codice != HTTP_CODE_OK) {
    Serial.printf("[aggiornamento] HTTP %d, pacchetto non scaricato\n", codice);
    http.end();
    return false;
  }
  int dichiarato = http.getSize();
  if (dichiarato > (int)MAX_BYTE_PACCHETTO) {
    Serial.println("[aggiornamento] pacchetto troppo grande, rifiutato");
    http.end();
    return false;
  }
  WiFiClient* flusso = http.getStreamPtr();
  if (!flusso) { http.end(); return false; }
  out = "";
  if (dichiarato > 0) out.reserve((size_t)dichiarato);
  uint32_t inizio = millis();
  uint8_t buf[512];
  while (http.connected() || flusso->available()) {
    size_t disponibili = flusso->available();
    if (disponibili == 0) {
      if (millis() - inizio > TIMEOUT_HTTP_MS) {
        Serial.println("[aggiornamento] timeout in lettura");
        http.end();
        return false;
      }
      delay(10);
      continue;
    }
    size_t daLeggere = disponibili > sizeof(buf) ? sizeof(buf) : disponibili;
    int letti = flusso->read(buf, daLeggere);
    if (letti <= 0) { delay(10); continue; }
    for (int i = 0; i < letti; i++) out += (char)buf[i];
    if (out.length() > MAX_BYTE_PACCHETTO) {
      Serial.println("[aggiornamento] pacchetto oltre il tetto, rifiutato");
      http.end();
      return false;
    }
    inizio = millis();
  }
  http.end();
  if (dichiarato > 0 && (int)out.length() != dichiarato) {
    Serial.println("[aggiornamento] lunghezza non coerente, rifiutato");
    return false;
  }
  return out.length() > 0;
}

// Ritorna true se alla fine la macchina ha data certa e pacchetto
// che copre oggi (scaricato ora o gia' presente).
static bool finestraAggiornamento() {
  if (!configurazionePronta()) {
    Serial.println("[aggiornamento] parametri non impostati "
                   "(credenziali/URL/CA segnaposto): finestra saltata");
    return false;
  }
  aggiornamentoInCorso = true;
  tentativoFatto = true;
  ultimoTentativoMs = millis();
  Serial.println("[aggiornamento] beacon in pausa, connessione STA...");

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  uint32_t inizio = millis();
  while (WiFi.status() != WL_CONNECTED) {
    if (millis() - inizio > TIMEOUT_WIFI_MS) {
      Serial.println("[aggiornamento] WiFi conosciuta non raggiunta");
      WiFi.disconnect(false, false);
      applicaRadioBeacon();
      aggiornamentoInCorso = false;
      lampeggia(3);
      return false;
    }
    delay(100);
  }

  // Data certa via NTP (il fuso e' gia' impostato in setup).
  configTzTime(FUSO_ORARIO, "pool.ntp.org", "time.google.com");
  inizio = millis();
  char oggi[11];
  while (!dataOggi(oggi)) {
    if (millis() - inizio > ATTESA_NTP_MS) break;
    delay(200);
  }
  if (dataOggi(oggi)) {
    orologioValido = true;
    Serial.printf("[aggiornamento] data certa: %s\n", oggi);
  } else {
    Serial.println("[aggiornamento] NTP non risponde: data non certa");
  }

  bool ok = false;
  String testo;
  if (scaricaPacchetto(testo)) {
    static Giorno tmp[MAX_GIORNI_PACCHETTO];
    uint8_t n = analizzaPacchetto(testo, tmp);
    if (n == 0) {
      Serial.println("[aggiornamento] pacchetto scaricato ma NON valido: "
                     "resta il precedente");
    } else if (!salvaPacchetto(testo)) {
      Serial.println("[aggiornamento] salvataggio in LittleFS fallito: "
                     "resta il precedente");
    } else {
      for (uint8_t k = 0; k < n; k++) pacchetto[k] = tmp[k];
      giorniPacchetto = n;
      pacchettoValido = true;
      Serial.printf("[aggiornamento] pacchetto nuovo: %u giorni, %s .. %s\n",
                    n, pacchetto[0].data, pacchetto[n-1].data);
      ok = true;
    }
  }

  WiFi.disconnect(false, false);
  delay(100);
  applicaRadioBeacon();   // il canale del router non deve restare addosso
  scegliTerzina();
  aggiornamentoInCorso = false;
  Serial.println("[aggiornamento] finestra chiusa, beacon ripresi");
  lampeggia(ok ? 2 : 3);
  return ok && pacchettoCopreOggi();
}

// Serve aggiornare adesso? Logica sobria:
// - all'avvio (se abilitato) dopo il ritardo iniziale;
// - ogni giorno all'ora fissata, una volta;
// - se il pacchetto non copre oggi, riprove distanziate con tetto.
static bool aggiornamentoDovuto() {
  if (!configurazionePronta()) return false;
  uint32_t oraMs = millis();

  if (AGGIORNA_ALL_AVVIO && !tentativoFatto &&
      oraMs - avvioMs >= RITARDO_AVVIO_MS) {
    return true;
  }

  char oggi[11];
  bool dataCerta = orologioValido && dataOggi(oggi);
  if (dataCerta) {
    if (strcmp(dataTentativi, oggi) != 0) {
      strncpy(dataTentativi, oggi, sizeof(dataTentativi) - 1);
      dataTentativi[sizeof(dataTentativi) - 1] = '\0';
      tentativiOggi = 0;
    }
    struct tm t;
    if (getLocalTime(&t, 0)) {
      int minutiOra = t.tm_hour * 60 + t.tm_min;
      int minutiFissati = ORA_AGGIORNAMENTO * 60 + MINUTO_AGGIORNAMENTO;
      bool dopoOraFissata = minutiOra >= minutiFissati;
      if (dopoOraFissata && !pacchettoCopreOggi() &&
          tentativiOggi < MAX_TENTATIVI_GIORNO &&
          (!tentativoFatto ||
           oraMs - ultimoTentativoMs >= INTERVALLO_RIPROVA_MS)) {
        return true;
      }
      // Anche con pacchetto che copre oggi, all'ora fissata si
      // rinnova una volta per avere i giorni prossimi freschi.
      if (dopoOraFissata && tentativiOggi == 0 && tentativoFatto &&
          oraMs - ultimoTentativoMs >= INTERVALLO_RIPROVA_MS) {
        return true;
      }
    }
    return false;
  }

  // Data non certa: riprova distanziata finche' non la ottiene.
  // Il tetto si azzera dopo 24 ore dall'ultimo tentativo, cosi' una
  // rete assente per giorni non blocca i tentativi per sempre.
  if (tentativoFatto &&
      oraMs - ultimoTentativoMs >= 24UL * 60UL * 60UL * 1000UL) {
    tentativiOggi = 0;
  }
  if (tentativoFatto && tentativiOggi < MAX_TENTATIVI_GIORNO &&
      oraMs - ultimoTentativoMs >= INTERVALLO_RIPROVA_MS) {
    return true;
  }
  return false;
}

// =====================================================================
// 9. INFORMAZIONI LOCALI (seriale soltanto: niente frasi su display)
// =====================================================================

static void stampaStato() {
  char oggi[11];
  Serial.println("---- UNADDRESSED ----");
  Serial.printf("canale %u, potenza %d qdBm, intervallo beacon %u TU\n",
                CANALE, (int)POTENZA_TX_QDBM, INTERVALLO_BEACON_TU);
  if (orologioValido && dataOggi(oggi)) {
    Serial.printf("data certa: %s\n", oggi);
  } else {
    Serial.printf("data non certa (ultima nota: %s)\n",
                  ultimaDataNota[0] ? ultimaDataNota : "nessuna");
  }
  if (pacchettoValido) {
    Serial.printf("pacchetto: %u giorni, %s .. %s\n",
                  giorniPacchetto, pacchetto[0].data,
                  pacchetto[giorniPacchetto-1].data);
  } else {
    Serial.println("pacchetto: nessuno valido in memoria");
  }
  if (emetteNomiDiProva) {
    Serial.println(EMETTI_NOMI_DI_PROVA
        ? "emissione: NOMI DI PROVA dichiarati (nessuna terzina approvata)"
        : "emissione: silenzio (nomi di prova spenti, nessun pacchetto)");
  } else {
    Serial.printf("emissione: terzina %s del %s%s\n",
                  idCorrente[0] ? idCorrente : "(senza id)", dataCorrente,
                  terzinaStantia ? " — STANTIA, in attesa di aggiornamento" : "");
    for (int i = 0; i < 3; i++) {
      Serial.printf("  %d. %s (%u byte)\n", i + 1,
                    ssidCorrenti[i].c_str(), (unsigned)ssidCorrenti[i].length());
    }
  }
  Serial.printf("configurazione aggiornamento: %s\n",
                configurazionePronta() ? "pronta" : "segnaposto, finestra saltata");
  Serial.println("comandi seriali: i = stato, u = aggiorna ora");
  Serial.println("---------------------");
}

// =====================================================================
// 10. SETUP E LOOP
// =====================================================================

void setup() {
  Serial.begin(VELOCITA_SERIALE);
  delay(300);
  avvioMs = millis();
  Serial.println();
  Serial.println("UNADDRESSED — avvio");

  if (PIN_LED >= 0) {
    pinMode(PIN_LED, OUTPUT);
    digitalWrite(PIN_LED, LED_ATTIVO_BASSO ? HIGH : LOW);
  }

  // Controllo BSSID: se anche uno solo e' sbagliato, non emettere
  // identita' radio non proprie. Meglio fermi che impersonare.
  for (int i = 0; i < 3; i++) {
    if (!bssidValido(BSSID[i])) {
      Serial.printf("[radio] BSSID %d non localmente amministrato: "
                    "emissione bloccata, correggere i parametri\n", i + 1);
      while (true) delay(1000);
    }
  }
  if (!(CANALE == 1 || CANALE == 6 || CANALE == 11)) {
    Serial.println("[radio] canale fuori da 1/6/11: emissione bloccata");
    while (true) delay(1000);
  }

  configTzTime(FUSO_ORARIO, "pool.ntp.org", "time.google.com");

  if (!LittleFS.begin(FORMATTA_SE_MONTA_FALLISCE)) {
    Serial.println("[memoria] LittleFS non montato: si emettono i nomi "
                   "di prova e non si puo' salvare il pacchetto");
  } else {
    caricaStato();
    caricaPacchettoLocale();
  }

  // Radio: STA scollegata come interfaccia di trasmissione grezza.
  // Nessun softAP (nessun servizio), nessun promiscuo (nessun ascolto).
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.disconnect(false, false);
  delay(100);
  applicaRadioBeacon();

  scegliTerzina();
  stampaStato();
  ultimoBeaconMs = millis();
  ultimoControlloMs = millis();
}

void loop() {
  uint32_t oraMs = millis();

  // Comandi seriali minimi di manutenzione.
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == 'i' || c == 'I') {
      stampaStato();
    } else if (c == 'u' || c == 'U') {
      if (!aggiornamentoInCorso) {
        tentativiOggi++;
        finestraAggiornamento();
        stampaStato();
      }
    }
  }

  if (!aggiornamentoInCorso) {
    // Beacon sfalsati: un nome ogni INTERVALLO/3, a rotazione.
    uint32_t passoMs = (uint32_t)INTERVALLO_BEACON_TU * 1024UL / 1000UL / 3UL;
    if (passoMs < 30) passoMs = 30;
    if (oraMs - ultimoBeaconMs >= passoMs) {
      ultimoBeaconMs = oraMs;
      inviaBeacon(prossimoBeacon);
      prossimoBeacon = (prossimoBeacon + 1) % 3;
    }

    // Controlli lenti: cambio giorno e finestra di aggiornamento.
    if (oraMs - ultimoControlloMs >= 5000) {
      ultimoControlloMs = oraMs;
      char prima[11];
      strncpy(prima, dataCorrente, sizeof(prima));
      scegliTerzina();
      if (strcmp(prima, dataCorrente) != 0) {
        Serial.printf("[giorno] terzina cambiata: %s (%s)\n",
                      dataCorrente, idCorrente);
        stampaStato();
      }
      if (aggiornamentoDovuto()) {
        tentativiOggi++;
        finestraAggiornamento();
      }
    }
  }

  delay(5);
}
