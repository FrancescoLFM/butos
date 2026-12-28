/*
 * gtexted: texted in a window of its own, with GTK 2.
 *
 *   gtexted [file]       edit file (created on save if it doesn't exist)
 *
 * The text is in a GtkTextBuffer; the colors come from ../syntax.c, the same as
 * in the terminal, and are put only on the lines that are shown. The shell below
 * the text is in a VteTerminal.
 */
#include <errno.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <gdk/gdkkeysyms.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>
#include <vte/vte.h>

#include "../syntax.h"

#define TAB_STOP    8
#define INDENT      4       /* spaces inserted by Tab */
#define FONT        "Monospace 10"

/* What is known of a line, from the first up to where the colors have been computed */
struct info {
    struct hl_state end;    /* at its end */
    gboolean tagged;        /* has its colors */
};

/* A change of the text. Those of one group are undone together */
struct edit {
    guint id, group;
    gboolean insert;
    int pos;                /* in characters */
    GString *text;
};

static GtkWidget *window, *view, *status_left, *status_right;
static GtkWidget *panes, *term_box, *term;          /* term: NULL if there is no shell */
static GtkWidget *find_bar, *find_entry, *find_label;
static GtkTextBuffer *buffer;
static GtkTextTag *tags[HL_CLASSES];
static GtkActionGroup *actions;
static char *path;                      /* NULL: no name yet */
static gboolean latin1;                 /* the file wasn't UTF-8 */

static GArray *lines;                   /* of struct info */
static guint color_idle;
static enum hl_lang lang;
static int chosen = -1;                 /* language picked in the menu; -1: that of the file */

static GQueue undo = G_QUEUE_INIT, redo = G_QUEUE_INIT;     /* of struct edit, last one at the tail */
static guint edit_id, edit_group, saved_id;
static int user_action;                 /* depth */
static gboolean recording = TRUE, can_merge;
static guint cut_id;                    /* the edit of the last Ctrl+K */
static int find_from;                   /* where the search began */

/* ------------------------------------------------------------------ colors */

static char *line_text(int line)
{
    GtkTextIter from, to;

    gtk_text_buffer_get_iter_at_line(buffer, &from, line);
    to = from;
    if (!gtk_text_iter_ends_line(&to))
        gtk_text_iter_forward_to_line_end(&to);
    return gtk_text_buffer_get_text(buffer, &from, &to, TRUE);
}

static void tag_line(int line, int n, const unsigned char *cls)
{
    GtkTextIter from, to;

    gtk_text_buffer_get_iter_at_line(buffer, &from, line);
    to = from;
    gtk_text_iter_forward_line(&to);
    /* Not remove_all_tags(): where there are none it looks for one up to the end of the text */
    for (int c = 1; c < HL_CLASSES; c++)
        gtk_text_buffer_remove_tag(buffer, tags[c], &from, &to);
    for (int i = 0, k; i < n; i = k) {
        for (k = i + 1; k < n && cls[k] == cls[i]; k++)
            ;
        if (cls[i] == HL_NORMAL)
            continue;
        gtk_text_buffer_get_iter_at_line_index(buffer, &from, line, i);
        gtk_text_buffer_get_iter_at_line_index(buffer, &to, line, k);
        gtk_text_buffer_apply_tag(buffer, tags[cls[i]], &from, &to);
    }
}

static void show_position(void);

static gboolean color_lines(gpointer data)
{
    GdkRectangle shown;
    GtkTextIter it;
    int top, bottom;

    (void) data;
    color_idle = 0;
    if (lines->len == 0) {
        char *first = line_text(0);

        lang = chosen >= 0 ? (enum hl_lang) chosen : hl_detect(path, first, (int) strlen(first));
        g_free(first);
        show_position();
    }
    gtk_text_view_get_visible_rect(GTK_TEXT_VIEW(view), &shown);
    gtk_text_view_get_line_at_y(GTK_TEXT_VIEW(view), &it, shown.y, NULL);
    top = gtk_text_iter_get_line(&it);
    gtk_text_view_get_line_at_y(GTK_TEXT_VIEW(view), &it, shown.y + shown.height, NULL);
    bottom = gtk_text_iter_get_line(&it);
    for (int i = MIN((int) lines->len, top); i <= bottom; i++) {
        struct info info = { { 0, 0 }, FALSE };
        unsigned char *cls = NULL;
        char *s;
        int n;

        if (i < (int) lines->len && g_array_index(lines, struct info, i).tagged)
            continue;
        s = line_text(i);
        n = (int) strlen(s);
        if (i >= top)
            cls = g_malloc(n + 1);
        if (i > 0)
            info.end = g_array_index(lines, struct info, i - 1).end;
        info.end = hl_line(lang, info.end, s, n, cls);
        info.tagged = cls != NULL;
        if (i == (int) lines->len)
            g_array_append_val(lines, info);
        else
            g_array_index(lines, struct info, i) = info;
        if (cls != NULL)
            tag_line(i, n, cls);
        g_free(cls);
        g_free(s);
    }
    return FALSE;
}

/* When there is nothing better to do, but before drawing */
static void color_later(void)
{
    if (color_idle == 0)
        color_idle = g_idle_add_full(GDK_PRIORITY_REDRAW - 2, color_lines, NULL, NULL);
}

/* The colors have to be computed again from a line on */
static void lines_changed(int line)
{
    if (line < (int) lines->len)
        g_array_set_size(lines, line);
    color_later();
}

static int dark_theme(void)
{
    GdkColor *base = &gtk_widget_get_style(view)->base[GTK_STATE_NORMAL];

    return base->red + base->green + base->blue < 3 * 0x8000;
}

/*
 * The colors, for text dark on light and light on dark. The latter are those of the theme
 * of butos (ports/recipes/butos-theme/theme.py), which gives them to the terminal and to
 * Mousepad too.
 */
static void set_colors(void)
{
    static const char *const colors[HL_CLASSES][2] = {
        [HL_COMMENT] = { "#7a6654", "#a08a75" }, [HL_STRING] = { "#4c6a1c", "#a8bf7b" },
        [HL_NUMBER] = { "#9c3d68", "#e3a7c0" }, [HL_KEYWORD] = { "#b3262b", "#ee6c62" },
        [HL_TYPE] = { "#8f4a1e", "#eda65d" }, [HL_PREPROC] = { "#7e3f78", "#c98bb8" },
        [HL_NAME] = { "#1f6a60", "#86b8ad" }, [HL_LABEL] = { "#5a2d10", "#fff1da" },
    };
    int dark = dark_theme();

    for (int c = 1; c < HL_CLASSES; c++)
        g_object_set(tags[c], "foreground", colors[c][dark], NULL);
}

static void make_tags(void)
{
    for (int c = 1; c < HL_CLASSES; c++)
        tags[c] = gtk_text_buffer_create_tag(buffer, NULL, NULL);
    g_object_set(tags[HL_KEYWORD], "weight", PANGO_WEIGHT_BOLD, NULL);
    g_object_set(tags[HL_LABEL], "weight", PANGO_WEIGHT_BOLD, NULL);
}

/* ------------------------------------------------------------------ status, numbers */

static int column_of(const GtkTextIter *at)
{
    GtkTextIter it = *at;
    int col = 0;

    gtk_text_iter_set_line_offset(&it, 0);
    for (; gtk_text_iter_compare(&it, at) < 0; gtk_text_iter_forward_char(&it))
        col += gtk_text_iter_get_char(&it) == '\t' ? TAB_STOP - col % TAB_STOP : 1;
    return col;
}

static void show_message(const char *fmt, ...) G_GNUC_PRINTF(1, 2);

static void show_message(const char *fmt, ...)
{
    va_list ap;
    char *s;

    va_start(ap, fmt);
    s = g_strdup_vprintf(fmt, ap);
    va_end(ap);
    gtk_label_set_text(GTK_LABEL(status_left), s);
    g_free(s);
}

static void show_position(void)
{
    GtkTextIter it;
    int n = gtk_text_buffer_get_line_count(buffer);
    char *s;

    /* After the last \n there isn't another line */
    gtk_text_buffer_get_end_iter(buffer, &it);
    if (n > 1 && gtk_text_iter_starts_line(&it))
        n--;

    gtk_text_buffer_get_iter_at_mark(buffer, &it, gtk_text_buffer_get_insert(buffer));
    s = g_strdup_printf("%s   %d line%s   Ln %d, Col %d", hl_lang_name(lang), n, n == 1 ? "" : "s",
                        gtk_text_iter_get_line(&it) + 1, column_of(&it) + 1);
    gtk_label_set_text(GTK_LABEL(status_right), s);
    g_free(s);
}

static void show_title(void)
{
    char *name = path ? g_filename_display_basename(path) : g_strdup("No name");
    char *s = g_strdup_printf("%s%s - Texted", gtk_text_buffer_get_modified(buffer) ? "*" : "", name);

    gtk_window_set_title(GTK_WINDOW(window), s);
    g_free(s);
    g_free(name);
}

static int char_width(void)
{
    PangoLayout *layout = gtk_widget_create_pango_layout(view, "0");
    int w;

    pango_layout_get_pixel_size(layout, &w, NULL);
    g_object_unref(layout);
    return w;
}

static gboolean numbers_shown(void)
{
    return gtk_toggle_action_get_active(GTK_TOGGLE_ACTION(gtk_action_group_get_action(actions, "Numbers")));
}

static void size_numbers(void)
{
    int digits = 1;

    for (int n = gtk_text_buffer_get_line_count(buffer); n >= 10; n /= 10)
        digits++;
    gtk_text_view_set_border_window_size(GTK_TEXT_VIEW(view), GTK_TEXT_WINDOW_LEFT,
                                         numbers_shown() ? MAX(digits, 3) * char_width() + 10 : 0);
}

static gboolean draw_numbers(GtkWidget *w, GdkEventExpose *event, gpointer data)
{
    GtkTextView *v = GTK_TEXT_VIEW(w);
    GdkWindow *left = gtk_text_view_get_window(v, GTK_TEXT_WINDOW_LEFT);
    PangoLayout *layout;
    GtkTextIter it;
    int y, width;

    (void) data;
    if (left == NULL || event->window != left)
        return FALSE;
    gdk_drawable_get_size(left, &width, NULL);
    gtk_text_view_window_to_buffer_coords(v, GTK_TEXT_WINDOW_LEFT, 0, event->area.y, NULL, &y);
    gtk_text_view_get_line_at_y(v, &it, y, NULL);
    layout = gtk_widget_create_pango_layout(w, "");
    do {
        int line, height, w_num;
        char num[16];

        gtk_text_view_get_line_yrange(v, &it, &line, &height);
        gtk_text_view_buffer_to_window_coords(v, GTK_TEXT_WINDOW_LEFT, 0, line, NULL, &y);
        if (y > event->area.y + event->area.height)
            break;
        snprintf(num, sizeof(num), "%d", gtk_text_iter_get_line(&it) + 1);
        pango_layout_set_text(layout, num, -1);
        pango_layout_get_pixel_size(layout, &w_num, NULL);
        gtk_paint_layout(gtk_widget_get_style(w), left, GTK_STATE_INSENSITIVE, FALSE, &event->area, w, NULL,
                         width - w_num - 5, y, layout);
    } while (gtk_text_iter_forward_line(&it));
    g_object_unref(layout);
    return FALSE;
}

/* ------------------------------------------------------------------ undo */

static void edit_free(struct edit *e)
{
    g_string_free(e->text, TRUE);
    g_free(e);
}

static void edits_clear(GQueue *q)
{
    struct edit *e;

    while ((e = g_queue_pop_tail(q)) != NULL)
        edit_free(e);
}

static guint last_id(void)
{
    struct edit *e = g_queue_peek_tail(&undo);

    return e ? e->id : 0;
}

static void show_undo(void)
{
    gtk_action_set_sensitive(gtk_action_group_get_action(actions, "Undo"), !g_queue_is_empty(&undo));
    gtk_action_set_sensitive(gtk_action_group_get_action(actions, "Redo"), !g_queue_is_empty(&redo));
}

static void record(gboolean insert, int pos, const char *s, int n)
{
    struct edit *e = g_queue_peek_tail(&undo);
    glong chars = g_utf8_strlen(s, n);

    if (!recording)
        return;
    edits_clear(&redo);
    if (user_action == 0)
        edit_group++;
    /* Letters typed or deleted one by one are undone together, a word at a time */
    if (can_merge && e != NULL && e->insert == insert && chars == 1 && *s != '\n') {
        char last = e->text->str[e->text->len - 1];

        if (insert && pos == e->pos + g_utf8_strlen(e->text->str, e->text->len) &&
            !(g_ascii_isspace(last) && !g_ascii_isspace(*s))) {
            g_string_append_len(e->text, s, n);
            return;
        }
        if (!insert && pos == e->pos - 1) {
            g_string_prepend_len(e->text, s, n);
            e->pos = pos;
            return;
        }
    }
    e = g_new(struct edit, 1);
    e->id = ++edit_id;
    e->group = edit_group;
    e->insert = insert;
    e->pos = pos;
    e->text = g_string_new_len(s, n);
    g_queue_push_tail(&undo, e);
    can_merge = chars == 1 && *s != '\n';
    show_undo();
}

/* Takes the last group off one list and puts it on the other */
static void edits_replay(GQueue *from, GQueue *to)
{
    struct edit *e = g_queue_peek_tail(from);
    guint group;
    GtkTextIter a, b;

    if (e == NULL)
        return;
    group = e->group;
    recording = FALSE;
    while ((e = g_queue_peek_tail(from)) != NULL && e->group == group) {
        g_queue_pop_tail(from);
        gtk_text_buffer_get_iter_at_offset(buffer, &a, e->pos);
        if (e->insert == (from == &redo)) {
            gtk_text_buffer_insert(buffer, &a, e->text->str, (int) e->text->len);
        } else {
            gtk_text_buffer_get_iter_at_offset(buffer, &b, e->pos + (int) g_utf8_strlen(e->text->str, -1));
            gtk_text_buffer_delete(buffer, &a, &b);
        }
        gtk_text_buffer_place_cursor(buffer, &a);
        g_queue_push_tail(to, e);
    }
    recording = TRUE;
    can_merge = FALSE;
    gtk_text_buffer_set_modified(buffer, last_id() != saved_id);
    gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(view), gtk_text_buffer_get_insert(buffer));
    show_undo();
}

static void on_insert(GtkTextBuffer *b, GtkTextIter *at, char *s, int n, gpointer data)
{
    (void) b, (void) data;
    if (n < 0)
        n = (int) strlen(s);
    if (n == 0)
        return;
    record(TRUE, gtk_text_iter_get_offset(at), s, n);
    lines_changed(gtk_text_iter_get_line(at));
}

static void on_delete(GtkTextBuffer *b, GtkTextIter *from, GtkTextIter *to, gpointer data)
{
    char *s = gtk_text_buffer_get_text(b, from, to, TRUE);

    (void) data;
    if (*s != '\0') {
        record(FALSE, gtk_text_iter_get_offset(from), s, (int) strlen(s));
        lines_changed(gtk_text_iter_get_line(from));
    }
    g_free(s);
}

static void on_begin(GtkTextBuffer *b, gpointer data)
{
    (void) b, (void) data;
    if (user_action++ == 0)
        edit_group++;
}

static void on_end(GtkTextBuffer *b, gpointer data)
{
    (void) b, (void) data;
    user_action--;
}

static void on_changed(GtkTextBuffer *b, gpointer data)
{
    static int digits;
    int n = gtk_text_buffer_get_line_count(b), d = 1;

    (void) data;
    while (n >= 10) {
        n /= 10;
        d++;
    }
    if (d != digits) {
        digits = d;
        size_numbers();
    }
    show_message("%s", "");
    show_position();
}

static void on_mark(GtkTextBuffer *b, GtkTextIter *at, GtkTextMark *mark, gpointer data)
{
    (void) at, (void) data;
    if (mark == gtk_text_buffer_get_insert(b))
        show_position();
}

/* ------------------------------------------------------------------ files */

static void error_dialog(const char *what, const char *name, const char *why)
{
    char *shown = g_filename_display_name(name);
    GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(window), GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE,
                                          "%s %s", what, shown);

    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", why);
    gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    g_free(shown);
}

/* Another text, with nothing to undo */
static void set_text(const char *s, char *name)
{
    GtkTextIter start;

    recording = FALSE;
    gtk_text_buffer_set_text(buffer, s, -1);
    recording = TRUE;
    edits_clear(&undo);
    edits_clear(&redo);
    saved_id = cut_id = 0;
    can_merge = FALSE;
    g_free(path);
    path = name;
    lines_changed(0);
    gtk_text_buffer_get_start_iter(buffer, &start);
    gtk_text_buffer_place_cursor(buffer, &start);
    gtk_text_view_scroll_to_mark(GTK_TEXT_VIEW(view), gtk_text_buffer_get_insert(buffer), 0, FALSE, 0, 0);
    gtk_text_buffer_set_modified(buffer, FALSE);
    show_undo();
    show_title();
    show_message("%s", "");
}

static gboolean file_load(const char *name)
{
    GError *error = NULL;
    char *s, *to;
    gsize n;

    if (!g_file_get_contents(name, &s, &n, &error)) {
        if (g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
            latin1 = FALSE;
            set_text("", g_strdup(name));
            show_message("New file");
            g_error_free(error);
            return TRUE;
        }
        error_dialog("Can't open", name, error->message);
        g_error_free(error);
        return FALSE;
    }
    if (memchr(s, '\0', n) != NULL) {
        error_dialog("Can't open", name, "It isn't a text file.");
        g_free(s);
        return FALSE;
    }
    latin1 = !g_utf8_validate(s, n, NULL);
    if (latin1) {
        char *utf8 = g_convert(s, n, "UTF-8", "ISO-8859-1", NULL, NULL, &error);

        g_free(s);
        if (utf8 == NULL) {
            error_dialog("Can't open", name, error->message);
            g_error_free(error);
            return FALSE;
        }
        s = utf8;
    }
    /* Lines end with \n only, as in the terminal */
    to = s;
    for (char *p = s; *p; p++)
        if (p[0] != '\r' || p[1] != '\n')
            *to++ = *p;
    *to = '\0';
    set_text(s, g_strdup(name));
    if (latin1)
        show_message("The file is in Latin-1, and stays so when it is saved");
    g_free(s);
    return TRUE;
}

static gboolean file_save(const char *name)
{
    GtkTextIter from, to;
    char *s;
    gsize n;
    gboolean ok, as_utf8 = FALSE;
    FILE *f;

    gtk_text_buffer_get_bounds(buffer, &from, &to);
    s = gtk_text_buffer_get_text(buffer, &from, &to, TRUE);
    n = strlen(s);
    if (n > 0 && s[n - 1] != '\n') {
        s = g_realloc(s, n + 2);
        strcpy(s + n++, "\n");
    }
    if (latin1) {
        gsize converted;
        char *old = g_convert(s, n, "ISO-8859-1", "UTF-8", NULL, &converted, NULL);

        as_utf8 = old == NULL;
        if (old != NULL) {
            g_free(s);
            s = old;
            n = converted;
        }
    }
    /* In place: the owner, the mode and the links of the file stay */
    f = fopen(name, "w");
    ok = f != NULL && fwrite(s, 1, n, f) == n;
    if (f != NULL && fclose(f) != 0)
        ok = FALSE;
    g_free(s);
    if (!ok) {
        error_dialog("Can't save", name, g_strerror(errno));
        return FALSE;
    }
    if (as_utf8)
        latin1 = FALSE;
    if (path == NULL || strcmp(path, name) != 0) {
        char *copy = g_strdup(name);

        g_free(path);
        path = copy;
        lines_changed(0);       /* another name, maybe another language */
    }
    saved_id = last_id();
    can_merge = FALSE;
    gtk_text_buffer_set_modified(buffer, FALSE);
    show_title();
    show_message("%lu bytes written%s", (unsigned long) n, as_utf8 ? ", now in UTF-8" : "");
    return TRUE;
}

/* The name of a file that the user picks, or NULL */
static char *choose_file(gboolean save)
{
    GtkWidget *d = gtk_file_chooser_dialog_new(save ? "Save as" : "Open", GTK_WINDOW(window),
                                               save ? GTK_FILE_CHOOSER_ACTION_SAVE : GTK_FILE_CHOOSER_ACTION_OPEN,
                                               GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                               save ? GTK_STOCK_SAVE : GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    GtkFileChooser *c = GTK_FILE_CHOOSER(d);
    char *name = NULL, *cwd, *full, *dir;

    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
    gtk_file_chooser_set_do_overwrite_confirmation(c, TRUE);
    cwd = g_get_current_dir();
    full = path && g_path_is_absolute(path) ? g_strdup(path) : g_build_filename(cwd, path ? path : "x", NULL);
    dir = g_path_get_dirname(full);
    gtk_file_chooser_set_current_folder(c, dir);
    if (save && path != NULL) {
        char *base = g_filename_display_basename(path);

        gtk_file_chooser_set_current_name(c, base);
        g_free(base);
    }
    g_free(dir);
    g_free(full);
    g_free(cwd);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT)
        name = gtk_file_chooser_get_filename(c);
    gtk_widget_destroy(d);
    return name;
}

static gboolean save_as(void)
{
    char *name = choose_file(TRUE);
    gboolean ok = name != NULL && file_save(name);

    g_free(name);
    return ok;
}

static gboolean save(void)
{
    return path ? file_save(path) : save_as();
}

/* FALSE if the text has changes and the user wants to stay with them */
static gboolean may_leave(void)
{
    GtkWidget *d;
    int answer;

    if (!gtk_text_buffer_get_modified(buffer))
        return TRUE;
    d = gtk_message_dialog_new(GTK_WINDOW(window), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE,
                               "Save the changes?");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "Without saving they are lost.");
    gtk_dialog_add_buttons(GTK_DIALOG(d), "_Don't save", GTK_RESPONSE_NO, GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                           GTK_STOCK_SAVE, GTK_RESPONSE_YES, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_YES);
    answer = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    return answer == GTK_RESPONSE_NO || (answer == GTK_RESPONSE_YES && save());
}

/* ------------------------------------------------------------------ search */

static void select_range(const GtkTextIter *from, const GtkTextIter *to)
{
    gtk_text_buffer_select_range(buffer, from, to);
    gtk_text_view_scroll_to_mark(GTK_TEXT_VIEW(view), gtk_text_buffer_get_insert(buffer), 0.1, FALSE, 0, 0);
}

/* Selects the next or previous match from a position; past the end it starts again */
static void find(int offset, gboolean forward)
{
    const char *what = gtk_entry_get_text(GTK_ENTRY(find_entry));
    GtkTextIter it, from, to;
    gboolean found = FALSE;

    if (*what != '\0') {
        gtk_text_buffer_get_iter_at_offset(buffer, &it, offset);
        for (int pass = 0; pass < 2 && !found; pass++) {
            found = forward ? gtk_text_iter_forward_search(&it, what, 0, &from, &to, NULL)
                            : gtk_text_iter_backward_search(&it, what, 0, &from, &to, NULL);
            if (forward)
                gtk_text_buffer_get_start_iter(buffer, &it);
            else
                gtk_text_buffer_get_end_iter(buffer, &it);
        }
    }
    if (found)
        select_range(&from, &to);
    gtk_label_set_text(GTK_LABEL(find_label), found || *what == '\0' ? "" : "Not found");
}

static void find_again(gboolean forward)
{
    GtkTextIter from, to;

    if (*gtk_entry_get_text(GTK_ENTRY(find_entry)) == '\0') {
        gtk_widget_show(find_bar);
        gtk_widget_grab_focus(find_entry);
        return;
    }
    gtk_text_buffer_get_selection_bounds(buffer, &from, &to);
    find(gtk_text_iter_get_offset(forward ? &to : &from), forward);
}

static void on_find_changed(GtkEditable *e, gpointer data)
{
    (void) e, (void) data;
    find(find_from, TRUE);
}

static gboolean on_find_key(GtkWidget *w, GdkEventKey *event, gpointer data)
{
    (void) w, (void) data;
    switch (event->keyval) {
    case GDK_Escape:
        gtk_widget_hide(find_bar);
        gtk_widget_grab_focus(view);
        return TRUE;
    case GDK_Return: case GDK_KP_Enter: case GDK_Down:
        find_again(!(event->state & GDK_SHIFT_MASK));
        return TRUE;
    case GDK_Up:
        find_again(FALSE);
        return TRUE;
    }
    return FALSE;
}

/* ------------------------------------------------------------------ actions */

static void do_new(void)
{
    if (!may_leave())
        return;
    latin1 = FALSE;
    set_text("", NULL);
}

static void do_open(void)
{
    char *name;

    if (!may_leave() || (name = choose_file(FALSE)) == NULL)
        return;
    file_load(name);
    g_free(name);
}

static void do_quit(void)
{
    if (may_leave())
        gtk_main_quit();
}

static gboolean on_close(GtkWidget *w, GdkEvent *event, gpointer data)
{
    (void) w, (void) event, (void) data;
    do_quit();
    return TRUE;
}

static void do_undo(void)
{
    edits_replay(&undo, &redo);
}

static void do_redo(void)
{
    edits_replay(&redo, &undo);
}

/* The keys of the clipboard are for whoever has the focus: the text or the search */
static void clipboard(const char *signal)
{
    GtkWidget *w = gtk_window_get_focus(GTK_WINDOW(window));

    if (w != NULL && w == term) {
        if (strcmp(signal, "paste-clipboard") == 0)
            vte_terminal_paste_clipboard(VTE_TERMINAL(term));
        else
            vte_terminal_copy_clipboard(VTE_TERMINAL(term));
        return;
    }
    g_signal_emit_by_name(w == find_entry ? w : view, signal);
}

static void do_cut(void)
{
    clipboard("cut-clipboard");
}

static void do_copy(void)
{
    clipboard("copy-clipboard");
}

static void do_paste(void)
{
    clipboard("paste-clipboard");
}

/* Ctrl+K: the line goes to the clipboard, after those just cut in the same way */
static void do_cut_line(void)
{
    static GString *cut;
    static int cut_pos;
    GtkTextIter from, to;
    char *s;

    gtk_text_buffer_get_iter_at_mark(buffer, &from, gtk_text_buffer_get_insert(buffer));
    if (cut == NULL)
        cut = g_string_new("");
    if (cut_id == 0 || cut_id != last_id() || cut_pos != gtk_text_iter_get_offset(&from))
        g_string_truncate(cut, 0);
    gtk_text_iter_set_line_offset(&from, 0);
    to = from;
    gtk_text_iter_forward_line(&to);
    s = gtk_text_buffer_get_text(buffer, &from, &to, TRUE);
    if (*s != '\0') {
        g_string_append(cut, s);
        gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), cut->str, (int) cut->len);
        cut_pos = gtk_text_iter_get_offset(&from);
        gtk_text_buffer_begin_user_action(buffer);
        gtk_text_buffer_delete(buffer, &from, &to);
        gtk_text_buffer_end_user_action(buffer);
        can_merge = FALSE;
        cut_id = last_id();
    }
    g_free(s);
}

static void do_find(void)
{
    GtkTextIter from, to;

    if (gtk_text_buffer_get_selection_bounds(buffer, &from, &to) &&
        gtk_text_iter_get_line(&from) == gtk_text_iter_get_line(&to)) {
        char *s = gtk_text_buffer_get_text(buffer, &from, &to, TRUE);

        find_from = gtk_text_iter_get_offset(&from);
        gtk_entry_set_text(GTK_ENTRY(find_entry), s);
        g_free(s);
    }
    find_from = gtk_text_iter_get_offset(&from);
    gtk_label_set_text(GTK_LABEL(find_label), "");
    gtk_widget_show(find_bar);
    gtk_widget_grab_focus(find_entry);
}

static void do_find_next(void)
{
    find_again(TRUE);
}

static void do_find_previous(void)
{
    find_again(FALSE);
}

static void do_goto(void)
{
    GtkWidget *d = gtk_dialog_new_with_buttons("Go to line", GTK_WINDOW(window), GTK_DIALOG_MODAL,
                                               GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                               GTK_STOCK_JUMP_TO, GTK_RESPONSE_OK, NULL);
    GtkWidget *spin = gtk_spin_button_new_with_range(1, gtk_text_buffer_get_line_count(buffer), 1);
    GtkWidget *row = gtk_hbox_new(FALSE, 6);
    GtkTextIter it;

    gtk_text_buffer_get_iter_at_mark(buffer, &it, gtk_text_buffer_get_insert(buffer));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), gtk_text_iter_get_line(&it) + 1);
    gtk_entry_set_activates_default(GTK_ENTRY(spin), TRUE);
    gtk_container_set_border_width(GTK_CONTAINER(row), 8);
    gtk_box_pack_start(GTK_BOX(row), gtk_label_new("Line:"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), spin, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(d))), row, TRUE, TRUE, 0);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    gtk_widget_show_all(d);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK) {
        gtk_spin_button_update(GTK_SPIN_BUTTON(spin));
        gtk_text_buffer_get_iter_at_line(buffer, &it, gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(spin)) - 1);
        gtk_text_buffer_place_cursor(buffer, &it);
        gtk_text_view_scroll_to_mark(GTK_TEXT_VIEW(view), gtk_text_buffer_get_insert(buffer), 0, TRUE, 0, 0.5);
    }
    gtk_widget_destroy(d);
}

static void do_language(GtkAction *action, GtkRadioAction *current, gpointer data)
{
    (void) action, (void) data;
    chosen = gtk_radio_action_get_current_value(current);
    lines_changed(0);
}

/* ------------------------------------------------------------------ terminal */

static void show_terminal(void)
{
    gtk_action_set_sensitive(gtk_action_group_get_action(actions, "CloseTerminal"), term != NULL);
}

static void close_terminal(void)
{
    if (term == NULL)
        return;
    term = NULL;
    gtk_widget_destroy(term_box);       /* the shell gets SIGHUP, if it's still there */
    gtk_widget_grab_focus(view);
    show_terminal();
}

/* On the colors of the text, with the 16 of the terminal of the desktop */
static void color_terminal(void)
{
    static const char *const names[2][16] = {
        { "#2a201a", "#b3262b", "#4c6a1c", "#8f4a1e", "#33587f", "#7e3f78", "#1f6a60", "#b8a48e",
          "#7a6654", "#b3262b", "#4c6a1c", "#9a5b00", "#33587f", "#9c3d68", "#1f6a60", "#f3e3cc" },
        { "#3d2e25", "#dd4f48", "#a8bf7b", "#eda65d", "#7d9cc0", "#c98bb8", "#86b8ad", "#f3e3cc",
          "#a08a75", "#ee6c62", "#c3d99a", "#f7cf8b", "#a3bfdd", "#e3a7c0", "#a9d6cb", "#fff6e6" },
    };
    GtkStyle *style = gtk_widget_get_style(view);
    GdkColor palette[16];
    int dark = dark_theme();

    for (int i = 0; i < 16; i++)
        gdk_color_parse(names[dark][i], &palette[i]);
    vte_terminal_set_colors(VTE_TERMINAL(term), &style->text[GTK_STATE_NORMAL],
                            &style->base[GTK_STATE_NORMAL], palette, 16);
}

/* In the directory of the file */
static void open_terminal(void)
{
    const char *shell = g_getenv("SHELL");
    char *argv[] = { (char *) (shell && g_access(shell, X_OK) == 0 ? shell : "/bin/sh"), NULL };
    char *dir = path ? g_path_get_dirname(path) : NULL;
    GtkWidget *bar;
    GError *error = NULL;

    term = vte_terminal_new();
    vte_terminal_set_font_from_string(VTE_TERMINAL(term), FONT);
    vte_terminal_set_scrollback_lines(VTE_TERMINAL(term), 5000);
    vte_terminal_set_size(VTE_TERMINAL(term), 80, 12);
    color_terminal();
    g_signal_connect(term, "child-exited", G_CALLBACK(close_terminal), NULL);
    term_box = gtk_hbox_new(FALSE, 0);
    bar = gtk_vscrollbar_new(vte_terminal_get_adjustment(VTE_TERMINAL(term)));
    gtk_box_pack_start(GTK_BOX(term_box), term, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(term_box), bar, FALSE, FALSE, 0);
    gtk_paned_pack2(GTK_PANED(panes), term_box, FALSE, TRUE);
    gtk_widget_show_all(term_box);
    if (!vte_terminal_fork_command_full(VTE_TERMINAL(term), VTE_PTY_DEFAULT, dir, argv, NULL, 0, NULL, NULL, NULL,
                                        &error)) {
        close_terminal();
        error_dialog("Can't start", argv[0], error->message);
        g_error_free(error);
    }
    g_free(dir);
    show_terminal();
}

/* Ctrl+T, as in the console: opens it, and then goes from one to the other */
static void do_terminal(void)
{
    if (term == NULL)
        open_terminal();
    else if (gtk_window_get_focus(GTK_WINDOW(window)) == term) {
        gtk_widget_grab_focus(view);
        return;
    }
    if (term != NULL)
        gtk_widget_grab_focus(term);
}

/* While the terminal has the focus the keys are its own: Ctrl+C is not "Copy" */
static gboolean on_window_key(GtkWidget *w, GdkEventKey *event, gpointer data)
{
    guint key = gdk_keyval_to_lower(event->keyval), mods = event->state & gtk_accelerator_get_default_mod_mask();

    (void) data;
    if (term == NULL || gtk_window_get_focus(GTK_WINDOW(window)) != term)
        return FALSE;
    if (key == GDK_t && mods == GDK_CONTROL_MASK)
        return FALSE;
    if (mods == (GDK_CONTROL_MASK | GDK_SHIFT_MASK) && (key == GDK_c || key == GDK_v)) {
        clipboard(key == GDK_c ? "copy-clipboard" : "paste-clipboard");
        return TRUE;
    }
    gtk_window_propagate_key_event(GTK_WINDOW(w), event);
    return TRUE;
}

/* ------------------------------------------------------------------ keys */

static void on_style(GtkWidget *w, GtkStyle *old, gpointer data)
{
    (void) w, (void) old, (void) data;
    set_colors();
    if (term != NULL)
        color_terminal();
}

/* Tab: spaces to the next multiple of INDENT, as in the terminal */
static gboolean on_key(GtkWidget *w, GdkEventKey *event, gpointer data)
{
    GtkTextIter it;

    (void) w, (void) data;
    if (event->keyval != GDK_Tab || (event->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK)))
        return FALSE;
    gtk_text_buffer_begin_user_action(buffer);
    gtk_text_buffer_delete_selection(buffer, TRUE, TRUE);
    gtk_text_buffer_get_iter_at_mark(buffer, &it, gtk_text_buffer_get_insert(buffer));
    gtk_text_buffer_insert(buffer, &it, "        ", INDENT - column_of(&it) % INDENT);
    gtk_text_buffer_end_user_action(buffer);
    gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(view), gtk_text_buffer_get_insert(buffer));
    return TRUE;
}

/* ------------------------------------------------------------------ window */

static const GtkActionEntry entries[] = {
    { "File", NULL, "_File", NULL, NULL, NULL },
    { "New", GTK_STOCK_NEW, NULL, "<Control>n", "New text", do_new },
    { "Open", GTK_STOCK_OPEN, NULL, "<Control>o", "Open a file", do_open },
    { "Save", GTK_STOCK_SAVE, NULL, "<Control>s", "Save", (GCallback) save },
    { "SaveAs", GTK_STOCK_SAVE_AS, NULL, "<Control><Shift>s", NULL, (GCallback) save_as },
    { "Quit", GTK_STOCK_QUIT, NULL, "<Control>q", NULL, do_quit },
    { "Edit", NULL, "_Edit", NULL, NULL, NULL },
    { "Undo", GTK_STOCK_UNDO, NULL, "<Control>z", "Undo", do_undo },
    { "Redo", GTK_STOCK_REDO, NULL, "<Control><Shift>z", "Redo", do_redo },
    { "Cut", GTK_STOCK_CUT, NULL, "<Control>x", NULL, do_cut },
    { "Copy", GTK_STOCK_COPY, NULL, "<Control>c", NULL, do_copy },
    { "Paste", GTK_STOCK_PASTE, NULL, "<Control>v", NULL, do_paste },
    { "CutLine", NULL, "Cut _line", "<Control>k", NULL, do_cut_line },
    { "Search", NULL, "_Search", NULL, NULL, NULL },
    { "Find", GTK_STOCK_FIND, NULL, "<Control>f", "Find", do_find },
    { "Next", NULL, "Find _next", "F3", NULL, do_find_next },
    { "Previous", NULL, "Find _previous", "<Shift>F3", NULL, do_find_previous },
    { "GoTo", GTK_STOCK_JUMP_TO, "_Go to line...", "<Control>g", NULL, do_goto },
    { "View", NULL, "_View", NULL, NULL, NULL },
    { "Terminal", NULL, "_Terminal", "<Control>t", NULL, do_terminal },
    { "CloseTerminal", NULL, "Clos_e terminal", NULL, NULL, close_terminal },
    { "Colors", NULL, "_Colors", NULL, NULL, NULL },
};

static const GtkToggleActionEntry toggles[] = {
    { "Numbers", NULL, "Line _numbers", "<Control>l", NULL, size_numbers, TRUE },
};

/* The value is the language */
static const GtkRadioActionEntry languages[] = {
    { "Auto", NULL, "_Automatic", NULL, NULL, -1 },
    { "None", NULL, "_None", NULL, NULL, LANG_NONE },
    { "C", NULL, "_C", NULL, NULL, LANG_C },
    { "Shell", NULL, "_Shell", NULL, NULL, LANG_SH },
    { "Asm", NULL, "Assembly (_GNU)", NULL, NULL, LANG_ASM },
    { "Nasm", NULL, "Assembly (NAS_M)", NULL, NULL, LANG_NASM },
};

static const char ui[] =
    "<ui><menubar name='Menu'>"
    "<menu action='File'><menuitem action='New'/><menuitem action='Open'/><separator/><menuitem action='Save'/>"
    "<menuitem action='SaveAs'/><separator/><menuitem action='Quit'/></menu>"
    "<menu action='Edit'><menuitem action='Undo'/><menuitem action='Redo'/><separator/><menuitem action='Cut'/>"
    "<menuitem action='Copy'/><menuitem action='Paste'/><menuitem action='CutLine'/></menu>"
    "<menu action='Search'><menuitem action='Find'/><menuitem action='Next'/><menuitem action='Previous'/>"
    "<separator/><menuitem action='GoTo'/></menu>"
    "<menu action='View'><menuitem action='Terminal'/><menuitem action='CloseTerminal'/><separator/>"
    "<menuitem action='Numbers'/><menu action='Colors'><menuitem action='Auto'/><separator/>"
    "<menuitem action='None'/><menuitem action='C'/><menuitem action='Shell'/><menuitem action='Asm'/>"
    "<menuitem action='Nasm'/></menu></menu>"
    "</menubar><toolbar name='Tools'><toolitem action='New'/><toolitem action='Open'/><toolitem action='Save'/>"
    "<separator/><toolitem action='Undo'/><toolitem action='Redo'/><separator/><toolitem action='Find'/>"
    "</toolbar></ui>";

static GtkWidget *make_find_bar(void)
{
    GtkWidget *close = gtk_button_new(), *next, *previous;

    find_bar = gtk_hbox_new(FALSE, 4);
    find_entry = gtk_entry_new();
    find_label = gtk_label_new("");
    previous = gtk_button_new_with_mnemonic("_Previous");
    next = gtk_button_new_with_mnemonic("Ne_xt");
    gtk_container_add(GTK_CONTAINER(close), gtk_image_new_from_stock(GTK_STOCK_CLOSE, GTK_ICON_SIZE_MENU));
    gtk_button_set_relief(GTK_BUTTON(close), GTK_RELIEF_NONE);
    gtk_container_set_border_width(GTK_CONTAINER(find_bar), 2);
    gtk_box_pack_start(GTK_BOX(find_bar), gtk_label_new("Find:"), FALSE, FALSE, 4);
    gtk_box_pack_start(GTK_BOX(find_bar), find_entry, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(find_bar), previous, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(find_bar), next, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(find_bar), find_label, FALSE, FALSE, 4);
    gtk_box_pack_end(GTK_BOX(find_bar), close, FALSE, FALSE, 0);
    g_signal_connect(find_entry, "changed", G_CALLBACK(on_find_changed), NULL);
    g_signal_connect(find_entry, "key-press-event", G_CALLBACK(on_find_key), NULL);
    g_signal_connect(next, "clicked", G_CALLBACK(do_find_next), NULL);
    g_signal_connect(previous, "clicked", G_CALLBACK(do_find_previous), NULL);
    g_signal_connect_swapped(close, "clicked", G_CALLBACK(gtk_widget_hide), find_bar);
    g_signal_connect_swapped(close, "clicked", G_CALLBACK(gtk_widget_grab_focus), view);
    gtk_widget_show_all(find_bar);
    gtk_widget_hide(find_bar);
    gtk_widget_set_no_show_all(find_bar, TRUE);
    return find_bar;
}

static void make_view(void)
{
    PangoFontDescription *font = pango_font_description_from_string(FONT);
    PangoTabArray *tabs;

    view = gtk_text_view_new();
    buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
    lines = g_array_new(FALSE, FALSE, sizeof(struct info));
    gtk_widget_modify_font(view, font);
    pango_font_description_free(font);
    tabs = pango_tab_array_new_with_positions(1, TRUE, PANGO_TAB_LEFT, TAB_STOP * char_width());
    gtk_text_view_set_tabs(GTK_TEXT_VIEW(view), tabs);
    pango_tab_array_free(tabs);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(view), 4);
    g_signal_connect(view, "expose-event", G_CALLBACK(draw_numbers), NULL);
    g_signal_connect(view, "key-press-event", G_CALLBACK(on_key), NULL);
    g_signal_connect(buffer, "insert-text", G_CALLBACK(on_insert), NULL);
    g_signal_connect(buffer, "delete-range", G_CALLBACK(on_delete), NULL);
    g_signal_connect(buffer, "begin-user-action", G_CALLBACK(on_begin), NULL);
    g_signal_connect(buffer, "end-user-action", G_CALLBACK(on_end), NULL);
    g_signal_connect(buffer, "changed", G_CALLBACK(on_changed), NULL);
    g_signal_connect(buffer, "mark-set", G_CALLBACK(on_mark), NULL);
    g_signal_connect(buffer, "modified-changed", G_CALLBACK(show_title), NULL);
}

static void make_window(void)
{
    GtkWidget *box = gtk_vbox_new(FALSE, 0), *scrolled = gtk_scrolled_window_new(NULL, NULL);
    GtkWidget *status = gtk_hbox_new(FALSE, 0);
    GtkUIManager *manager = gtk_ui_manager_new();
    GtkAdjustment *vertical;

    window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_default_size(GTK_WINDOW(window), 760, 540);
    gtk_window_set_icon_name(GTK_WINDOW(window), "accessories-text-editor");
    g_signal_connect(window, "delete-event", G_CALLBACK(on_close), NULL);
    g_signal_connect(window, "key-press-event", G_CALLBACK(on_window_key), NULL);

    make_view();
    status_left = gtk_label_new("");
    status_right = gtk_label_new("");
    actions = gtk_action_group_new("texted");
    gtk_action_group_add_actions(actions, entries, G_N_ELEMENTS(entries), NULL);
    gtk_action_group_add_toggle_actions(actions, toggles, G_N_ELEMENTS(toggles), NULL);
    gtk_action_group_add_radio_actions(actions, languages, G_N_ELEMENTS(languages), -1, G_CALLBACK(do_language), NULL);
    gtk_ui_manager_insert_action_group(manager, actions, 0);
    gtk_window_add_accel_group(GTK_WINDOW(window), gtk_ui_manager_get_accel_group(manager));
    if (!gtk_ui_manager_add_ui_from_string(manager, ui, -1, NULL))
        g_error("the description of the menus is wrong");

    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(scrolled), view);
    vertical = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scrolled));
    g_signal_connect(vertical, "value-changed", G_CALLBACK(color_later), NULL);
    g_signal_connect(vertical, "changed", G_CALLBACK(color_later), NULL);
    gtk_box_pack_start(GTK_BOX(status), status_left, FALSE, FALSE, 6);
    gtk_box_pack_end(GTK_BOX(status), status_right, FALSE, FALSE, 6);
    gtk_box_pack_start(GTK_BOX(box), gtk_ui_manager_get_widget(manager, "/Menu"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), gtk_ui_manager_get_widget(manager, "/Tools"), FALSE, FALSE, 0);
    panes = gtk_vpaned_new();
    gtk_paned_pack1(GTK_PANED(panes), scrolled, TRUE, TRUE);
    gtk_box_pack_start(GTK_BOX(box), panes, TRUE, TRUE, 0);
    show_terminal();
    gtk_box_pack_start(GTK_BOX(box), make_find_bar(), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), status, FALSE, FALSE, 2);
    gtk_container_add(GTK_CONTAINER(window), box);
    /* The theme is only known now, and may change */
    make_tags();
    g_signal_connect(view, "style-set", G_CALLBACK(on_style), NULL);
    gtk_widget_ensure_style(view);
    set_colors();
    gtk_widget_grab_focus(view);
}

int main(int argc, char **argv)
{
    gtk_init(&argc, &argv);
    if (argc > 2 || (argc == 2 && argv[1][0] == '-')) {
        fprintf(stderr, "usage: %s [file]\n", argv[0]);
        return 2;
    }
    make_window();
    set_text("", NULL);
    size_numbers();
    gtk_widget_show_all(window);
    if (argc == 2)
        file_load(argv[1]);
    gtk_main();
    return 0;
}
