# Frotz for Tanmatsu

[Frotz](https://gitlab.com/DavidGriffith/frotz), the Z-machine interpreter,
on the [Tanmatsu](https://tanmatsu.cloud) badge. It plays Infocom's text
adventures (Zork I, II and III, Beyond Zork, Planetfall, Enchanter, The
Hitchhiker's Guide to the Galaxy and the others) and new stories made with
Inform.

The text uses the whole panel: 80 columns and 24 rows, as on the terminals
the games were written for. Zork Zero and the other version 6 games show
their pictures, Blorb files play their sound effects and music, and
Beyond Zork draws its map.

Version 0.1.0 is [released](https://github.com/annejan/tanmatsu-frotz/releases/tag/v0.1.0)
and [offered to the app repository](https://github.com/Nicolai-Electronics/app-repository/pull/263).

## Stories

The app does not contain any stories. Copy the story files to the folder
`frotz` on the SD card, or to a folder inside it, with a card reader or the
"USB disk drive" app:

| Game | File in the GOG release |
|---|---|
| Zork I | `DATA/ZORK1.DAT` |
| Zork II | `DATA/ZORK2.DAT` |
| Zork III | `DATA/ZORK3.DAT` |
| Beyond Zork | `Data/BEYONDZO.DAT` |
| Zork Zero | `ZORK0.ZIP` and `ZORK0.MG1` (the pictures), in the same folder |

The app finds story files by their contents, not by their names: Infocom's
`.DAT` and `.ZIP` files, `.z3`, `.z5` and `.z8` files, and Blorb files
(`.zblorb`) work. A story file with a Blorb file of the same name next to
it (`.blb` or `.blorb`) gets its sounds from there.

The version 6 games (Zork Zero, Shogun, Journey, Arthur) show the pictures
of Infocom's `.MG1` file when it is next to the story file, with the same
name. Sounds play from Blorb files: AIFF and Ogg Vorbis (MOD music does
not play).

The list of stories has a column with the computer a story is told it runs
on: IBM PC or Amiga. Left and Right change it, for each story. As an IBM
PC, Beyond Zork draws its frame with the PC's box characters and has six
colour schemes (the `COLOR` command); as an Amiga it draws its frame and
map in Infocom's own graphics font, in colour.

## Keys

| Key | What it does |
|---|---|
| Up and Down | The commands you typed before |
| Enter | Sends the command |
| Esc | Clears the line |
| Power button | Back to the list of stories (it asks first: Y or the power button again) |

`save` and `restore` ask for a file name; Enter takes the name shown. The
saved games go next to the story file.

In the list of stories: Up and Down choose, Left and Right change the
computer (IBM PC or Amiga), Enter starts, Esc or the power button goes back
to the launcher.
The list shows the last story you played first.

## Building

ESP-IDF v6.0.2 and badgelink, as for the other Tanmatsu apps:

```
git submodule update --init
make build DEVICE=tanmatsu              # debug: a log in /sd/frotz/log.txt
make build DEVICE=tanmatsu RELEASE=1    # release
make install DEVICE=tanmatsu            # to the badge over badgelink
make run DEVICE=tanmatsu
```

Frotz is a submodule and stays unchanged. The front end in
`components/frotz/port` implements Frotz's interface (the `os_` functions
in `frotz.h`) on a grid of text cells, after Frotz's own dumb front end,
and on a screen of 800 x 480 pixels for the version 6 games. The picture
decoder is from Frotz's X11 front end and the graphics font from its SDL
front end; the Ogg Vorbis decoder is stb_vorbis.

## Licence

GPL-2.0-or-later, as Frotz. See [LICENSE](LICENSE) for the parts.
