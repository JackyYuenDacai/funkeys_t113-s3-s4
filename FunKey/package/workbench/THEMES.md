# T113Boy theme packages

Open **Settings → Appearance**. The top row shows three themes per page.
Tap a theme to apply it, or use Left and Right and press A. The check mark
identifies the active theme. All five bundled themes animate across the
full display at a target of 30 updates per second. Use **Motion** to pause
or resume all wallpapers without changing the selected theme.

| Theme | Motion |
| --- | --- |
| [Wave](examples/Wave.t113theme) | Bubbles rise and sway over blue ribbons. |
| [Arcade](examples/Arcade.t113theme) | Pixel shooting stars cross the sunset. |
| [Pocket](examples/Pocket.t113theme) | Leaves drift down the green LCD grid. |
| [Aurora](examples/Aurora.t113theme) | Lights shimmer and float across the northern sky. |
| [Matrix](examples/Matrix.t113theme) | Streams of OCR-A characters fall behind the controls. |

![Wave, Arcade, Pocket and Aurora on Home and Settings](examples/motion.jpg)

Wave, Arcade and Pocket load their small packs from
`/usr/share/t113boy/builtin` so they work during USB sharing. If the
pack is unavailable, the original still design remains usable. Choose
**Export** to get an editable copy in `Theme/` with the scenery, sprite
sheet and movement formulas. Give it a new name before loading it.

Aurora and Matrix are copied to `Theme/` when Startup first creates the
folder. If you have an older still Aurora, save a copy of any edits before
replacing it with the linked pack and choosing **Reload**.

## Load a theme

1. Start the handheld with its SD data mounted. Startup uses Theme/ for packages and Wallpapers/ for loose pictures.
2. Open **Settings → USB & FTP**. Choose **Share SD over USB** or **Start FTP over Wi-Fi** on a trusted network.
3. Copy a `.t113theme` file to **Theme** on that drive. Loose JPG and PNG files go in **Wallpapers**.
4. Finish transfers. For USB, eject the disk on the PC and reclaim storage on the handheld. For FTP, choose **Stop FTP**.
5. Reclaiming through Startup reloads the active pack. For new packs open **Appearance** or choose **Reload**. Use the arrows beside the swatches to see the next page. Select the theme.

To change only the wallpaper, use the bottom arrows to preview each image.
Choose **Apply wallpaper** to save it. **Theme background** restores the
packaged image or built-in scenery. B discards an unapplied preview. The
launcher center-crops pictures to 1080 × 1240. Use that size to avoid cropping.
Selecting a custom package loads its included background.

## Make a portable package

Choose **Export** to write the active style, colors, displayed wallpaper
and any custom icons, sprites and animation rules to a new `Theme/Custom-01.t113theme` file. The number
advances without overwriting an existing file. You can also start with
[Aurora](examples/Aurora.t113theme). Both are ordinary ZIP files.

Open the file with a ZIP utility or rename it to `.zip` and extract it.
Edit the UTF-8 `theme.ini` and replace artwork as desired. ZIP the **contents**
of the directory, without a containing folder or OS metadata. Rename the
archive to end in `.t113theme`. A package can have these entries.

```
theme.ini
wallpaper.png
icons/sleep.png
icons/restart.png
icons/power.png
```

A minimal manifest follows. Only name and style are required. Missing
colors, icons, font and backdrop inherit from the style.

```ini
[theme]
name=My Arcade
style=arcade
font=pixel
backdrop=arcade
wallpaper=wallpaper.png

[colors]
background=#130E32
tile=#282057
text=#FFF6EB
secondary=#D0C4FF
focus=#FFDA65
blue=#5EF3FF
orange=#FF9975
violet=#E8ABFF
gold=#FFDE64
danger=#FF8196
border=#6754A4
shadow=#0E0825
```

- **style** accepts wave, arcade or pocket. **font** accepts smooth, pixel or atlas.
  The technical data views keep their fixed-width layout. **backdrop** also
  accepts flat for solid color. Use a short name of up to 47 UTF-8 bytes.
- **wallpaper** matches the root entry wallpaper.png or wallpaper.jpg.
  To use procedural scenery alone, omit both this key and the file.
  Images are limited to 16 MiB, 8192 pixels per side and 12 megapixels
  for PNG or 24 megapixels for JPEG.
- **icons** are transparent square PNGs from 16 to 256 pixels per side,
  up to 512 KiB each. The font sheet below has a separate size requirement. Leave enough contrast for selected and unselected
  cards. The following lowercase filenames are supported, each with a
  `.png` extension.

```
sleep restart power brightness play minus plus home settings menu
chip gamepad grid document pins scope console screen info colors
folder save search card gallery clock pulse usb wifi bluetooth battery
sound gesture ok cancel back star layers warning up down in out
toolbox music pause previous next particles
```

Packages are limited to 24 MiB compressed and uncompressed. Keep up to 48
custom packages and 512 loose images in the two folders. The loader rejects
unknown paths, duplicate assets, links and encrypted entries. It never runs
scripts or extracts an archive into the filesystem.

## Cache

Startup keeps decoded artwork in memory. On launch it checks the selected
file's name, length and modification time against one package cache and
one loose wallpaper cache under `/mnt/FunKey/workbench`. It validates the
cache layout and CRC before use. The in-game System Menu uses the same cache. A cache
miss loads the source again. **Reload** forces a fresh read after editing a
file even if the filesystem timestamp and size stayed the same. An invalid replacement keeps the loaded theme. On a fresh launch a missing
package falls back to Wave. Keep the original packages on the SD card.

## Packaged fonts

Matrix uses the [open OCR-A font](https://sourceforge.net/projects/ocr-a-font/)
by John Sauter (public domain). Its bold glyphs supply the menu text, digital rain and wallpaper. To use your own, set **font=atlas** and supply **icons/font.png**
as a 480 × 480 RGBA image. Put printable ASCII 32–126 in row-major order
in 48 × 48 cells, ten per row. Put the ink inside the central 32 columns
of each cell. The renderer uses alpha for coverage and the current text
color for ink. Non-ASCII labels and aligned diagnostic columns use the
built-in fonts.

![Matrix on Home, Settings and Power](examples/matrix.jpg)

## Programmable wallpaper

[Matrix](examples/Matrix.t113theme) supplies a static wallpaper, all 48 control
icons, a 6 × 6 sheet of glyphs in `icons/particles.png` and the program below
in `theme.ini`. Edit the formulas and replace the sheet to make a different
effect. The handheld generates the movement at runtime. No frame sequence,
external interpreter or rebuild is required. The sheet is a square RGBA PNG
subject to the same size limits as an icon. Its side must divide evenly by
`grid`. Omit the animation section for a still theme.

```ini
[animation]
x=0
y=0
width=1080
height=1240
grid=6
size=24
count=52
trail=8
fps=30
panel_opacity=56
dx=0
dy=2 index 3 % + input 33 / + music 2 * +
opacity=95 hour 6 < hour 21 > + 30 * - battery 20 < battery 0 > * 25 * -
change=4 input 6 / + music 6 * +
```

The rectangle uses display pixels measured from the upper left. Matrix
animates the full display behind translucent cards. Panel opacity is a
percentage from 0 to 100. Focused cards stay more opaque for contrast. A
pack can choose any area inside 1080 × 1240. Larger areas cost more CPU.
Choose 1–30 updates per second, 1–16 sprites per side, 4–48 pixels per
sprite, 1–64 particles and 1–12 sprites per trail. The product of count,
trail and size squared must stay within 400,000 pixels.

Each particle evaluates four integer formulas per update. `dx` and `dy` are
movement in pixels (−48 to 48). `opacity` and the chance of choosing another
sprite (`change`) are percentages. Write operands first, then the operator.
For example, `2 music 4 * +` moves two pixels while idle and six while playing.

| Input | Value |
| --- | --- |
| tick, index | Update number modulo 32768 and zero-based particle index |
| random | A new value from 0 to 99 per particle per update |
| input | 100 after navigation or touch, falling by 12 per update |
| music | 1 during Music playback, 0 while paused or stopped |
| hour | Local handheld clock hour, 0–23 |
| battery | Handheld charge percentage, −1 if unknown |
| page | Current Startup page number from src/wb.h |

Use space-separated signed integers and `+`, `-`, `*`, `/`, `%`, `<`, `>`.
Comparisons return 0 or 1. Division and remainder by zero give 0.
Intermediate results saturate at ±32767. Each expression is limited to 191
bytes and 16 stack slots and must end with one value. There is no file,
network, process or loop instruction.

**Settings → Appearance → Motion** switches animation on or off globally.
Startup uses the pack's frame rate during navigation. After 10 seconds
without input, it limits wallpaper updates to 5 per second. The next
navigation input restores the pack's rate. This leaves display refresh,
brightness, idle sleep settings and game speed unchanged.
The switch is separate from the exported program. Sleep and color bars
suspend updates. After editing, eject on the host and reclaim storage in
Startup, or tap **Reload** to reread the active pack without restarting.
