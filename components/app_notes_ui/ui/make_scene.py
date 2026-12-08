"""Write main.json for the notes UI. Run after changing the layout.

A list only stops drawing when its direct parent is hidden, so every list sits
directly inside a top-level container that is shown or hidden as a whole.
Screens are transparent; one backdrop underneath carries the background colour.
"""

import json
from pathlib import Path

ASCII = "".join(chr(c) for c in range(32, 127))
CHARSET = ASCII + "ÆØÅæøåÄÖäöÉéÈèÊêÀàÜüßÑñÇç–—‘’“”«»…°·✓"
BOLD = "fonts/DejaVuSans-Bold.ttf"
WHITE, GREY, BLACK = "#F6F6F3", "#A4A4A0", "#000000"
CARD, BUTTON = "#26262B", "#34343A"
PRIORITY_COLORS = {1: "#E5484D", 2: "#F5A524", 3: "#8B8B90"}
# Keep in step with the theme tables in app_notes_ui.c.
ACCENTS = ["#FF4C01", "#3B82F6", "#22C55E", "#A855F7", "#EC4899"]
BACKGROUNDS = ["#000000", "#0B1530", "#08210F", "#202024", "#220C26"]

objects = []


def add(kind, parent, x, y, w, h, **extra):
    objects.append({"type": kind, "parent": parent, "x": x, "y": y, "w": w, "h": h, **extra})
    return len(objects) - 1


def label(parent, x, y, w, h, text, size, color=WHITE, name=None, align="left", **extra):
    if name:
        extra.update(name=name, bind=name, font_charset=CHARSET)
    extra.setdefault("overflow", "ellipsis" if h < 2 * size else "clip")
    return add("label", parent, x, y, w, h, text=text, font_size=size, fg_color=color,
               text_align=align, **extra)


def button(parent, x, y, w, h, callback, text, color=BUTTON, text_color=WHITE,
           size=23, text_name=None, tint=None):
    """tint names a button whose colour the app changes at run time."""
    extra = {"name": tint, "bind": tint, "bind_target": "color"} if tint else {}
    index = add("button", parent, x, y, w, h, callback=callback, bg_color=color,
                radius=h // 2, **extra)
    label(index, 0, 0, w, h, text, size, text_color, name=text_name, align="center",
          font=BOLD)
    return index


def shown_by(name, x=0, y=0, w=480, h=480, hidden=True, parent=-1):
    """A transparent container the app shows and hides."""
    return add("container", parent, x, y, w, h, name=name, bind=name, bind_target="visible",
               hidden=hidden)


add("container", -1, 0, 0, 480, 480, bg_color=BLACK, name="backdrop", bind="backdrop",
    bind_target="color")

# Home: header and bottom bar, shared by the three tabs.
home = shown_by("home", hidden=False)
label(home, 120, 3, 240, 22, " ", 15, GREY, name="user_name", align="center")
button(home, 48, 28, 120, 44, "tab_notes", "Notes", size=19, tint="tab0")
button(home, 176, 28, 128, 44, "tab_todo", "To do", size=19, text_name="todo_tab_text",
       tint="tab1")
button(home, 312, 28, 120, 44, "tab_done", "Done", size=19, tint="tab2")
# Notes tab only: switch between active and archived notes.
switch = shown_by("notes_switch", 90, 78, 300, 30, hidden=False, parent=home)
button(switch, 0, 0, 148, 30, "show_active", "Active", size=16, tint="sw0")
button(switch, 152, 0, 148, 30, "show_archived", "Archived", size=16, tint="sw1")
button(home, 40, 374, 112, 64, "sort", "Date", size=18, text_name="sort_text")
button(home, 336, 374, 104, 64, "settings", "Settings", size=17)
bar_notes = shown_by("bar_notes", 160, 374, 168, 64, hidden=False, parent=home)
button(bar_notes, 0, 0, 168, 64, "talk", "Talk", ACCENTS[0], BLACK, 28, tint="talk_tint")
bar_todo = shown_by("bar_todo", 160, 374, 168, 64, parent=home)
button(bar_todo, 0, 0, 80, 64, "type", "Type", size=19)
button(bar_todo, 86, 0, 82, 64, "speak", "Speak", ACCENTS[0], BLACK, 19, tint="speak_tint")

notes_page = shown_by("notes_page", 24, 114, 432, 250, hidden=False)
add("list", notes_page, 0, 0, 432, 250, name="notes", row_template="note_row",
    item_height=76, item_count=0)
label(notes_page, 16, 60, 400, 70, "No notes yet.\nTap Talk to make one.", 21, GREY,
      name="empty", overflow="clip", bind_target="visible")
label(notes_page, 16, 60, 400, 40, "No archived notes.", 21, GREY, name="empty_archive",
      overflow="clip", bind_target="visible")
todo_page = shown_by("todo_page", 24, 84, 432, 280)
add("list", todo_page, 0, 0, 432, 280, name="todos", row_template="todo_row",
    item_height=92, item_count=0)
label(todo_page, 16, 96, 400, 40, "Nothing here yet.", 21, GREY, name="empty_todo",
      overflow="clip", bind_target="visible")

# Message screen: recording, sending, errors and web setup.
message = shown_by("message")
label(message, 62, 34, 356, 44, "Listening", 28, WHITE, name="message_title",
      align="center", font=BOLD)
label(message, 30, 104, 420, 250, "\n ", 22, WHITE, name="message_body", overflow="clip")
left = shown_by("message_left", 40, 374, 192, 62, hidden=False, parent=message)
button(left, 0, 0, 192, 62, "left", "Discard", text_name="message_left_text")
right = shown_by("message_right", 248, 374, 192, 62, hidden=False, parent=message)
button(right, 0, 0, 192, 62, "right", "Stop", ACCENTS[0], BLACK,
       text_name="message_right_text", tint="right_tint")
solo = shown_by("message_solo", 140, 374, 200, 62, parent=message)
button(solo, 0, 0, 200, 62, "right", "Close", ACCENTS[0], BLACK,
       text_name="message_solo_text", tint="solo_tint")

# Note screen: reviewing a new answer, or reading a saved note.
view = shown_by("view")
label(view, 62, 20, 356, 38, "Title", 25, WHITE, name="view_title", align="center", font=BOLD)
label(view, 40, 68, 184, 26, "Date", 17, GREY, name="view_meta")
add("list", view, 30, 108, 420, 248, name="lines", row_template="line_row",
    item_height=38, item_count=0)
for number, x in ((1, 232), (2, 302), (3, 372)):
    add("container", view, x - 3, 61, 66, 40, bg_color=WHITE, radius=20,
        name=f"ring{number}", bind=f"ring{number}", bind_target="visible", hidden=number != 2)
    button(view, x, 64, 60, 34, f"p{number}", f"P{number}", PRIORITY_COLORS[number], BLACK, 17)
button(view, 24, 366, 130, 60, "left", "Discard", text_name="view_left_text", size=19)
middle = shown_by("view_mid", 175, 366, 130, 60, parent=view)
button(middle, 0, 0, 130, 60, "archive", "Archive", text_name="view_mid_text", size=19)
button(view, 326, 366, 130, 60, "right", "Save", ACCENTS[0], BLACK, 19,
       text_name="view_right_text", tint="view_tint")

# Typing a new to-do.
typing = shown_by("typing_page")
label(typing, 62, 14, 356, 34, "New to-do", 22, WHITE, align="center", font=BOLD)
field = add("container", typing, 40, 56, 400, 52, bg_color=CARD, radius=12)
label(field, 14, 11, 372, 30, " ", 21, WHITE, name="typed", input=True)
add("keyboard", typing, 20, 116, 440, 250, name="keys", font_size=19, bg_color=BLACK,
    fg_color=WHITE, key_color=BUTTON, function_color=CARD, ok_color=ACCENTS[0],
    ok_text_color=BLACK, key_radius=7)
button(typing, 50, 374, 180, 60, "left", "Cancel", size=21)
button(typing, 250, 374, 180, 60, "right", "Add", ACCENTS[0], BLACK, 21, tint="add_tint")

# Settings screen.
settings = shown_by("settings_page")
label(settings, 62, 28, 356, 40, "Settings", 27, WHITE, align="center", font=BOLD)
label(settings, 40, 80, 400, 28, "Name: not set", 20, WHITE, name="settings_user",
      align="center")
label(settings, 40, 120, 400, 26, "Colour", 18, GREY, align="center")
label(settings, 40, 224, 400, 26, "Background", 18, GREY, align="center")
for row_name, callback, colors, y in (("accent", "accent", ACCENTS, 154),
                                      ("shade", "shade", BACKGROUNDS, 258)):
    for index, color in enumerate(colors):
        x = 52 + index * 78
        add("container", settings, x - 4, y - 4, 72, 60, bg_color=WHITE, radius=18,
            name=f"{row_name}_ring{index}", bind=f"{row_name}_ring{index}",
            bind_target="visible", hidden=index != 0)
        swatch = add("button", settings, x, y, 64, 52, callback=f"{callback}{index}",
                     bg_color=color, radius=14)
        if row_name == "shade":
            label(swatch, 0, 0, 64, 52, "Aa", 18, WHITE, align="center")
button(settings, 120, 316, 240, 44, "rotate", "Rotate: 0°", size=19, text_name="rotate_text")
button(settings, 50, 366, 180, 60, "web", "Web setup", size=20)
button(settings, 250, 366, 180, 60, "back", "Back", ACCENTS[0], BLACK, 21, tint="back_tint")

# Recycled rows.
row = add("container", -1, 0, 0, 432, 76, template="note_row", callback="open")
add("container", row, 0, 0, 432, 68, bg_color=CARD, radius=14)
add("container", row, 10, 17, 48, 34, bg_color=PRIORITY_COLORS[2], radius=10,
    name="row_badge", dynamic_color=True)
label(row, 10, 17, 48, 34, "P2", 19, BLACK, name="row_priority", align="center", font=BOLD)
label(row, 70, 5, 350, 32, "Note title", 22, WHITE, name="row_title")
label(row, 70, 38, 350, 24, "Date", 16, GREY, name="row_date")

todo = add("container", -1, 0, 0, 432, 92, template="todo_row", callback="toggle")
add("container", todo, 0, 0, 432, 86, bg_color=CARD, radius=14)
add("container", todo, 12, 24, 38, 38, bg_color="#6A6A72", radius=10, name="todo_box",
    dynamic_color=True)
label(todo, 12, 24, 38, 38, " ", 24, BLACK, name="todo_mark", align="center", font=BOLD)
label(todo, 64, 6, 356, 50, "To-do", 19, WHITE, name="todo_text", overflow="clip")
label(todo, 64, 58, 356, 24, "Note", 15, GREY, name="todo_sub")

line = add("container", -1, 0, 0, 420, 38, template="line_row", callback="line")
add("container", line, 0, 4, 30, 30, bg_color=BLACK, radius=8, name="line_box",
    dynamic_color=True)
label(line, 0, 4, 30, 30, " ", 20, BLACK, name="line_mark", align="center", font=BOLD)
label(line, 40, 5, 380, 28, "Text", 19, WHITE, name="line_text")

scene = {"screen": "notes", "w": 480, "h": 480, "screen_bg": BLACK,
         "font": "fonts/DejaVuSans.ttf", "default_font_size": 22, "swipe": False,
         "objects": objects}
target = Path(__file__).with_name("main.json")
target.write_text(json.dumps(scene, ensure_ascii=False, indent=1), encoding="utf-8")
print(f"{len(objects)} objects -> {target}")
