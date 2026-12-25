/* tcc -run with arguments, stdin, exit status and atexit */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void bye(void)
{
    printf("atexit\n");
}

int main(int argc, char **argv)
{
    char line[128];
    int total = 0;

    atexit(bye);
    printf("argc=%d", argc);
    for (int i = 1; i < argc; i++)
        printf(" [%s]", argv[i]);
    printf("\n");
    while (fgets(line, sizeof(line), stdin) != NULL)
        total += atoi(line);
    printf("stdin total %d\n", total);
    if (argc > 1 && strcmp(argv[1], "fail") == 0)
        exit(5);
    return 0;
}
