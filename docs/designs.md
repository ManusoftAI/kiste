# Designs

The Kiste has five designs: Sunset, Teal, Paper, Terminal and Neural net. Choose one under Settings, Display. It changes at once.

## Your own design, without building anything

Put a text file on the microSD card, in the folder `kiste/designs`, for example `kiste/designs/seventies.json`. Restart the
Kiste, then your design is in the list. Up to 8 files, up to 8 KB each. If the card is missing at a start, the Kiste shows
Sunset and goes back to your design as soon as it starts with the card again.

[designs/seventies.json](designs/seventies.json) is a complete example. A small one:

```json
{
  "id": "forest",
  "name": "Forest",
  "base": "sunset",
  "bg": "#06140c",
  "card": "#10291a",
  "accent": "#3ddc84",
  "accent2": "#0fa3b1"
}
```

Only `id` is needed. Whatever you leave out comes from `base`: `sunset` (if you do not say), `teal`, `paper`, `terminal` or `neural`.

| Key | Value |
|---|---|
| `id` | up to 23 characters, is saved on the Kiste as your choice |
| `name` | up to 23 characters, for the list |
| `bg`, `card`, `pressed` | ground, cards on it, card while the finger is on it. Black saves battery |
| `fg`, `dim`, `off` | text, less important text, switched off |
| `accent`, `accent2`, `accent_pressed` | the button to talk (runs from `accent` to `accent2`), the same while pressed |
| `ink` | on top of `accent` and `palette` |
| `ok`, `bad`, `warn` | states |
| `ring` | 2 colours for the quotas, they should look different from `bad` |
| `palette` | 4 colours for the symbols. The button takes the 2nd for the kids mode, the 3rd for meetings, the 4th for dictating |
| `listen`, `speak` | up to 5 colours for the wave, from left to right |
| `logo` | the word "kiste" and the time on the idle screen, which is always black: take a light colour |
| `round` | `false`: square corners everywhere |
| `border`, `line` | line around cards, 0 to 4 pixels, and its colour |
| `icon_box` | `true`: symbols on a coloured square |
| `home` | `ball` (one large round button), `tiles` or `clock` (a large clock) |
| `wave` | `bars`, `blocks` or `lines` |
| `think` | `dots`, `cursor` or `net` |
| `deco` | `none`, `scanlines` or `stars` |
| `font` | `round` or `mono` |
| `commands` | `true`: `> talk_` instead of "Talk" |

Colours are written like `"#ff5a36"`. If a file has a mistake, the design is not in the list and the log of the Kiste says
which key is wrong. See it on the PC first: `tests/view/film.sh --stills your.json`.

## A design for everybody

Copy a file in `box/firmware/components/box_ui/themes`, change it, and add it to the list in `ui_theme.c` and to the texts
in `box_config/lang`. No screen has colours of its own, so there is nothing else to do. `tests/view/film.sh --stills` draws
all of them.
