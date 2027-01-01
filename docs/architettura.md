# Architettura

UNADDRESSED è una presenza nella lista delle reti Wi-Fi: tre nomi, tre
frasi corte, un lucchetto che non si apre perché dietro non c'è una rete.
Questo documento dichiara come funziona il sistema, in modo che ciò che
si fa e ciò che si dichiara coincidano.

## Le tre parti

**La scheda di direzione** (fuori da questo repository) è dove Guido
lascia direzione, tono e lessico, e dove le terzine candidate aspettano
in sedimentazione. Solo le terzine approvate da Guido entrano qui.

**Questo repository** è la partitura e il registro. Contiene le terzine
approvate (`archivio-terzine.json`), le regole dichiarate
(`direzione.md`, `regole.json`), la terzina del giorno (`oggi.json`),
il pacchetto dei prossimi 14 giorni (`prossimi.json`) e il registro
delle giornate dichiarate (`registro.json`). Il registro dichiara la
partitura: non prova che la macchina fosse accesa, perché la macchina
non manda telemetria e non deve mandarla.

**La macchina** è un ESP32-C3 che emette tre beacon 802.11 costruiti a
mano, uno per frase, con tre BSSID stabili localmente amministrati
propri, sullo stesso canale fisso, a ritmo regolare e sfalsato. I
beacon dichiarano sicurezza WPA2: nella lista compare il lucchetto, ma
non esiste un access point dietro, nessuna password può riuscire e
nessuno si collega. La macchina emette e non ascolta: niente risposte
alle probe request, niente raccolta di MAC o presenze, niente captive
portal, niente nomi di reti, esercizi o istituzioni esistenti.

Il firmware non è in questo repository per ora. Le credenziali Wi-Fi
della rete di casa, quando servono per scaricare il pacchetto, stanno
solo nella copia locale dello sketch o nella memoria della scheda:
mai nel repository, mai pubblicate.

## Scelta quotidiana

Un automatismo GitHub Actions (`.github/workflows/quotidiano.yml`) gira
ogni notte e lancia `scripts/scegli_terzina.py`. Nessun abbonamento,
nessuna chiave esterna, nessun modello linguistico: lo script è Python
deterministico e lavora solo su terzine già approvate.

- La data è calcolata in Europe/Rome.
- L'ordine di consumo è derivato da hash degli id, ciclo per ciclo: a
  parità di archivio e registro, la scelta è sempre la stessa.
- Una terzina non torna finché tutto l'archivio non è stato usato; a
  cavallo fra un ciclo e l'altro le più recenti vanno in fondo.
- Rieseguire lo script lo stesso giorno non cambia nulla: idempotente.
- Se l'automatismo salta qualche giorno entro la copertura del
  pacchetto già pubblicato (14 giorni), le date mancanti vengono
  dichiarate in sequenza per restare allineati al pacchetto. Oltre,
  il vuoto resta visibile nel registro.
- Prima di scrivere, lo script valida tutto: esattamente tre frasi per
  terzina, massimo 32 byte UTF-8 per frase (le accentate valgono 2
  byte), minuscole, niente punteggiatura finale, niente duplicati,
  niente frasi che promettano un servizio o invitino a collegarsi.
  Se la validazione fallisce, non scrive niente e l'Action segnala
  l'errore: restano i file del giorno prima.
- Con l'archivio vuoto lo script esce con successo senza inventare
  frasi e senza toccare i file. Nessun commit, nessuna presenza
  dichiarata a vuoto.
- Quando restano meno di 14 terzine mai usate nel ciclo, lo script
  lascia un avviso nel log dell'Action: serve un nuovo lotto approvato.

`prossimi.json` contiene 14 giorni a partire da oggi, simulando le
scelte future con la stessa regola. La macchina può scaricarlo in una
breve finestra notturna (connessione alla rete conosciuta, lettura del
JSON pubblico in sola lettura, nessun token sulla scheda) e poi tornare
a emettere; oppure usare il pacchetto già salvato localmente e cambiare
frase ogni giorno anche senza rete. Se lo scaricamento fallisce,
restano le frasi salvate: la presenza non sparisce per un fetch
fallito. In un luogo senza rete conosciuta si precarica un pacchetto
più lungo o si aggiorna a mano.

## Pubblico, a lotti brevi

Il repository è pubblico: partitura e registro leggibili, Actions
gratuita su runner standard, macchina senza segreti. Il rovescio è che
le frasi future sono leggibili in anticipo. Per questo l'archivio si
rifornisce a lotti brevi, circa 14 giorni alla volta, e le candidate in
sedimentazione restano fuori dal repository.

## Limiti dichiarati

- Non sono reti: è un annuncio senza corpo, e questa è la forma scelta,
  non un trucco nascosto. Il lucchetto dichiara una protezione che non
  c'è; va assunto consapevolmente.
- L'ordine delle tre frasi nella lista del telefono non è garantito:
  dipende da segnale, cache di scansione e sistema operativo. Le
  terzine sono composte per reggere in qualsiasi ordine.
- La visibilità dei nomi può variare fra telefoni e versioni di
  sistema. Va verificata dal vivo, a casa, prima di ogni esposizione
  (vedi `prova-casa.md`).
- In luogo pubblico o altrui serve il permesso di chi ospita. Potenza
  di trasmissione ordinaria o ridotta, canale fisso fra 1, 6 e 11,
  modulo certificato, nessuna amplificazione.
