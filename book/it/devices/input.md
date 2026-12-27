# Tastiera e mouse

Premi il tasto A. Sullo schermo compare `a`. Oppure `A`, o `q` se la tastiera è francese, o niente se un gioco lo sta usando per girare a sinistra. Quello che la tastiera manda non è una lettera: è il numero di un tasto.

<Diagram name="input" />

## Dal tasto al codice

Una tastiera PS/2 manda uno o più byte, lo *scancode*, quando un tasto va giù, e altri quando torna su. Arrivano con un interrupt, un byte alla volta. Una tastiera USB fa diversamente: a ogni richiesta manda l'elenco di tutti i tasti premuti, con altri numeri.

I due driver traducono entrambi negli stessi *codici di tasto*, quelli di Linux: 30 è il tasto a destra di Caps Lock, qualunque cosa ci sia stampata sopra. Da qui in poi nessuno sa quale tastiera fosse.

Un codice di tasto dice *dove* sta un tasto, non cosa significa. Giochi e server X vogliono questo. Chi scrive testo vuole caratteri.

## Dal codice al carattere

Il layout è una tabella: per ogni tasto, il carattere da solo, con Shift, con AltGr. Nei sorgenti è un file JSON, e uno script lo trasforma in array C quando si compila il kernel.

```json [scripts/keyboard/it-mac.json]
{
    "base": "it",
    "standard": {
        "41": "<",
        "86": "\\"
    },
```

Questo dice "come quello italiano, ma due tasti sono scambiati", perché le tastiere dei Mac li mandano così. `loadkeys` cambia layout a sistema avviato.

Poi ci sono i tasti speciali. Un terminale riceve caratteri, e "freccia su" non lo è. Come su ogni terminale, diventa una sequenza: ESC `[` `A`. Ctrl con una lettera dà i caratteri da 1 a 26: Ctrl+C è il numero 3, che la [disciplina di linea](terminals) trasforma in un segnale.

## Gli eventi

Per i programmi che vogliono più dei caratteri c'è `/dev/input`, con il formato di Linux. Ogni evento è una piccola struttura: quando, di che tipo, quale tasto o asse, che valore.

```text
EV_KEY  KEY_A     1      il tasto va giù
EV_SYN            0      fine del pacchetto
EV_REL  REL_X     5      il mouse va a destra
EV_REL  REL_Y    -2      ...e in su
EV_SYN            0
```

`EV_SYN` chiude il gruppo: il movimento a destra e quello in su sono un solo movimento in diagonale, non due.

I mouse possono essere più d'uno, e vanno e vengono. Ci sono quindi `event0`, `event1`, uno per dispositivo, e due che ci sono sempre, `/dev/input/keyboard` e `/dev/input/mouse`, che riuniscono tutti quelli del loro tipo. Il server X apre questi due e non si preoccupa di cosa è collegato.

Un dettaglio che conta: quando si stacca una tastiera con un tasto premuto, il rilascio non arriva mai. Lo invia il kernel, per ogni tasto che era giù. Altrimenti i programmi crederebbero che il tasto sia ancora premuto.

```c [src/drivers/input/input.c]
    for (unsigned code = 0; code < KEY_CNT; code++)
        if (input_test_bit(dev->key_down, code)) {
            input_key(dev, code, 0);
            released = 1;
        }
```

## Chi sta ascoltando

Con X in funzione, se scrivi una password in una finestra, la shell che aspetta sulla console sotto non deve riceverla. Il server chiede la tastiera tutta per sé con `EVIOCGRAB`: da lì in poi gli eventi vanno solo a lui.

È anche una questione di sicurezza. Chi può leggere `/dev/input/keyboard` vede tutto quello che si scrive, password comprese. I file sono di root e del gruppo `input`.

## Provalo tu

```sh
evtest                      # premi tasti, muovi il mouse; Ctrl+C per finire
loadkeys us                 # layout americano
loadkeys it
```

In `evtest` ogni tasto compare due volte, quando si preme e quando si lascia, e lo stesso tasto ha sempre lo stesso numero, con entrambi i layout.

## Sorgenti

`src/drivers/input/input.c`, `src/drivers/keyboard.c`, `src/drivers/input/ps2.c`, `scripts/keyboard/it.json`, `doc/input.md`
