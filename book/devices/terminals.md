# Terminals and the console

In the 1970s a terminal was a machine: a keyboard and a printer, at the end of a wire. Programs sent it characters and received characters. The machine is gone, but the model has stayed, and every shell, editor and remote connection still lives in it.

<Diagram name="tty" />

## The line discipline

When a program reads from the terminal it gets a whole line, already corrected: if you typed `sl`, erased and typed `ls`, it only sees `ls`. Someone kept the line aside, showed the characters while you were typing and handled Backspace. It isn't the program, and it isn't the keyboard. It's a layer in the kernel, the *line discipline*.

This is what it does with each character:

1. Is it one that sends a [signal](../processes/signals)? Ctrl+C, Ctrl+Z, Ctrl+\\.
2. Is it for editing? Erase a character, a word, the line.
3. Otherwise it goes in the line being edited, and is *echoed* on the screen.
4. With Enter, the line passes to the queue of those ready to be read, and the readers wake up.

```c [src/drivers/tty.h]
    /* Input ready for read(): canonical mode only has whole lines here */
    uint16_t rbuf[TTY_BUF];
    size_t rhead, rcount;
    /* Line being edited (canonical mode) */
    char line[TTY_BUF];
    size_t line_len;
```

Even Ctrl+D is handled here. It isn't a character, and it doesn't mean "end": it says "give the reader what there is, now". If there is nothing, `read` returns 0, which for a program is the end of the file.

A text editor wants none of this. It needs each key at once and draws on its own. So everything can be turned off through a structure, `termios`, one bit for each behavior. The shell does it too while you type a command (that's how the arrows work), and puts everything back before running it.

## Behind the terminal

`struct tty` doesn't know what it is connected to. It has a pointer to a function that prints, and whoever has a character that arrived calls `tty_input`. There are three kinds:

- the **console**: keyboard and screen. What is printed there goes to the serial port as well, which is why you see it in the terminal where you ran `make run`;
- the **serial port**, `/dev/ttyS0`;
- the **pseudo terminals**.

The last ones have no hardware: at the other end there is a program. `xterm` opens `/dev/ptmx` and gets one end, the *master*. The shell inside the window has the other, `/dev/pts/0`, and to it that's a terminal like any other. What the shell prints is read by `xterm`, which draws it; the keys you press in the window are written by `xterm`, and the line discipline treats them as if they came from a keyboard. `telnetd` does the same thing, with a network connection in place of the window.

## The language of the screen

How does a program clear the screen, or write in red? It sends special sequences of characters, which begin with ESC. They come from the DEC VT100 of 1978:

| Sequence | Effect |
|---|---|
| `ESC [ 2 J` | clear the screen |
| `ESC [ 5 ; 10 H` | cursor to row 5, column 10 |
| `ESC [ 31 m` | red text |
| `ESC [ ? 25 l` | hide the cursor |

`src/drivers/vt.c` interprets them. It is an emulator: a state machine that receives a byte at a time and updates a grid of cells, each with a character and a color. It doesn't draw anything. At the end of each `write` it compares the grid with what is on the screen, and has only the cells that changed drawn:

```c [src/drivers/vt.c]
            while (x < cols && want[x] != have[x]) {
                have[x] = want[x];
                x++;
            }
            if (x == start)
                continue;
            display->draw(start, y, x - start, &want[start]);
```

If a program prints a thousand lines at once, those that have already scrolled away are never drawn. On an emulated video card this makes an enormous difference.

<Shot src="texted.png" alt="The texted editor open on a C source file">`texted`, the editor of butos. It is made only of escape sequences.</Shot>

## Try it

```sh
printf '\033[31mred\033[0m \033[44m blue background \033[0m\n'
stty -a
stty -echo; read x; stty echo; echo "you typed: $x"
tty; ls -l /dev/pts
```

The third line is how a program asks for a password.

## Sources

`src/drivers/tty.c`, `src/drivers/tty.h`, `src/drivers/vt.c`, `src/drivers/pty.c`, `src/drivers/console.c`
