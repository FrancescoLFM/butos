# Keyboard and mouse

You press the A key. On the screen, `a` appears. Or `A`, or `q` if the keyboard is French, or nothing if a game is using it to turn left. What the keyboard sends is not a letter: it is the number of a key.

<Diagram name="input" />

## From the key to the code

A PS/2 keyboard sends one or more bytes, the *scancode*, when a key goes down, and others when it comes up. They arrive with an interrupt, one byte at a time. A USB keyboard does something else: at each request it sends the list of all the keys that are down, with other numbers.

The two drivers translate both into the same *key codes*, those of Linux: 30 is the key to the right of Caps Lock, whatever is printed on it. From here on nobody knows which keyboard it was.

A key code says *where* a key is, not what it means. Games and the X server want this. Those who write text want characters.

## From the code to the character

The layout is a table: for each key, the character alone, with Shift, with AltGr. In the sources it is a JSON file, and a script turns it into C arrays when the kernel is built.

```json [scripts/keyboard/it-mac.json]
{
    "base": "it",
    "standard": {
        "41": "<",
        "86": "\\"
    },
```

This one says "like the Italian one, but two keys are swapped", because that is how the keyboards of Macs send them. `loadkeys` changes layout while the system is running.

Then there are the special keys. A terminal receives characters, and "up arrow" isn't one. As on every terminal, it becomes a sequence: ESC `[` `A`. Ctrl with a letter gives the characters from 1 to 26: Ctrl+C is number 3, which the [line discipline](terminals) turns into a signal.

## Events

For programs that want more than characters there is `/dev/input`, with the format of Linux. Each event is a small structure: when, what kind, which key or axis, what value.

```text
EV_KEY  KEY_A     1      the key goes down
EV_SYN            0      end of the packet
EV_REL  REL_X     5      the mouse moves right
EV_REL  REL_Y    -2      ...and up
EV_SYN            0
```

`EV_SYN` closes the group: movement to the right and up are one diagonal movement, not two.

There may be more than one mouse, and they come and go. So there are `event0`, `event1`, one for each device, and two that are always there, `/dev/input/keyboard` and `/dev/input/mouse`, which gather all those of their kind. The X server opens these two and doesn't care about what is plugged in.

A detail that matters: when a keyboard is unplugged while a key is down, the release never arrives. The kernel sends it, for every key that was down. Otherwise programs would believe that the key is still pressed.

```c [src/drivers/input/input.c]
    for (unsigned code = 0; code < KEY_CNT; code++)
        if (input_test_bit(dev->key_down, code)) {
            input_key(dev, code, 0);
            released = 1;
        }
```

## Who is listening

With X running, if you type a password in a window, the shell waiting on the console below must not receive it. The server asks for the keyboard for itself with `EVIOCGRAB`: from then on the events go only to it.

It is also a matter of security. Who can read `/dev/input/keyboard` sees everything that is typed, passwords included. The files belong to root and to the group `input`.

## Try it

```sh
evtest                      # press keys, move the mouse; Ctrl+C to end
loadkeys us                 # US layout
loadkeys it
```

In `evtest` each key shows up twice, when pressed and when released, and the same key always has the same number, with either layout.

## Sources

`src/drivers/input/input.c`, `src/drivers/keyboard.c`, `src/drivers/input/ps2.c`, `scripts/keyboard/it.json`, `doc/input.md`
