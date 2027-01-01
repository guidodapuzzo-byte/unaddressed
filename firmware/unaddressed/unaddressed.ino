// UNADDRESSED - sketch della scheda (ESP32-C3, OLED integrato SH1106)
// Versione verificata sulla macchina il 1 gennaio 2027: beacon, OLED,
// scaricamento HTTPS del pacchetto e cambio terzina funzionanti.
// Qui NON ci sono credenziali: WIFI_SSID e WIFI_PASSWORD restano
// segnaposto e vanno impostati solo in una copia locale personale,
// mai pubblicata. Le radici CA (ISRG Root X1 + X2, Let's Encrypt)
// sono certificati pubblici e stanno nello sketch, cosi' la copia
// locale deve aggiungere solo la rete conosciuta.
// v3: scaricamento via writeToStream (fine corpo da
// Content-Length/chunked, niente attesa su keep-alive),
// timeout HTTP 30 s, due tentativi, log byte/durata.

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

  Display: la scheda disponibile ha un OLED integrato da 1,3"
  (SH1106 128x64, I2C SDA=GPIO5 SCL=GPIO6, verificato sullo sketch
  LEAVE ME A THOUGHT gia' caricato su quella scheda). Viene usato
  solo come informazione di macchina: nome, stato di emissione,
  canale, data. Mai le frasi: la parte poetica sta negli SSID
  emanati, nella lista WiFi del telefono. Il display si spegne da
  solo dopo poco e si riaccende col pulsante BOOT (GPIO9): in
  pubblico la macchina resta senza faccia. Con DISPLAY_OLED=0
  torna macchina senza display, manutenzione solo via seriale.

  Dipendenze: core Arduino-ESP32 e, se DISPLAY_OLED=1, U8g2 (la
  stessa libreria dello sketch LEAVE ME A THOUGHT). Il JSON del
  pacchetto e' letto da un parser minimo interno, con validazione
  completa prima del salvataggio.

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

// Display OLED integrato della scheda disponibile: 1 = attivo
// (solo informazione di macchina, si spegne da solo), 0 = assente.
#define DISPLAY_OLED 1
#if DISPLAY_OLED
#include <Wire.h>
#include <U8g2lib.h>
#endif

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
static const char* CA_RADICE_PEM =
R"PEM(
-----BEGIN CERTIFICATE-----
MIIFazCCA1OgAwIBAgIRAIIQz7DSQONZRGPgu2OCiwAwDQYJKoZIhvcNAQELBQAw
TzELMAkGA1UEBhMCVVMxKTAnBgNVBAoTIEludGVybmV0IFNlY3VyaXR5IFJlc2Vh
cmNoIEdyb3VwMRUwEwYDVQQDEwxJU1JHIFJvb3QgWDEwHhcNMTUwNjA0MTEwNDM4
WhcNMzUwNjA0MTEwNDM4WjBPMQswCQYDVQQGEwJVUzEpMCcGA1UEChMgSW50ZXJu
ZXQgU2VjdXJpdHkgUmVzZWFyY2ggR3JvdXAxFTATBgNVBAMTDElTUkcgUm9vdCBY
MTCCAiIwDQYJKoZIhvcNAQEBBQADggIPADCCAgoCggIBAK3oJHP0FDfzm54rVygc
h77ct984kIxuPOZXoHj3dcKi/vVqbvYATyjb3miGbESTtrFj/RQSa78f0uoxmyF+
0TM8ukj13Xnfs7j/EvEhmkvBioZxaUpmZmyPfjxwv60pIgbz5MDmgK7iS4+3mX6U
A5/TR5d8mUgjU+g4rk8Kb4Mu0UlXjIB0ttov0DiNewNwIRt18jA8+o+u3dpjq+sW
T8KOEUt+zwvo/7V3LvSye0rgTBIlDHCNAymg4VMk7BPZ7hm/ELNKjD+Jo2FR3qyH
B5T0Y3HsLuJvW5iB4YlcNHlsdu87kGJ55tukmi8mxdAQ4Q7e2RCOFvu396j3x+UC
B5iPNgiV5+I3lg02dZ77DnKxHZu8A/lJBdiB3QW0KtZB6awBdpUKD9jf1b0SHzUv
KBds0pjBqAlkd25HN7rOrFleaJ1/ctaJxQZBKT5ZPt0m9STJEadao0xAH0ahmbWn
OlFuhjuefXKnEgV4We0+UXgVCwOPjdAvBbI+e0ocS3MFEvzG6uBQE3xDk3SzynTn
jh8BCNAw1FtxNrQHusEwMFxIt4I7mKZ9YIqioymCzLq9gwQbooMDQaHWBfEbwrbw
qHyGO0aoSCqI3Haadr8faqU9GY/rOPNk3sgrDQoo//fb4hVC1CLQJ13hef4Y53CI
rU7m2Ys6xt0nUW7/vGT1M0NPAgMBAAGjQjBAMA4GA1UdDwEB/wQEAwIBBjAPBgNV
HRMBAf8EBTADAQH/MB0GA1UdDgQWBBR5tFnme7bl5AFzgAiIyBpY9umbbjANBgkq
hkiG9w0BAQsFAAOCAgEAVR9YqbyyqFDQDLHYGmkgJykIrGF1XIpu+ILlaS/V9lZL
ubhzEFnTIZd+50xx+7LSYK05qAvqFyFWhfFQDlnrzuBZ6brJFe+GnY+EgPbk6ZGQ
3BebYhtF8GaV0nxvwuo77x/Py9auJ/GpsMiu/X1+mvoiBOv/2X/qkSsisRcOj/KK
NFtY2PwByVS5uCbMiogziUwthDyC3+6WVwW6LLv3xLfHTjuCvjHIInNzktHCgKQ5
ORAzI4JMPJ+GslWYHb4phowim57iaztXOoJwTdwJx4nLCgdNbOhdjsnvzqvHu7Ur
TkXWStAmzOVyyghqpZXjFaH3pO3JLF+l+/+sKAIuvtd7u+Nxe5AW0wdeRlN8NwdC
jNPElpzVmbUq4JUagEiuTDkHzsxHpFKVK7q4+63SM1N95R1NbdWhscdCb+ZAJzVc
oyi3B43njTOQ5yOf+1CceWxG1bQVs5ZufpsMljq4Ui0/1lvh+wjChP4kqKOJ2qxq
4RgqsahDYVvTH9w7jXbyLeiNdd8XM2w9U/t7y0Ff/9yi0GE44Za4rF2LN9d11TPA
mRGunUHBcnWEvgJBQl9nJEiU0Zsnvgc/ubhPgXRR4Xq37Z0j4r7g1SgEEzwxA57d
emyPxgcYxn/eR44/KJ4EBs+lVDR3veyJm+kXQ99b21/+jh5Xos1AnX5iItreGCc=
-----END CERTIFICATE-----
-----BEGIN CERTIFICATE-----
MIICGzCCAaGgAwIBAgIQQdKd0XLq7qeAwSxs6S+HUjAKBggqhkjOPQQDAzBPMQsw
CQYDVQQGEwJVUzEpMCcGA1UEChMgSW50ZXJuZXQgU2VjdXJpdHkgUmVzZWFyY2gg
R3JvdXAxFTATBgNVBAMTDElTUkcgUm9vdCBYMjAeFw0yMDA5MDQwMDAwMDBaFw00
MDA5MTcxNjAwMDBaME8xCzAJBgNVBAYTAlVTMSkwJwYDVQQKEyBJbnRlcm5ldCBT
ZWN1cml0eSBSZXNlYXJjaCBHcm91cDEVMBMGA1UEAxMMSVNSRyBSb290IFgyMHYw
EAYHKoZIzj0CAQYFK4EEACIDYgAEzZvVn4CDCuwJSvMWSj5cz3es3mcFDR0HttwW
+1qLFNvicWDEukWVEYmO6gbf9yoWHKS5xcUy4APgHoIYOIvXRdgKam7mAHf7AlF9
ItgKbppbd9/w+kHsOdx1ymgHDB/qo0IwQDAOBgNVHQ8BAf8EBAMCAQYwDwYDVR0T
AQH/BAUwAwEB/zAdBgNVHQ4EFgQUfEKWrt5LSDv6kviejM9ti6lyN5UwCgYIKoZI
zj0EAwMDaAAwZQIwe3lORlCEwkSHRhtFcP9Ymd70/aTSVaYgLXTWNLxBo1BfASdW
tL4ndQavEi51mI38AjEAi/V3bNTIZargCyzuFJ0nN6T5U6VR5CmD1/iQMVtCnwr1
/q4AaOeMSQ+2b1tbFfLn
-----END CERTIFICATE-----
)PEM";

// Consenti HTTP in chiaro solo per prove locali consapevoli.
// Default: no.
static const bool CONSENTI_HTTP = false;

// --- Radio dei beacon ---
static const uint8_t CANALE = 6;              // fisso: 1, 6 oppure 11
static const int8_t  POTENZA_TX_QDBM = 44;    // unita' 0,25 dBm: 44 = 11 dBm
                                              // (ridotta; max tipico ~84 = 21 dBm)
static const uint16_t INTERVALLO_BEACON_TU = 100;  // per nome: 100 TU ~ 102 ms,
                                                   // intervallo standard di un AP.
                                                   // I tre beacon partono in
                                                   // sequenza ravvicinata a ogni
                                                   // intervallo: la scansione del
                                                   // telefono, che non riceve
                                                   // risposte alle probe, li
                                                   // intercetta insieme invece
                                                   // di uno alla volta.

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
static const uint32_t TIMEOUT_HTTP_MS  = 30000;  // connessione, intestazioni
                                                 // e stallo in lettura
static const uint32_t ATTESA_NTP_MS    = 20000;  // NTP lento: senza data certa
                                                 // anche la verifica TLS puo' fallire
static const uint32_t INTERVALLO_RIPROVA_MS = 6UL * 60UL * 60UL * 1000UL;
// Senza nessun pacchetto valido la macchina e' ancora in prova:
// riprova ogni 10 minuti invece di restare ferma 6 ore.
static const uint32_t INTERVALLO_RIPROVA_SENZA_PACCHETTO_MS = 10UL * 60UL * 1000UL;
static const uint8_t  MAX_TENTATIVI_GIORNO = 4;

// --- Pacchetto e memoria ---
static const uint8_t  MAX_GIORNI_PACCHETTO = 31;
static const size_t   MAX_BYTE_PACCHETTO   = 16384;
static const bool FORMATTA_SE_MONTA_FALLISCE = true;  // solo primo uso / guasto FS

// --- Display OLED integrato (scheda ESP32-C3 1,3" SH1106) ---
// Pin e controller verificati sullo sketch LEAVE ME A THOUGHT
// caricato sulla stessa scheda: U8g2, HW I2C, SDA GPIO5, SCL GPIO6.
static const int OLED_SDA = 5;
static const int OLED_SCL = 6;
static const uint8_t OLED_CONTRASTO = 25;   // tenue (0-255), come LEAVE ME A THOUGHT
static const int PIN_PULSANTE = 9;          // BOOT: riaccende il display
static const uint32_t DISPLAY_ACCESO_MS = 120000;  // poi si spegne da solo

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

// Parser JSON minimo: definito qui, prima di ogni funzione, per i
// prototipi automatici dell'IDE Arduino (vedi sezione 4).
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

// Prototipi espliciti delle funzioni che usano i tipi qui sopra.
static bool analizzaGiorno(Parser& ps, Giorno& g);
static uint8_t analizzaPacchetto(const String& testo, Giorno* dest);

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
static uint32_t ultimoBeaconMs = 0;
static uint32_t ultimoControlloMs = 0;
static uint32_t ultimoTentativoMs = 0;
static bool tentativoFatto = false;
static uint8_t tentativiOggi = 0;
static char dataTentativi[11] = "";
static bool aggiornamentoInCorso = false;
static uint32_t avvioMs = 0;
static uint32_t displayAccesoFinoMs = 0;
static bool pulsantePremutoPrima = false;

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
//    La struttura Parser e' definita nella sezione 2, prima di ogni
//    funzione: l'IDE Arduino genera i prototipi automatici prima della
//    prima funzione e i tipi usati nelle firme devono gia' esistere li'
//    (senza questo, errore: 'Parser' was not declared in this scope).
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

// Cattura limitata del corpo HTTP per HTTPClient::writeToStream().
// writeToStream() conosce Content-Length e codifica chunked e si
// ferma a fine corpo anche se il server tiene aperta la connessione
// (keep-alive). Il vecchio ciclo manuale su getStreamPtr() invece
// restava in attesa di altri byte dopo aver gia' letto tutto il
// pacchetto, fino al "timeout in lettura": pacchetto scaricato e
// buttato via. Prova hardware 2027-01-01: WiFi e NTP a posto,
// prossimi.json da 4114 byte con Content-Length, timeout in lettura.
class CatturaPacchetto : public Stream {
 public:
  String testo;
  bool oltreTetto = false;

  size_t write(uint8_t b) override { return write(&b, 1); }

  size_t write(const uint8_t* buf, size_t dim) override {
    if (testo.length() + dim > MAX_BYTE_PACCHETTO) {
      oltreTetto = true;
      return 0;
    }
    for (size_t i = 0; i < dim; i++) testo += (char)buf[i];
    return dim;
  }

  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  void flush() override {}
};

static bool scaricaPacchettoTentativo(String& out) {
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
    clientChiaro.setTimeout(TIMEOUT_HTTP_MS / 1000);
    iniziato = http.begin(clientChiaro, URL_PACCHETTO);
  }
  if (!iniziato) {
    Serial.println("[aggiornamento] HTTP begin fallito");
    return false;
  }
  http.setTimeout(TIMEOUT_HTTP_MS);
  http.setConnectTimeout(TIMEOUT_HTTP_MS);
  http.setReuse(false);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.addHeader("Connection", "close");
  http.setUserAgent("UNADDRESSED/1 (ESP32-C3)");
  uint32_t inizio = millis();
  int codice = http.GET();
  if (codice != HTTP_CODE_OK) {
    Serial.printf("[aggiornamento] HTTP %d (%s) dopo %lu ms, "
                  "pacchetto non scaricato\n",
                  codice, http.errorToString(codice).c_str(),
                  (unsigned long)(millis() - inizio));
    http.end();
    return false;
  }
  int dichiarato = http.getSize();  // -1 se chunked o non dichiarato
  Serial.printf("[aggiornamento] HTTP 200, byte dichiarati: %d\n", dichiarato);
  if (dichiarato > (int)MAX_BYTE_PACCHETTO) {
    Serial.println("[aggiornamento] pacchetto troppo grande, rifiutato");
    http.end();
    return false;
  }

  CatturaPacchetto cattura;
  cattura.testo.reserve(dichiarato > 0 ? (size_t)dichiarato : 4096);
  int scritti = http.writeToStream(&cattura);
  uint32_t durata = millis() - inizio;
  http.end();

  if (cattura.oltreTetto) {
    Serial.println("[aggiornamento] pacchetto oltre il tetto, rifiutato");
    return false;
  }
  if (scritti < 0) {
    Serial.printf("[aggiornamento] lettura HTTP fallita: %d (%s), "
                  "byte ricevuti %u in %lu ms\n",
                  scritti, http.errorToString(scritti).c_str(),
                  (unsigned)cattura.testo.length(),
                  (unsigned long)durata);
    return false;
  }
  if (dichiarato > 0 && (int)cattura.testo.length() != dichiarato) {
    Serial.printf("[aggiornamento] lunghezza non coerente: %u byte "
                  "ricevuti, %d dichiarati, rifiutato\n",
                  (unsigned)cattura.testo.length(), dichiarato);
    return false;
  }
  if (cattura.testo.length() == 0) {
    Serial.println("[aggiornamento] corpo HTTP vuoto, rifiutato");
    return false;
  }
  Serial.printf("[aggiornamento] scaricati %u byte in %lu ms\n",
                (unsigned)cattura.testo.length(),
                (unsigned long)durata);
  out = cattura.testo;
  return true;
}

// Due tentativi nella stessa finestra: un intoppo transitorio di
// rete/TLS non deve rimandare tutto alla riprova successiva.
static bool scaricaPacchetto(String& out) {
  for (uint8_t tentativo = 1; tentativo <= 2; tentativo++) {
    if (scaricaPacchettoTentativo(out)) return true;
    if (tentativo < 2) {
      Serial.println("[aggiornamento] riprovo lo scaricamento tra 2 s");
      delay(2000);
    }
  }
  return false;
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
      Serial.printf("[aggiornamento] WiFi conosciuta non raggiunta "
                    "(stato WiFi %d: controllare rete 2,4 GHz, "
                    "SSID/password, WPA2 o WPA2/WPA3)\n",
                    (int)WiFi.status());
      WiFi.disconnect(false, false);
      applicaRadioBeacon();
      aggiornamentoInCorso = false;
      lampeggia(3);
      return false;
    }
    delay(100);
  }

  Serial.printf("[aggiornamento] WiFi connessa, IP %s, canale %d\n",
                WiFi.localIP().toString().c_str(), WiFi.channel());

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
  uint32_t intervalloRiprova = pacchettoValido
      ? INTERVALLO_RIPROVA_MS
      : INTERVALLO_RIPROVA_SENZA_PACCHETTO_MS;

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
           oraMs - ultimoTentativoMs >= intervalloRiprova)) {
        return true;
      }
      // Anche con pacchetto che copre oggi, all'ora fissata si
      // rinnova una volta per avere i giorni prossimi freschi.
      if (dopoOraFissata && tentativiOggi == 0 && tentativoFatto &&
          oraMs - ultimoTentativoMs >= intervalloRiprova) {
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
      oraMs - ultimoTentativoMs >= intervalloRiprova) {
    return true;
  }
  return false;
}

// =====================================================================
// 9. INFORMAZIONI LOCALI (seriale e display: niente frasi su display)
// =====================================================================

#if DISPLAY_OLED
static U8G2_SH1106_128X64_NONAME_F_HW_I2C display(U8G2_R0, U8X8_PIN_NONE);
#endif

// Solo informazione di macchina, estremamente minimale: nome,
// stato, canale, data. Le frasi non compaiono mai qui.
static void mostraInfoMacchina() {
#if DISPLAY_OLED
  char riga[32];
  display.clearBuffer();
  display.setFont(u8g2_font_helvR10_tf);
  display.drawStr(0, 14, "UNADDRESSED");
  display.setFont(u8g2_font_helvR08_tf);
  if (emetteNomiDiProva) {
    display.drawStr(0, 32, EMETTI_NOMI_DI_PROVA ? "emette: prova" : "emette: silenzio");
  } else {
    display.drawStr(0, 32, terzinaStantia ? "emette: stantia" : "emette");
  }
  snprintf(riga, sizeof(riga), "canale %u", CANALE);
  display.drawStr(0, 46, riga);
  display.drawStr(0, 60, dataCorrente[0] ? dataCorrente : "in attesa");
  display.sendBuffer();
#endif
  displayAccesoFinoMs = millis() + DISPLAY_ACCESO_MS;
}

static void spegniDisplay() {
#if DISPLAY_OLED
  display.clearBuffer();
  display.sendBuffer();
  display.setPowerSave(1);
#endif
  displayAccesoFinoMs = 0;
}

static void accendiDisplay() {
#if DISPLAY_OLED
  display.setPowerSave(0);
#endif
  mostraInfoMacchina();
}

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
  // Con USB CDC nativa l'enumerazione puo' richiedere un istante:
  // aspetta al massimo 1,5 s, poi la macchina parte comunque.
  {
    uint32_t inizioSeriale = millis();
    while (!Serial && millis() - inizioSeriale < 1500) delay(10);
  }
  delay(300);
  avvioMs = millis();
  Serial.println();
  Serial.println("UNADDRESSED — avvio");

  if (PIN_LED >= 0) {
    pinMode(PIN_LED, OUTPUT);
    digitalWrite(PIN_LED, LED_ATTIVO_BASSO ? HIGH : LOW);
  }

#if DISPLAY_OLED
  pinMode(PIN_PULSANTE, INPUT_PULLUP);
  Wire.begin(OLED_SDA, OLED_SCL);
  display.begin();
  display.setContrast(OLED_CONTRASTO);
#endif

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
  mostraInfoMacchina();   // poi si spegne da solo: pulsante BOOT per rivederlo
  ultimoBeaconMs = millis();
  ultimoControlloMs = millis();
}

void loop() {
  uint32_t oraMs = millis();

#if DISPLAY_OLED
  // Pulsante BOOT: riaccende l'informazione di macchina per poco.
  bool premuto = digitalRead(PIN_PULSANTE) == LOW;
  if (premuto && !pulsantePremutoPrima) accendiDisplay();
  pulsantePremutoPrima = premuto;
  if (displayAccesoFinoMs != 0 && (int32_t)(oraMs - displayAccesoFinoMs) >= 0) {
    spegniDisplay();
  }
#endif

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
        if (displayAccesoFinoMs != 0) mostraInfoMacchina();
      }
    }
  }

  if (!aggiornamentoInCorso) {
    // Tre beacon in sequenza ravvicinata a ogni intervallo dichiarato.
    // Prova hardware 2027-01-01: a 30 cm, con intervallo 300 TU e nomi
    // sfalsati di 1/3, Android li mostrava intermittenti e quasi mai
    // insieme: la scansione attiva non riceve risposte alle probe e
    // nella breve sosta sul canale intercettava un nome alla volta.
    // Sequenza ravvicinata + intervallo standard 100 TU: se il telefono
    // e' sul canale in quel momento, li vede tutti e tre.
    uint32_t intervalloMs = (uint32_t)INTERVALLO_BEACON_TU * 1024UL / 1000UL;
    if (intervalloMs < 30) intervalloMs = 30;
    if (oraMs - ultimoBeaconMs >= intervalloMs) {
      ultimoBeaconMs = oraMs;
      for (uint8_t i = 0; i < 3; i++) inviaBeacon(i);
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
        if (displayAccesoFinoMs != 0) mostraInfoMacchina();
      }
      if (aggiornamentoDovuto()) {
        tentativiOggi++;
        finestraAggiornamento();
        stampaStato();
        if (displayAccesoFinoMs != 0) mostraInfoMacchina();
      }
    }
  }

  delay(5);
}
