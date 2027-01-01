# Direzione, tono, lessico

Questo file dichiara la direzione da cui nascono le frasi. Non è un
generatore: nessuna frase entra in `archivio-terzine.json` senza essere
stata letta, lasciata sedimentare e approvata da Guido. Le candidate
restano fuori dal repository finché non sono approvate.

La direzione può cambiare quando Guido lo decide. Finché non cambia,
resta valida quella scritta qui. Se l'archivio si svuota, non si genera
niente d'emergenza: si aspetta.

## Direzione corrente

- **Data:** 1° gennaio 2027
- **Durata:** finché Guido non la cambia
- **Intento, in parole di Guido:** sospendere la tensione quotidiana,
  distacco dalla frenesia, andare lento, osservazione calma del
  quotidiano, ascolto mediato da azioni mirate.

La direzione astratta non deve entrare nelle frasi così com'è. Va
tradotta in scena: oggetti che restano, gesti non compiuti, una luce o
un rumore che arrivano piano. Se una frase dichiara il tema invece di
farlo accadere, è da scartare o da correggere.

## Tono

- Registrato, piano. Come una cosa notata, non composta per colpire.
- Niente imperativo. Niente io lirico.
- Niente verità universali, niente chiusa a effetto.
- Niente linguaggio da mindfulness o da slogan. Se una frase potrebbe
  stare su una tazza, è sbagliata.
- Le tre frasi di una terzina devono reggere in qualsiasi ordine,
  perché la lista Wi-Fi ordina per segnale, non per intenzione.
  Ognuna deve stare in piedi da sola; se una spiega le altre, va tolta.

## Lessico

Oggetti e luoghi ammessi, da allargare solo con decisione di Guido:
tazza, bicchiere, sedia, tavolo, porta, finestra, davanzale, luce,
ombra, passo, rumore, polvere, chiave, scala, stanza, corridoio.

Verbi ordinari ammessi: restare, entrare, arrivare, spostare, chiudere,
aprire, passare, fermarsi, aspettare, tornare.

Parole astratte da evitare nelle frasi, o da usare rarissimamente e
solo se approvate consapevolmente: tensione, quotidianità, dimensione,
frenesia, ascolto, lentezza, presenza, meditazione, anima, tempo
(come concetto), vita (come concetto).

Mai nomi che impersonino reti, esercizi o istituzioni esistenti, e mai
promesse di servizio: niente che faccia pensare a una connessione vera
o gratuita.

## Forma

- Tre frasi per terzina, ognuna autonoma.
- Minuscole, niente punteggiatura finale.
- Massimo 32 byte UTF-8 per frase, non 32 caratteri: una lettera
  accentata vale 2 byte. Lo script di scelta lo verifica sempre.
- Niente emoji, niente maiuscole da titolo, niente numerazione.
- Lotti brevi in archivio, circa 14 giorni alla volta: il repository è
  pubblico e le frasi future sono leggibili in anticipo, quindi non si
  carica mesi di futuro tutto insieme.

## Come si lavora

1. Guido lascia o cambia la direzione quando vuole, senza ritmo
   obbligato.
2. Le terzine candidate vengono preparate fuori dal repository e
   presentate a Guido, che approva, corregge, scarta o lascia
   sedimentare.
3. Solo le terzine approvate entrano in `archivio-terzine.json`, con un
   id stabile che non si riusa.
4. L'automatismo quotidiano sceglie fra le approvate, valida di nuovo
   le frasi e aggiorna pacchetto e registro. Non scrive frasi nuove.
