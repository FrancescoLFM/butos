#ifndef _STDIO_H
#define _STDIO_H

#include <features.h>
#include <stddef.h>
#include <stdarg.h>
#include <sys/types.h>

__BEGIN_DECLS

typedef struct __butos_file FILE;
typedef off_t fpos_t;

#define BUFSIZ          4096
#define EOF             (-1)
#define FOPEN_MAX       64
#define FILENAME_MAX    4096
#define L_tmpnam        32
#define L_ctermid       20
#define TMP_MAX         238328
#define P_tmpdir        "/tmp"

#define _IOFBF  0
#define _IOLBF  1
#define _IONBF  2

#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#endif

extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;

FILE   *fopen(const char *__b_restrict, const char *__b_restrict);
FILE   *fdopen(int, const char *);
FILE   *freopen(const char *__b_restrict, const char *__b_restrict, FILE *__b_restrict);
FILE   *fmemopen(void *__b_restrict, size_t, const char *__b_restrict);
FILE   *open_memstream(char **, size_t *);
int     fclose(FILE *);
int     fflush(FILE *);
int     fcloseall(void);

size_t  fread(void *__b_restrict, size_t, size_t, FILE *__b_restrict);
size_t  fwrite(const void *__b_restrict, size_t, size_t, FILE *__b_restrict);
int     fgetc(FILE *);
int     getc(FILE *);
int     getchar(void);
int     getc_unlocked(FILE *);
int     getchar_unlocked(void);
int     ungetc(int, FILE *);
char   *fgets(char *__b_restrict, int, FILE *__b_restrict);
int     fputc(int, FILE *);
int     putc(int, FILE *);
int     putchar(int);
int     putc_unlocked(int, FILE *);
int     putchar_unlocked(int);
int     fputs(const char *__b_restrict, FILE *__b_restrict);
int     puts(const char *);
int     getw(FILE *);
int     putw(int, FILE *);
ssize_t getline(char **__b_restrict, size_t *__b_restrict, FILE *__b_restrict);
ssize_t getdelim(char **__b_restrict, size_t *__b_restrict, int, FILE *__b_restrict);

int     fseek(FILE *, long, int);
long    ftell(FILE *);
int     fseeko(FILE *, off_t, int);
off_t   ftello(FILE *);
void    rewind(FILE *);
int     fgetpos(FILE *__b_restrict, fpos_t *__b_restrict);
int     fsetpos(FILE *, const fpos_t *);
int     feof(FILE *);
int     ferror(FILE *);
void    clearerr(FILE *);
int     fileno(FILE *);
int     setvbuf(FILE *__b_restrict, char *__b_restrict, int, size_t);
void    setbuf(FILE *__b_restrict, char *__b_restrict);
void    setbuffer(FILE *, char *, size_t);
void    setlinebuf(FILE *);
void    flockfile(FILE *);
int     ftrylockfile(FILE *);
void    funlockfile(FILE *);

FILE   *tmpfile(void);
char   *tmpnam(char *);
char   *tempnam(const char *, const char *);
int     remove(const char *);
int     rename(const char *, const char *);
int     renameat(int, const char *, int, const char *);
void    perror(const char *);
FILE   *popen(const char *, const char *);
int     pclose(FILE *);
char   *ctermid(char *);

int     printf(const char *__b_restrict, ...) __b_printflike(1, 2);
int     fprintf(FILE *__b_restrict, const char *__b_restrict, ...) __b_printflike(2, 3);
int     sprintf(char *__b_restrict, const char *__b_restrict, ...) __b_printflike(2, 3);
int     snprintf(char *__b_restrict, size_t, const char *__b_restrict, ...) __b_printflike(3, 4);
int     dprintf(int, const char *__b_restrict, ...) __b_printflike(2, 3);
int     asprintf(char **, const char *, ...) __b_printflike(2, 3);
int     vprintf(const char *__b_restrict, va_list) __b_printflike(1, 0);
int     vfprintf(FILE *__b_restrict, const char *__b_restrict, va_list) __b_printflike(2, 0);
int     vsprintf(char *__b_restrict, const char *__b_restrict, va_list) __b_printflike(2, 0);
int     vsnprintf(char *__b_restrict, size_t, const char *__b_restrict, va_list) __b_printflike(3, 0);
int     vdprintf(int, const char *__b_restrict, va_list) __b_printflike(2, 0);
int     vasprintf(char **, const char *, va_list) __b_printflike(2, 0);

int     scanf(const char *__b_restrict, ...) __b_scanflike(1, 2);
int     fscanf(FILE *__b_restrict, const char *__b_restrict, ...) __b_scanflike(2, 3);
int     sscanf(const char *__b_restrict, const char *__b_restrict, ...) __b_scanflike(2, 3);
int     vscanf(const char *__b_restrict, va_list) __b_scanflike(1, 0);
int     vfscanf(FILE *__b_restrict, const char *__b_restrict, va_list) __b_scanflike(2, 0);
int     vsscanf(const char *__b_restrict, const char *__b_restrict, va_list) __b_scanflike(2, 0);

__END_DECLS

#endif
