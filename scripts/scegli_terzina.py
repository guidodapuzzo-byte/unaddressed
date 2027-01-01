#!/usr/bin/env python3
"""Sceglie la terzina del giorno per UNADDRESSED.

Legge archivio-terzine.json (solo terzine approvate da Guido), registro.json
e regole.json nella radice del repository e aggiorna:

- oggi.json       la terzina dichiarata per oggi
- prossimi.json   pacchetto di 14 giorni a partire da oggi, così la
                  macchina può cambiare frase ogni giorno anche senza rete
- registro.json   una voce per giorno dichiarato

Proprietà:

- Deterministico: a parità di archivio e registro, la scelta è sempre la
  stessa. L'ordine di consumo è derivato da hash degli id, ciclo per ciclo.
- Idempotente: rieseguire lo script lo stesso giorno non cambia nulla e
  non aggiunge voci al registro.
- Senza ripetizioni premature: una terzina non torna finché tutto
  l'archivio non è stato usato; a cavallo fra un ciclo e l'altro si
  evitano le terzine usate più di recente. Se l'archivio ha meno terzine
  dei giorni del pacchetto, le ripetizioni arrivano solo dopo averle
  usate tutte.
- Archivio vuoto: esce con successo senza inventare frasi e senza toccare
  i file. La presenza aspetta le prime frasi approvate.
- Validazione prima di scrivere: se una terzina non rispetta le regole
  (tre frasi, massimo 32 byte UTF-8 ciascuna, forma dichiarata in
  regole.json, niente promesse di servizio, niente duplicati), lo script
  si ferma con errore e non scrive niente. Restano i file del giorno prima.

Il registro dichiara la partitura, non prova che la macchina fosse accesa:
la macchina non manda telemetria.

Uso:
    python3 scripts/scegli_terzina.py [--root DIR] [--data AAAA-MM-GG]
                                      [--controlla]

--controlla valida soltanto archivio e registro, senza scrivere.
"""

import argparse
import hashlib
import json
import os
import sys
import unicodedata
from datetime import date, datetime, timedelta
from pathlib import Path
from zoneinfo import ZoneInfo

PUNTEGGIATURA_FINALE = ".!?;:,"
RECENTI_DA_EVITARE = 3
# Se l'automatismo salta qualche giorno, le date mancanti vengono riempite
# solo entro la copertura del pacchetto già pubblicato: oltre, il vuoto
# resta dichiarato nel registro invece di essere ricostruito a posteriori.
VUOTO_MASSIMO_DA_RIEMPIRE = 14


class ErroreValidazione(Exception):
    pass


def leggi_json(percorso, obbligatorio=True):
    if not percorso.exists():
        if obbligatorio:
            raise ErroreValidazione(f"manca il file {percorso.name}")
        return None
    try:
        return json.loads(percorso.read_text(encoding="utf-8"))
    except json.JSONDecodeError as errore:
        raise ErroreValidazione(f"{percorso.name} non è JSON valido: {errore}")


def scrivi_json_atomico(percorso, contenuto):
    testo = json.dumps(contenuto, ensure_ascii=False, indent=2) + "\n"
    temporaneo = percorso.with_suffix(percorso.suffix + ".tmp")
    temporaneo.write_text(testo, encoding="utf-8")
    os.replace(temporaneo, percorso)


def hash_voce(data_iso, id_terzina, frasi):
    canonico = json.dumps(
        {"data": data_iso, "id": id_terzina, "frasi": frasi},
        ensure_ascii=False,
        sort_keys=True,
        separators=(",", ":"),
    )
    return hashlib.sha256(canonico.encode("utf-8")).hexdigest()


def valida_frase(frase, regole, contesto):
    forma = regole.get("forma", {})
    byte_massimi = forma.get("byte_massimi_per_frase", 32)
    if not isinstance(frase, str) or not frase:
        raise ErroreValidazione(f"{contesto}: frase vuota o non testuale")
    if frase != frase.strip():
        raise ErroreValidazione(f"{contesto}: spazi ai bordi in {frase!r}")
    if "  " in frase:
        raise ErroreValidazione(f"{contesto}: doppio spazio in {frase!r}")
    for carattere in frase:
        if unicodedata.category(carattere) in ("Cc", "Cf"):
            raise ErroreValidazione(
                f"{contesto}: carattere di controllo in {frase!r}"
            )
    byte = len(frase.encode("utf-8"))
    if byte > byte_massimi:
        raise ErroreValidazione(
            f"{contesto}: {frase!r} occupa {byte} byte UTF-8, "
            f"il massimo è {byte_massimi}"
        )
    if forma.get("minuscole", True) and frase != frase.lower():
        raise ErroreValidazione(f"{contesto}: frase non in minuscole: {frase!r}")
    if forma.get("punteggiatura_finale_vietata", True) and (
        frase[-1] in PUNTEGGIATURA_FINALE
    ):
        raise ErroreValidazione(
            f"{contesto}: punteggiatura finale in {frase!r}"
        )
    frase_minuscola = frase.lower()
    for vietata in regole.get("frasi_vietate", []):
        if vietata.lower() in frase_minuscola:
            raise ErroreValidazione(
                f"{contesto}: {frase!r} contiene {vietata!r}, "
                "promette un servizio o invita a collegarsi"
            )


def valida_archivio(archivio, regole):
    if not isinstance(archivio, dict) or not isinstance(
        archivio.get("terzine"), list
    ):
        raise ErroreValidazione(
            "archivio-terzine.json deve essere un oggetto con una lista 'terzine'"
        )
    forma = regole.get("forma", {})
    frasi_attese = forma.get("frasi_per_terzina", 3)
    terzine = []
    id_visti = set()
    insiemi_visti = set()
    for posizione, voce in enumerate(archivio["terzine"], start=1):
        contesto = f"archivio, terzina numero {posizione}"
        if not isinstance(voce, dict):
            raise ErroreValidazione(f"{contesto}: non è un oggetto")
        id_terzina = voce.get("id")
        if not isinstance(id_terzina, str) or not id_terzina.strip():
            raise ErroreValidazione(f"{contesto}: id mancante o vuoto")
        if id_terzina in id_visti:
            raise ErroreValidazione(f"{contesto}: id duplicato {id_terzina!r}")
        id_visti.add(id_terzina)
        contesto = f"archivio, terzina {id_terzina!r}"
        frasi = voce.get("frasi")
        if not isinstance(frasi, list) or len(frasi) != frasi_attese:
            raise ErroreValidazione(
                f"{contesto}: servono esattamente {frasi_attese} frasi"
            )
        for frase in frasi:
            valida_frase(frase, regole, contesto)
        if len(set(frasi)) != len(frasi):
            raise ErroreValidazione(f"{contesto}: frasi duplicate nella terzina")
        insieme = frozenset(frasi)
        if insieme in insiemi_visti:
            raise ErroreValidazione(
                f"{contesto}: stessa terzina già presente in archivio"
            )
        insiemi_visti.add(insieme)
        terzine.append({"id": id_terzina, "frasi": list(frasi)})
    return terzine


def valida_registro(registro, regole):
    if not isinstance(registro, dict) or not isinstance(registro.get("voci"), list):
        raise ErroreValidazione(
            "registro.json deve essere un oggetto con una lista 'voci'"
        )
    voci = []
    date_viste = set()
    data_precedente = None
    for posizione, voce in enumerate(registro["voci"], start=1):
        contesto = f"registro, voce numero {posizione}"
        if not isinstance(voce, dict):
            raise ErroreValidazione(f"{contesto}: non è un oggetto")
        try:
            giorno = date.fromisoformat(voce.get("data", ""))
        except (TypeError, ValueError):
            raise ErroreValidazione(f"{contesto}: data non valida")
        if giorno in date_viste:
            raise ErroreValidazione(f"{contesto}: data duplicata {giorno}")
        if data_precedente is not None and giorno < data_precedente:
            raise ErroreValidazione(f"{contesto}: date fuori ordine")
        date_viste.add(giorno)
        data_precedente = giorno
        id_terzina = voce.get("id")
        frasi = voce.get("frasi")
        if not isinstance(id_terzina, str) or not id_terzina:
            raise ErroreValidazione(f"{contesto}: id mancante")
        if not isinstance(frasi, list) or len(frasi) != 3:
            raise ErroreValidazione(f"{contesto}: servono esattamente 3 frasi")
        for frase in frasi:
            valida_frase(frase, regole, contesto)
        voci.append(
            {
                "data": giorno.isoformat(),
                "id": id_terzina,
                "frasi": list(frasi),
                "hash": hash_voce(giorno.isoformat(), id_terzina, frasi),
            }
        )
    return voci


def stato_ciclo(storia_id, id_archivio):
    """Ricostruisce ciclo corrente e terzine già usate nel ciclo.

    Restituisce (ciclo, usate, coda_ciclo_precedente): la coda serve a
    tenere in fondo all'ordine del nuovo ciclo le terzine usate per ultime
    nel ciclo precedente, per tutta la durata del ciclo e non solo alla
    prima scelta. Così il pacchetto pubblicato resta coerente giorno dopo
    giorno.
    """
    insieme_archivio = set(id_archivio)
    ciclo = 0
    usate = set()
    ordine_ciclo = []
    coda_precedente = []
    for id_terzina in storia_id:
        if id_terzina not in insieme_archivio:
            continue
        if usate == insieme_archivio:
            quanti = min(RECENTI_DA_EVITARE, max(len(id_archivio) - 1, 0))
            coda_precedente = ordine_ciclo[-quanti:] if quanti else []
            ciclo += 1
            usate = set()
            ordine_ciclo = []
        if id_terzina not in usate:
            ordine_ciclo.append(id_terzina)
        usate.add(id_terzina)
    return ciclo, usate, coda_precedente


def prossima_terzina(storia_id, terzine):
    """La prossima terzina da dichiarare, in modo deterministico."""
    id_archivio = [t["id"] for t in terzine]
    per_id = {t["id"]: t for t in terzine}
    ciclo, usate, coda_precedente = stato_ciclo(storia_id, id_archivio)
    if len(usate) == len(id_archivio):
        quanti = min(RECENTI_DA_EVITARE, max(len(id_archivio) - 1, 0))
        coda_precedente = [i for i in storia_id if i in per_id][-quanti:] if quanti else []
        ciclo += 1
        usate = set()
    disponibili = [i for i in id_archivio if i not in usate]

    def chiave(id_terzina):
        return hashlib.sha256(
            f"unaddressed:ciclo{ciclo}:{id_terzina}".encode("utf-8")
        ).hexdigest()

    disponibili.sort(key=chiave)
    if ciclo > 0 and coda_precedente:
        in_fondo = [i for i in disponibili if i in coda_precedente]
        disponibili = [i for i in disponibili if i not in coda_precedente] + in_fondo
    return per_id[disponibili[0]]


def voce_per(giorno, terzina):
    return {
        "data": giorno.isoformat(),
        "id": terzina["id"],
        "frasi": list(terzina["frasi"]),
        "hash": hash_voce(giorno.isoformat(), terzina["id"], terzina["frasi"]),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument(
        "--root",
        type=Path,
        default=Path(__file__).resolve().parent.parent,
        help="radice del repository (predefinita: cartella sopra scripts/)",
    )
    parser.add_argument(
        "--data",
        type=date.fromisoformat,
        default=None,
        help="giorno da dichiarare, AAAA-MM-GG (predefinito: oggi, Europe/Rome)",
    )
    parser.add_argument(
        "--controlla",
        action="store_true",
        help="valida soltanto, senza scrivere niente",
    )
    argomenti = parser.parse_args()
    radice = argomenti.root

    try:
        regole = leggi_json(radice / "regole.json", obbligatorio=False) or {}
        archivio = leggi_json(radice / "archivio-terzine.json")
        registro = leggi_json(radice / "registro.json")
        terzine = valida_archivio(archivio, regole)
        voci = valida_registro(registro, regole)
    except ErroreValidazione as errore:
        print(f"Errore di validazione: {errore}", file=sys.stderr)
        print("Non è stato scritto niente.", file=sys.stderr)
        return 2

    if argomenti.controlla:
        print(
            f"Controllo riuscito: {len(terzine)} terzine approvate in "
            f"archivio, {len(voci)} voci nel registro."
        )
        return 0

    if not terzine:
        print(
            "Archivio vuoto: nessuna terzina approvata. "
            "Non invento frasi, i file restano come sono, in attesa."
        )
        return 0

    fuso = ZoneInfo(regole.get("fuso_orario", "Europe/Rome"))
    oggi = argomenti.data or datetime.now(fuso).date()
    giorni_pacchetto = int(regole.get("pacchetto_giorni", 14))

    storia = [voce["id"] for voce in voci]
    voce_oggi = next((v for v in voci if v["data"] == oggi.isoformat()), None)

    if voci and date.fromisoformat(voci[-1]["data"]) > oggi:
        print(
            f"Il registro contiene già una data futura "
            f"({voci[-1]['data']}) rispetto a {oggi}. Non scrivo niente.",
            file=sys.stderr,
        )
        return 2

    nuove_voci = []
    if voce_oggi is None:
        primo_giorno = oggi
        if voci:
            ultimo = date.fromisoformat(voci[-1]["data"])
            vuoto = (oggi - ultimo).days
            if 1 < vuoto <= VUOTO_MASSIMO_DA_RIEMPIRE:
                # Giorni saltati dall'automatismo ma coperti dal pacchetto
                # già pubblicato: si dichiarano in sequenza, così registro
                # e pacchetto restano allineati.
                primo_giorno = ultimo + timedelta(days=1)
            elif vuoto > VUOTO_MASSIMO_DA_RIEMPIRE:
                print(
                    f"Avviso: vuoto di {vuoto} giorni nel registro. "
                    "Non lo ricostruisco a posteriori, riparto da oggi."
                )
        giorno = primo_giorno
        while giorno <= oggi:
            terzina = prossima_terzina(storia, terzine)
            voce = voce_per(giorno, terzina)
            nuove_voci.append(voce)
            storia.append(terzina["id"])
            giorno += timedelta(days=1)
        voce_oggi = nuove_voci[-1]

    # Pacchetto: oggi più i giorni seguenti, simulando le scelte future
    # senza registrarle. La simulazione è la stessa regola della scelta
    # quotidiana, quindi il pacchetto resta coerente quando i giorni
    # arrivano davvero, finché l'archivio non cambia.
    storia_simulata = [voce["id"] for voce in voci] + [
        voce["id"] for voce in nuove_voci
    ]
    # La storia simulata deve fermarsi a oggi: le voci future non esistono,
    # ma se il registro ne contenesse sarebbero già state rifiutate sopra.
    giorni = [voce_oggi]
    for scarto in range(1, giorni_pacchetto):
        terzina = prossima_terzina(storia_simulata, terzine)
        giorni.append(voce_per(oggi + timedelta(days=scarto), terzina))
        storia_simulata.append(terzina["id"])

    contenuto_oggi = {
        "stato": "pronta",
        "data": voce_oggi["data"],
        "id": voce_oggi["id"],
        "frasi": voce_oggi["frasi"],
        "hash": voce_oggi["hash"],
    }
    contenuto_prossimi = {
        "stato": "pronta",
        "da": oggi.isoformat(),
        "giorni": giorni,
    }
    contenuto_registro = dict(registro)
    contenuto_registro["voci"] = voci + nuove_voci

    scrivi_json_atomico(radice / "oggi.json", contenuto_oggi)
    scrivi_json_atomico(radice / "prossimi.json", contenuto_prossimi)
    scrivi_json_atomico(radice / "registro.json", contenuto_registro)

    usate_nel_ciclo = stato_ciclo(storia, [t["id"] for t in terzine])[1]
    rimaste = len(terzine) - len(usate_nel_ciclo)
    print(
        f"{oggi}: terzina {voce_oggi['id']!r} dichiarata. "
        f"Pacchetto di {giorni_pacchetto} giorni scritto. "
        f"Terzine mai usate in questo ciclo dopo oggi: {rimaste}."
    )
    if rimaste < giorni_pacchetto:
        print(
            "::warning::Archivio quasi esaurito: restano "
            f"{rimaste} terzine mai usate in questo ciclo. "
            "Serve un nuovo lotto approvato da Guido."
        )
    return 0


if __name__ == "__main__":
    sys.exit(main())
