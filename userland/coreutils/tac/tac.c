/* tac [file...]: print the lines of each file in reverse order */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cu.h"

int main(int argc, char *argv[])
{
    int status = 0, i = 1;

    if (argc > 1 && strcmp(argv[1], "--") == 0)
        i++;
    if (i >= argc)
        argv[--i] = "-";
    for (; i < argc; i++) {
        size_t len, end;
        char *data = cu_slurp(argv[i], &len);
        if (data == NULL) {
            status = 1;
            continue;
        }
        /* Lines end at '\n'; a last line without one is printed as is */
        end = len;
        while (end > 0) {
            size_t start = end - 1;
            while (start > 0 && data[start - 1] != '\n')
                start--;
            fwrite(data + start, 1, end - start, stdout);
            end = start;
        }
        free(data);
    }
    return cu_finish(status);
}
