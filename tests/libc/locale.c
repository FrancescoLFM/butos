/* setlocale, message catalogs, iconv, <mntent.h> */

#include <iconv.h>
#include <langinfo.h>
#include <libintl.h>
#include <locale.h>
#include <mntent.h>
#include <stdint.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "t.h"

/* Writes a catalog: pairs of strings, sorted, with their length because of the plurals */
struct msg {
    const char *id, *str;
    uint32_t idlen, strlen;
};
#define M(id, str) { id, str, sizeof id - 1, sizeof str - 1 }

static void write_mo(const char *path, const struct msg *m, uint32_t n)
{
    uint32_t head[7] = { 0x950412DE, 0, n, 28, 28 + n * 8, 0, 0 }, at = 28 + n * 16, pair[2];
    FILE *f = fopen(path, "w");

    CHECK(f != NULL, "create %s", path);
    if (!f)
        return;
    fwrite(head, sizeof head, 1, f);
    for (int t = 0; t < 2; t++)
        for (uint32_t i = 0; i < n; i++) {
            pair[0] = t ? m[i].strlen : m[i].idlen;
            pair[1] = at;
            at += pair[0] + 1;
            fwrite(pair, sizeof pair, 1, f);
        }
    for (int t = 0; t < 2; t++)
        for (uint32_t i = 0; i < n; i++)
            fwrite(t ? m[i].str : m[i].id, (t ? m[i].strlen : m[i].idlen) + 1, 1, f);
    fclose(f);
}

static void messages(void)
{
    static const struct msg it[] = {
        M("", "Content-Type: text/plain; charset=UTF-8\nPlural-Forms: nplurals=2; plural=(n != 1);\n"),
        M("%d file\0%d files", "%d documento\0%d documenti"), M("empty", ""), M("open", "apri"),
    };
    static const struct msg pl[] = {
        M("", "Content-Type: text/plain; charset=UTF-8\nPlural-Forms: nplurals=3; plural=(n==1 ? 0 : n%10>=2 && "
              "n%10<=4 && (n%100<10 || n%100>=20) ? 1 : 2);\n"),
        M("%d file\0%d files", "plik\0pliki\0plikow"),
    };
    static const unsigned long n[] = { 1, 2, 5, 12, 22, 25, 101, 104, 112 };
    static const char *const want[] = { "plik", "pliki", "plikow", "plikow", "pliki", "plikow", "plikow", "pliki", "plikow" };

    mkdir("/tmp/loc", 0755);
    mkdir("/tmp/loc/it", 0755);
    mkdir("/tmp/loc/it/LC_MESSAGES", 0755);
    mkdir("/tmp/loc/pl", 0755);
    mkdir("/tmp/loc/pl/LC_MESSAGES", 0755);
    write_mo("/tmp/loc/it/LC_MESSAGES/test.mo", it, 4);
    write_mo("/tmp/loc/pl/LC_MESSAGES/test.mo", pl, 2);

    CHECK(!strcmp(bindtextdomain("test", "/tmp/loc"), "/tmp/loc"), "bindtextdomain");
    CHECK(!strcmp(textdomain(NULL), "messages"), "default domain");
    CHECK(!strcmp(gettext("open"), "open"), "no catalog");
    CHECK(!strcmp(textdomain("test"), "test"), "textdomain");
    CHECK(!strcmp(gettext("open"), "open"), "locale C");
    CHECK(setlocale(LC_ALL, "it_IT.UTF-8") != NULL, "setlocale it");
    CHECK(!strcmp(gettext("open"), "apri"), "translation");
    CHECK(!strcmp(dgettext("test", "open"), "apri") && !strcmp(dgettext("other", "open"), "open"), "dgettext");
    CHECK(!strcmp(gettext("empty"), "empty") && !strcmp(gettext("unknown"), "unknown"), "untranslated");
    CHECK(!strcmp(ngettext("%d file", "%d files", 1), "%d documento"), "singular");
    CHECK(!strcmp(ngettext("%d file", "%d files", 0), "%d documenti"), "plural");
    CHECK(!strcmp(ngettext("%d dog", "%d dogs", 1), "%d dog") && !strcmp(ngettext("%d dog", "%d dogs", 3), "%d dogs"), "untranslated plural");
    CHECK(setlocale(LC_MESSAGES, "pl_PL.UTF-8") != NULL, "setlocale pl");
    for (int i = 0; i < 9; i++)
        CHECK(!strcmp(ngettext("%d file", "%d files", n[i]), want[i]), "polish %lu: %s", n[i], ngettext("%d file", "%d files", n[i]));
    setenv("LANGUAGE", "xx:it", 1);
    setlocale(LC_MESSAGES, "pl_PL.UTF-8");
    CHECK(!strcmp(gettext("open"), "apri"), "LANGUAGE");
    unsetenv("LANGUAGE");
}

static void locale(void)
{
    char buf[64], *all = NULL;
    struct tm tm = { .tm_mday = 3, .tm_mon = 1, .tm_year = 126, .tm_wday = 2 };

    CHECK(!strcmp(setlocale(LC_ALL, NULL), "C"), "starts as C");
    CHECK(strftime(buf, sizeof buf, "%A %a %B %b", &tm) && !strcmp(buf, "Tuesday Tue February Feb"), "%s", buf);
    CHECK(!setlocale(LC_ALL, "it_IT.ISO-8859-1") && !setlocale(LC_ALL, "nonsense") && !setlocale(LC_ALL, "../x"), "bad names");
    CHECK(!strcmp(setlocale(LC_ALL, NULL), "C"), "unchanged");
    unsetenv("LC_ALL");
    unsetenv("LC_TIME");
    setenv("LANG", "it_IT.UTF-8", 1);
    CHECK(!strcmp(setlocale(LC_ALL, ""), "it_IT.UTF-8"), "from LANG");
    CHECK(strftime(buf, sizeof buf, "%A %a %B %b", &tm) && !strcmp(buf, "martedì mar febbraio feb"), "%s", buf);
    CHECK(!strcmp(nl_langinfo(CODESET), "UTF-8"), "codeset");
    CHECK(setlocale(LC_NUMERIC, "C") != NULL && (all = strdup(setlocale(LC_ALL, NULL))) != NULL && strchr(all, ';'), "mixed");
    setlocale(LC_ALL, "C");
    CHECK(setlocale(LC_ALL, all) != NULL && !strcmp(setlocale(LC_TIME, NULL), "it_IT.UTF-8") &&
          !strcmp(setlocale(LC_NUMERIC, NULL), "C"), "restored from %s", all);
    free(all);
    snprintf(buf, sizeof buf, "%.1f", 1.5);
    CHECK(!strcmp(buf, "1.5"), "numbers don't change");
}

/* Result of a conversion: -1 with errno, or the bytes */
static ssize_t conv(const char *to, const char *from, const char *in, size_t len, char *out, size_t size)
{
    iconv_t cd = iconv_open(to, from);
    char *i = (char *) in, *o = out;
    size_t r;

    if (cd == (iconv_t) -1)
        return -2;
    r = iconv(cd, &i, &len, &o, &size);
    iconv_close(cd);
    return r == (size_t) -1 ? -1 : o - out;
}

static void charsets(void)
{
    char out[64], in[4] = "\xE2\x82", *i, *o;
    size_t il, ol;
    iconv_t cd;

#define IS(to, from, text, res) \
    do { \
        ssize_t n = conv(to, from, text, sizeof text - 1, out, sizeof out); \
        CHECK(n == (ssize_t) sizeof res - 1 && !memcmp(out, res, sizeof res - 1), "%s to %s: %d", from, to, (int) n); \
    } while (0)
    IS("ISO-8859-1", "UTF-8", "perché", "perch\xE9");
    IS("UTF-8", "latin1", "perch\xE9", "perché");
    IS("UTF-8", "ISO-8859-15", "\xA4", "€");
    IS("CP1252", "UTF-8", "€“", "\x80\x93");
    IS("UTF-16LE", "UTF-8", "a€😀", "a\0\xAC\x20\x3D\xD8\x00\xDE");
    IS("UTF-8", "UTF-16BE", "\0a\x20\xAC\xD8\x3D\xDE\x00", "a€😀");
    IS("UTF-8", "UTF-16", "\xFE\xFF\0a", "a");
    IS("UTF-16", "UTF-8", "a", "\xFF\xFE" "a\0");
    IS("UCS-4BE", "UTF-8", "€", "\0\0\x20\xAC");
    IS("ASCII//TRANSLIT", "UTF-8", "perché…", "perche.");
    IS("WCHAR_T", "", "z", "z\0\0\0");
    CHECK(conv("ASCII", "UTF-8", "é", 2, out, 64) == -1 && errno == EILSEQ, "not in ASCII");
    CHECK(conv("UTF-16LE", "UTF-8", "\xC0\x80", 2, out, 64) == -1 && errno == EILSEQ, "malformed");
    CHECK(conv("UTF-16LE", "UTF-8", "\xED\xA0\x80", 3, out, 64) == -1 && errno == EILSEQ, "surrogate");
    CHECK(conv("UTF-16LE", "UTF-8", "abc", 3, out, 4) == -1 && errno == E2BIG, "no room");
    CHECK(conv("KLINGON", "UTF-8", "a", 1, out, 4) == -2 && errno == EINVAL, "unknown");
    /* In pieces */
    cd = iconv_open("ISO-8859-15", "UTF-8");
    i = in, il = 2, o = out, ol = 10;
    CHECK(iconv(cd, &i, &il, &o, &ol) == (size_t) -1 && errno == EINVAL && il == 2 && ol == 10, "incomplete");
    in[2] = '\xAC';
    il = 3;
    CHECK(iconv(cd, &i, &il, &o, &ol) == 0 && il == 0 && ol == 9 && out[0] == '\xA4', "completed");
    CHECK(iconv(cd, NULL, NULL, NULL, NULL) == 0 && iconv_close(cd) == 0, "reset");
}

static void mounts(void)
{
    struct mntent *m, new = { "/dev/x y", "/mnt/a", "ext2", "rw,size=3", 1, 2 };
    FILE *f = setmntent(MOUNTED, "r");
    int root = 0;

    CHECK(f != NULL, "open the mounts");
    while (f && (m = getmntent(f)))
        root += !strcmp(m->mnt_dir, "/") && !strcmp(m->mnt_type, "ext2") && hasmntopt(m, "rw") && !hasmntopt(m, "r");
    CHECK(root == 1, "the root is there");
    endmntent(f);
    f = setmntent("/tmp/fstab", "w+");
    CHECK(addmntent(f, &new) == 0, "addmntent");
    rewind(f);
    m = getmntent(f);
    CHECK(m && !strcmp(m->mnt_fsname, "/dev/x y") && !strcmp(hasmntopt(m, "size"), "size=3") && m->mnt_freq == 1 &&
          m->mnt_passno == 2 && !getmntent(f), "read again");
    endmntent(f);
}

int main(void)
{
    locale();
    setlocale(LC_ALL, "C");
    messages();
    charsets();
    mounts();
    return t_done("locale");
}
