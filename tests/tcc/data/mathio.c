/* stdio, malloc, string, math (-lm), float formatting */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int cmp(const void *a, const void *b)
{
    double x = *(const double *) a, y = *(const double *) b;
    return (x > y) - (x < y);
}

int main(void)
{
    double v[6] = { 3.5, -1.25, 2.0, 1e10, 0.1, -7.0 };
    char *buf = malloc(256);
    FILE *f;
    char line[64];
    int n;

    qsort(v, 6, sizeof(v[0]), cmp);
    for (int i = 0; i < 6; i++)
        printf("%g ", v[i]);
    printf("\n");
    printf("%.6f %.3e %.10g\n", sqrt(2.0), exp(1.0), atan(1.0) * 4);
    printf("%.4f %.4f %.4f\n", sin(M_PI / 6), cos(M_PI / 3), pow(2.0, 0.5));
    printf("%.2f %ld %d\n", floor(-2.5), lround(2.5), (int) fabs(-3.0));
    printf("%f %e\n", 1.0 / 3, 6.02214076e23);
    printf("float %.3f long double %.5Lf\n", 1.5f * 2.25f, 1.0L / 7);
    snprintf(buf, 256, "%08.3f|%-6d|%x|%s", -3.14159, 42, 255, "str");
    printf("%s\n", buf);
    free(buf);

    f = fopen("/tmp/mathio.txt", "w");
    if (f == NULL)
        return 1;
    for (int i = 1; i <= 3; i++)
        fprintf(f, "%d %g\n", i, i * 0.5);
    fclose(f);
    f = fopen("/tmp/mathio.txt", "r");
    n = 0;
    while (fgets(line, sizeof(line), f) != NULL)
        n += (int) strlen(line);
    fclose(f);
    remove("/tmp/mathio.txt");
    printf("bytes %d\n", n);
    printf("strtod %g atoi %d\n", strtod("2.5e3", NULL), atoi("-17"));
    return 0;
}
