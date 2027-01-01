# UNADDRESSED

Questo è un lavoro che sto mettendo in piedi, non è ancora finito e forse
anche quando partirà resterà una cosa un po' in sospeso, che è poi il punto.

Una piccola scheda, un ESP32-C3, emette ogni giorno tre nomi nella lista
delle reti WiFi. Non sono nomi di una rete vera. Dietro non c'è niente a cui
collegarsi, c'è il lucchetto e il lucchetto resta chiuso, perché non esiste
una password che possa aprirlo. I nomi sono tre frasi corte, cose piccole
che di solito non si guardano. In mezzo a tutti quei nomi tecnici, con i
numeri e le sigle dei router, a un certo punto compaiono queste frasi che
non servono a connettersi. È una presenza che sta lì e non chiede niente,
o almeno così la penso io mentre la preparo.

Le frasi non le genera la macchina da sola. Le preparo prima, le lascio
sedimentare, e solo quelle che approvo entrano qui in archivio, a piccoli
lotti. Questo repository è un po' la partitura: ogni giorno un automatismo
sceglie la terzina del giorno fra quelle approvate e la scrive nel registro.
La macchina poi legge il pacchetto dei prossimi giorni e fa il suo lavoro
in silenzio, senza rimandare indietro niente. Se in archivio non ci sono
frasi, l'automatismo non inventa niente e resta tutto fermo in attesa,
che mi sembra più onesto.

Le prime terzine sono entrate in archivio il 1 gennaio 2027 e la scheda
a casa emette gia' le frasi del giorno, in mezzo ai nomi dei router.
Resta una cosa in prova, da guardare per qualche giorno: come i nomi
compaiono sui telefoni, quanto restano, in che ordine si mettono.

Chi vuole capire come scelgo le frasi può guardare `direzione.md`, dove
tengo la direzione del momento e le parole da usare o da evitare. Nella
cartella `firmware` c'è lo sketch della scheda. La scheda ha un piccolo
display suo, ma lì ci stanno solo le informazioni della macchina e dopo
poco si spegne da solo: la parte che conta deve stare nella lista delle
reti, non su uno schermo attaccato alla macchina.

Guido D'Apuzzo (Nymorix)
