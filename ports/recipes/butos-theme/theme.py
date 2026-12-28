#!/usr/bin/env python3
"""Writes the "Butos" theme: the same few colors for all that Xfce draws.

usage: theme.py CLEARLOOKS_GTKRC DESTDIR

  usr/share/themes/Butos/gtk-2.0/gtkrc            GTK 2 programs: Clearlooks with other colors
  usr/share/themes/Butos/xfwm4/                   borders of the windows
  usr/share/themes/Butos/xfce-notify-4.0/gtkrc    notifications
  usr/share/gtksourceview-2.0/styles/butos.xml    source code in Mousepad
  etc/xdg/xfce4/terminal/terminalrc               the terminal

gtexted has the same colors in userland/texted/gtk/gtexted.c: change them there too.
"""
import os
import re
import sys

# The outline of the mascot, its hooves, its coat, the cream of its belly, its scarf
WINDOW = "#2a201a"
TEXT_AREA = "#1d1613"
RAISED = "#3d2e25"
EDGE = "#110c0a"
CREAM = "#f3e3cc"
DIM = "#b39c84"
FAINT = "#7d6857"
COAT = "#d99a5f"
SELECTED = "#a35424"
SELECTED_TEXT = "#fff6e6"
UNFOCUSED = "#6b3c20"       # selected, in a widget without the focus
SCARF = "#dd4f48"

# Source code, on TEXT_AREA: 4.5:1 of contrast or more
CODE = {
    "comment": "#a08a75", "string": "#a8bf7b", "number": "#e3a7c0", "keyword": "#ee6c62",
    "type": "#eda65d", "preproc": "#c98bb8", "name": "#86b8ad", "label": "#fff1da",
}

# The 16 of terminals. texted uses them by name: keyword is bright red, type yellow and so on,
# so that in a terminal it has the colors that it has in its own window
TERMINAL = [
    "#3d2e25", SCARF, CODE["string"], CODE["type"], "#7d9cc0", CODE["preproc"], CODE["name"], CREAM,
    CODE["comment"], CODE["keyword"], "#c3d99a", "#f7cf8b", "#a3bfdd", CODE["number"], "#a9d6cb", SELECTED_TEXT,
]


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


# ---------------------------------------------------------------- GTK 2

GTKRC = """
# ---- Butos: what follows is on top of Clearlooks

style "butos" {
	GtkWidget::link-color = "%(coat)s"
	GtkWidget::visited-link-color = "%(preproc)s"
	GtkWidget::cursor-color = "%(coat)s"
	GtkTextView::cursor-color = "%(coat)s"

	bg[PRELIGHT] = "%(raised)s"
	bg[ACTIVE] = "%(edge)s"
	fg[INSENSITIVE] = "%(faint)s"
	text[INSENSITIVE] = "%(faint)s"
	base[INSENSITIVE] = "%(window)s"
	base[ACTIVE] = "%(unfocused)s"
	text[ACTIVE] = "%(selected_text)s"

	engine "clearlooks" {
		style = CLASSIC
		contrast = 0.6
		reliefstyle = 0
		menubarstyle = 0
		toolbarstyle = 0
		scrollbar_color = "%(raised)s"
		radius = 4.0
	}
}
class "GtkWidget" style "butos"

style "butos-button" {
	bg[NORMAL] = "%(raised)s"
	bg[PRELIGHT] = shade (1.25, "%(raised)s")
}
widget_class "*<GtkButton>*" style "butos-button"
widget_class "*<GtkScrollbar>*" style "butos-button"
widget_class "*<GtkComboBox>*" style "butos-button"

# The box and the circle have to be seen when they are empty too
style "butos-check" {
	bg[NORMAL] = "%(faint)s"
	base[NORMAL] = "%(raised)s"
	base[PRELIGHT] = shade (1.25, "%(raised)s")
	text[NORMAL] = "%(coat)s"
	text[PRELIGHT] = "%(coat)s"
}
widget_class "*<GtkCheckButton>" style "butos-check"
widget_class "*<GtkRadioButton>" style "butos-check"

# Panels: buttons without a relief of their own, in the color of the panel
style "butos-panel" {
	bg[NORMAL] = "%(text_area)s"
	bg[PRELIGHT] = "%(raised)s"
	bg[ACTIVE] = "%(selected)s"
	fg[ACTIVE] = "%(selected_text)s"
}
widget "*PanelWindow*" style "butos-panel"
widget "*PanelPlugin*" style "butos-panel"
widget_class "*XfcePanelWindow*" style "butos-panel"
widget_class "*WrapperPlug*" style "butos-panel"

# Names below the icons of the desktop
style "butos-desktop" {
	XfdesktopIconView::label-alpha = 0
	XfdesktopIconView::selected-label-alpha = 200
	XfdesktopIconView::shadow-x-offset = 0
	XfdesktopIconView::shadow-y-offset = 1
	XfdesktopIconView::shadow-color = "%(edge)s"
	XfdesktopIconView::shadow-blur-radius = 3
	fg[NORMAL] = "%(selected_text)s"
	fg[ACTIVE] = "%(selected_text)s"
	base[NORMAL] = "%(text_area)s"
	base[ACTIVE] = "%(selected)s"
}
widget_class "*XfdesktopIconView*" style "butos-desktop"
"""


def gtk(clearlooks, dest):
    with open(clearlooks) as f:
        base = f.read()
    scheme = {
        "bg_color": WINDOW, "fg_color": CREAM, "base_color": TEXT_AREA, "text_color": CREAM,
        "selected_bg_color": SELECTED, "selected_fg_color": SELECTED_TEXT,
        "tooltip_bg_color": RAISED, "tooltip_fg_color": CREAM,
    }
    # Bars with a message on top of a window
    for kind, color in ("info", RAISED), ("question", RAISED), ("warning", "#7a4a16"), ("error", "#8f2a26"), ("other", RAISED):
        scheme[kind + "_bg_color"] = color
        scheme[kind + "_fg_color"] = SELECTED_TEXT
    line = 'gtk-color-scheme = "%s"' % "\\n".join("%s:%s" % c for c in scheme.items())
    base, n = re.subn(r"^gtk-color-scheme *=.*$", lambda m: line, base, flags=re.M)
    if n != 1:
        sys.exit("theme.py: no gtk-color-scheme in " + clearlooks)
    names = dict(window=WINDOW, text_area=TEXT_AREA, raised=RAISED, edge=EDGE, cream=CREAM, faint=FAINT, coat=COAT,
                 selected=SELECTED, unfocused=UNFOCUSED, selected_text=SELECTED_TEXT, preproc=CODE["preproc"])
    write(dest + "/gtk-2.0/gtkrc", base + GTKRC % names)


# ---------------------------------------------------------------- borders of the windows

def rgb(color):
    return [int(color[i:i + 2], 16) for i in (1, 3, 5)]


def mix(a, b, t):
    return "#" + "".join("%02x" % round(x + (y - x) * t) for x, y in zip(rgb(a), rgb(b)))


def xpm(path, rows):
    """rows: lists of colors, None where it is transparent"""
    letters = [chr(c) for c in range(35, 127) if chr(c) not in "\\"]
    colors = {}
    for row in rows:
        for c in row:
            if c not in colors:
                n = len(colors)
                colors[c] = letters[n // len(letters)] + letters[n % len(letters)]
    lines = ["%d %d %d 2" % (len(rows[0]), len(rows), len(colors))]
    lines += ["%s c %s" % (code, c or "None") for c, code in colors.items()]
    lines += ["".join(colors[c] for c in row) for row in rows]
    write(path, "/* XPM */\nstatic char *image[] = {\n%s\n};\n" % ",\n".join('"%s"' % line for line in lines))


TITLE = 27          # height of the title bar
SIDE = 3            # width of the other borders
CORNER = 6          # radius of the ones on top
BUTTON = 22         # width


def title_color(y):
    return EDGE if y == 0 else mix(WINDOW, RAISED, 0.9) if y == 1 else WINDOW


def top_corner(right):
    w = CORNER + 2
    rows = []
    for y in range(TITLE):
        row = []
        for x in range(w):
            dx, dy = CORNER - x - 0.5, CORNER - y - 0.5
            far = (dx * dx + dy * dy) ** 0.5 if dx > 0 and dy > 0 else max(dx, dy)
            if far > CORNER:
                row.append(None)
            elif far > CORNER - 1:
                row.append(EDGE)
            elif far > CORNER - 2 and dy > 0:
                row.append(mix(WINDOW, RAISED, 0.9))
            else:
                row.append(WINDOW)
        rows.append(row[::-1] if right else row)
    return rows


def button(color, sign=None, ink=EDGE):
    """A disc, smoothed on the color of the title bar, with a sign drawn on it"""
    r, cx, cy, n = 6.0, BUTTON / 2, TITLE / 2 + 0.5, 4
    rows = []
    for y in range(TITLE):
        row = []
        for x in range(BUTTON):
            inside = marked = 0
            for i in range(n * n):
                px, py = x + (i % n + 0.5) / n - cx, y + (i // n + 0.5) / n - cy
                if px * px + py * py <= r * r:
                    inside += 1
                    marked += bool(sign and sign(px, py))
            c = mix(title_color(y), color, inside / (n * n))
            row.append(mix(c, ink, marked / (n * n)))
        rows.append(row)
    return rows


SIGNS = {
    "close": lambda x, y: max(abs(x), abs(y)) < 2.8 and abs(abs(x) - abs(y)) < 0.9,
    "maximize": lambda x, y: max(abs(x), abs(y)) < 3 and max(abs(x), abs(y)) > 1.8,
    "hide": lambda x, y: abs(x) < 3 and abs(y) < 0.7,
    "shade": lambda x, y: abs(y + abs(x) - 1) < 0.9 and abs(x) < 3,
    "stick": lambda x, y: x * x + y * y < 4,
    "menu": lambda x, y: abs(x) < 3 and (abs(y - 1.6) < 0.6 or abs(y + 1.6) < 0.6),
}


def xfwm4(dest):
    dest += "/xfwm4/"
    lit = {"close": SCARF, "maximize": COAT, "hide": DIM, "shade": DIM, "stick": DIM, "menu": DIM}
    for state in ("active", "inactive"):
        for i in range(1, 6):
            xpm("%stitle-%d-%s.xpm" % (dest, i, state), [[title_color(y)] * 2 for y in range(TITLE)])
        xpm(dest + "top-left-%s.xpm" % state, top_corner(False))
        xpm(dest + "top-right-%s.xpm" % state, top_corner(True))
        left = [EDGE] + [WINDOW] * (SIDE - 1)
        flat = [[WINDOW]] * (SIDE - 1) + [[EDGE]]
        xpm(dest + "left-%s.xpm" % state, [left] * 2)
        xpm(dest + "right-%s.xpm" % state, [left[::-1]] * 2)
        xpm(dest + "bottom-%s.xpm" % state, [row * 2 for row in flat])
        # Wider than the border: easier to take with the mouse
        foot = [[EDGE] + row * 15 for row in flat]
        xpm(dest + "bottom-left-%s.xpm" % state, foot)
        xpm(dest + "bottom-right-%s.xpm" % state, [row[::-1] for row in foot])
    for name, color in lit.items():
        for toggled in ("", "-toggled") if name in ("maximize", "shade", "stick") else ("",):
            sign = SIGNS[name]
            xpm("%s%s%s-active.xpm" % (dest, name, toggled), button(color, sign if toggled else None))
            xpm("%s%s%s-inactive.xpm" % (dest, name, toggled), button(mix(WINDOW, FAINT, 0.6)))
            xpm("%s%s%s-prelight.xpm" % (dest, name, toggled), button(mix(color, "#ffffff", 0.15), sign))
            xpm("%s%s%s-pressed.xpm" % (dest, name, toggled), button(mix(color, EDGE, 0.3), sign))
    write(dest + "themerc", """\
active_text_color=%s
inactive_text_color=%s
button_offset=5
button_spacing=0
full_width_title=true
maximized_offset=0
show_app_icon=true
title_horizontal_offset=3
title_shadow_active=false
title_shadow_inactive=false
title_vertical_offset_active=1
title_vertical_offset_inactive=1
shadow_delta_height=2
shadow_delta_width=0
shadow_delta_x=0
shadow_delta_y=-2
shadow_opacity=60
""" % (CREAM, FAINT))


# ---------------------------------------------------------------- the others

def notifications(dest):
    write(dest + "/xfce-notify-4.0/gtkrc", """\
style "butos-window" {
	bg[NORMAL] = "%s"
	XfceNotifyWindow::border-color = "%s"
	XfceNotifyWindow::border-radius = 6.0
	XfceNotifyWindow::border-width = 1.0
	XfceNotifyWindow::border-width-hover = 2.0
}
class "XfceNotifyWindow" style "butos-window"

style "butos-button" {
	bg[NORMAL] = "%s"
	bg[PRELIGHT] = "%s"
	fg[NORMAL] = "%s"
	fg[PRELIGHT] = "%s"
}
widget_class "XfceNotifyWindow.*.GtkButton*" style "butos-button"

style "butos-text" {
	fg[NORMAL] = "%s"
	GtkWidget::link-color = "%s"
}
widget_class "XfceNotifyWindow.*.<GtkLabel>" style "butos-text"

style "butos-summary" {
	font_name = "Bold"
}
widget "XfceNotifyWindow.*.summary" style "butos-summary"
""" % (WINDOW, COAT, RAISED, SELECTED, CREAM, SELECTED_TEXT, CREAM, COAT))


def source_code(path):
    styles = [
        ("text", CREAM, TEXT_AREA), ("selection", SELECTED_TEXT, SELECTED), ("cursor", COAT, None),
        ("current-line", None, WINDOW), ("line-numbers", FAINT, WINDOW), ("draw-spaces", FAINT, None),
        ("bracket-match", SELECTED_TEXT, SELECTED), ("bracket-mismatch", SELECTED_TEXT, SCARF),
        ("search-match", EDGE, COAT),
    ]
    code = {
        "comment": "comment", "string": "string", "special-char": "number", "constant": "number", "number": "number",
        "keyword": "keyword", "statement": "keyword", "type": "type", "preprocessor": "preproc",
        "identifier": "name", "builtin": "type", "error": "keyword",
    }
    out = ['<?xml version="1.0" encoding="UTF-8"?>', '<style-scheme id="butos" _name="Butos" version="1.0">',
           "  <author>butos</author>", "  <_description>The colors of the mascot of butos, on dark</_description>"]
    for name, fg, bg in styles:
        out.append('  <style name="%s"%s%s/>' % (name, ' foreground="%s"' % fg if fg else "",
                                                 ' background="%s"' % bg if bg else ""))
    for name, color in code.items():
        out.append('  <style name="def:%s" foreground="%s"%s/>' % (name, CODE[color],
                                                                  ' bold="true"' if color == "keyword" else ""))
    write(path, "\n".join(out + ["</style-scheme>", ""]))


def terminal(path):
    write(path, """\
[Configuration]
ColorForeground=%s
ColorBackground=%s
ColorCursor=%s
ColorSelectionUseDefault=FALSE
ColorSelection=%s
ColorBold=%s
ColorBoldUseDefault=FALSE
ColorPalette=%s
FontName=Monospace 10
MiscBell=FALSE
""" % (CREAM, TEXT_AREA, COAT, SELECTED, SELECTED_TEXT, ";".join(TERMINAL)))


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    clearlooks, pkg = sys.argv[1:]
    theme = pkg + "/usr/share/themes/Butos"
    gtk(clearlooks, theme)
    xfwm4(theme)
    notifications(theme)
    source_code(pkg + "/usr/share/gtksourceview-2.0/styles/butos.xml")
    terminal(pkg + "/etc/xdg/xfce4/terminal/terminalrc")


if __name__ == "__main__":
    main()
