/* clear - clear the terminal screen (ANSI: cursor home, erase display) */
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    /* -x: don't clear the scrollback (accepted for compatibility) */
    if (argc > 1 && strcmp(argv[1], "-x") != 0) {
        fprintf(stderr, "Usage: clear [-x]\n");
        return 2;
    }
    fputs("\033[H\033[2J", stdout);
    return fflush(stdout) == 0 ? 0 : 1;
}
