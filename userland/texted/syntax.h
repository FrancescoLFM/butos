/*
 * Syntax highlighting, shared by texted and gtexted.
 *
 * It works on one line at a time. What a line leaves open for the next one (a
 * comment, a string, a here-document) is in a struct hl_state: an editor keeps
 * that of the end of every line, and after a change it only has to go on from
 * the line that changed.
 */
#ifndef TEXTED_SYNTAX_H
#define TEXTED_SYNTAX_H

enum hl_lang {
    LANG_NONE, LANG_C, LANG_SH,
    LANG_ASM,               /* GNU as */
    LANG_NASM,              /* Intel syntax, ; comments */
    LANG_COUNT
};

/* What a byte belongs to */
enum hl_class {
    HL_NORMAL, HL_COMMENT, HL_STRING, HL_NUMBER,
    HL_KEYWORD,             /* and instructions */
    HL_TYPE,                /* C types, commands built in the shell, sizes */
    HL_PREPROC,             /* and directives of the assembler */
    HL_NAME,                /* shell variables, registers, macros being defined */
    HL_LABEL,               /* and functions being defined, in the shell */
    HL_CLASSES
};

/* All zeros at the start of a file */
struct hl_state {
    unsigned mode;          /* private to each language */
    unsigned here;          /* shell: the here-document it is in */
};

/* The language of a file, from its name (or NULL) and its first line */
enum hl_lang hl_detect(const char *path, const char *first, int n);

const char *hl_lang_name(enum hl_lang lang);

/*
 * Goes through a line of n bytes, without its newline, that starts in state st.
 * Returns the state at its end. cls, unless it's NULL, gets the class of every byte.
 */
struct hl_state hl_line(enum hl_lang lang, struct hl_state st, const char *s, int n, unsigned char *cls);

/* 0 if all is well; otherwise says what isn't on standard output */
int hl_self_test(void);

#endif
