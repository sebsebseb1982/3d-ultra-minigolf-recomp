# Translating the port

The languages are the folders of [`languages/`](../languages). Each one holds a `port.txt` file in UTF-8, and pictures if someone draws them. No programming is needed: edit the file next to the program, then choose the language in *Preferences > Enhancements*.

English and French were written with the port. **German, Spanish and Italian have not been read by a native speaker**: corrections are welcome.

## The text file

```
# a comment
@name = Deutsch
Yes = Ja
Version %s is available. = Version %s ist verfügbar.
@text.8101 = Ein Spiel beginnen
```

- `@name`: the name shown to the player.
- **English text = translation**: the texts of the port. Keep the codes such as `%s`; `\n` is a line break.
- **`@text.N`**: a text of the original game, by its number. **`@menu.N`** and **`@menu/…`**: the menu bar, where `&` stands before the underlined letter. **`@named.N`**: the entries named after the player, with one `%s`. **`@hole.FILE`**: the title of a course.

An empty translation shows the English text. The texts of the original game are only replaced when the player chooses another language than that of the game files: the French version played in French keeps its own.

The fonts only have the letters of Windows-1252, that is Western Europe. Any other one becomes `?`.

`python tools/update_languages.py` tells what is missing, unknown or impossible to show. With `--write`, it adds the missing lines to each file. The tests run the same check.

## The pictures

Most words of the original menus are drawn in pictures: they stay in the language of the game files. To replace one, put a BMP file of 256 colors, **of the same size**, in `languages/<id>/pictures/`. Its name is that of the picture in the DLX file of the game (`MENGDIBS.DLX`, `MFREDIBS.DLX`), such as `IDB_ABOUT.bmp`, or its number. Buttons are five pictures side by side: normal, disabled, selected, pressed, pressed and selected.

Do not send pictures taken from the game, even modified: they cannot be published here. Draw them again. The voices and the films cannot be replaced.

## A new language

Copy `languages/en`, name the folder with the code of the language, translate, and run the script. The game finds it by itself.
