# Frotz for Tanmatsu

[Frotz](https://gitlab.com/DavidGriffith/frotz), the Z-machine interpreter,
on the [Tanmatsu](https://tanmatsu.cloud) badge. It plays Infocom's text
adventures (Zork I, II and III, Beyond Zork, Planetfall, Enchanter, The
Hitchhiker's Guide to the Galaxy and the others) and new stories made with
Inform.

The text uses the whole panel: 80 columns and 24 rows, as on the terminals
the games were written for.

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

The app finds story files by their contents, not by their names: Infocom's
`.DAT` files, and `.z3`, `.z5` and `.z8` files work. Blorb files
(`.zblorb`) do not work yet.

Zork Zero and the other version 6 games run, but without their pictures.

## Keys

| Key | What it does |
|---|---|
| Up and Down | The commands you typed before |
| Enter | Sends the command |
| Esc | Clears the line |
| Power button | Back to the launcher |

`save` and `restore` ask for a file name; Enter takes the name shown. The
saved games go next to the story file.

In the list of stories: Up and Down choose, Enter starts, Esc goes back to
the launcher. The list shows the last story you played first.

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
in `frotz.h`) on a grid of text cells, after Frotz's own dumb front end.

## Licence

GPL-2.0-or-later, as Frotz. See [LICENSE](LICENSE) for the parts.
