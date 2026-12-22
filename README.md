# FlowerMachine

A jingle machine: a grid of pads, each holding one sound, that plays the moment
you click it.

![The main window](assets/screenshot.png)

Sixty-four pads to a page, up to sixteen pages, switched with tabs. Click a pad
and it plays. Click it again and it starts over. Starting a pad stops whatever
else was playing, so one sound follows another cleanly - except for a pad set
to **Loop**, which keeps running underneath until you stop it yourself or hit
**STOP ALL** (or Esc). A whole row or column can be played in order from one
right-click, for a run of stings or a bed of adverts.

Useful anywhere a sound has to land on cue and not a second later: a radio show,
a podcast, a theatre, a stream, a live set, a rehearsal room.

Windows 10 or later, 64-bit.

## Getting it

Download `FlowerMachineSetup.exe` from
[Releases](https://github.com/CardamomFlower/FlowerMachine/releases) and run it.

It installs for you alone, into `%LOCALAPPDATA%\Programs\FlowerMachine`, so it
never asks for an administrator password. Three tick-boxes, all on to start
with, offer a Start Menu entry, a desktop shortcut and the `.fmpreset` file
association. Uninstall it from Settings > Apps like anything else; your presets
are left where they are unless you tick the box that says otherwise.

## Filling it

Drag an audio file from Explorer onto any pad, or double-click an empty one to
browse. To load a whole page at once, right-click the page tab and pick **Fill
page from folder...**, which drops the folder's files into the empty pads in
name order.

![The page menu](assets/page-menu.png)

The same menu renames a page, and the **+** at the right adds one. When there
are more pages than fit the window, arrows appear at each end of the strip to
move along it, and the mouse wheel scrolls it. No page is ever hidden, so every
one keeps its right-click menu.

## Arranging

**Edit layout**, in the top bar, unlocks the arrangement. While it is lit, drag
a pad onto another cell to move it there - onto a pad that is already there and
the two trade places - and drag a page tab along the strip to move the page.
Nothing is loaded again, and a pad that is playing keeps playing where it lands.
While Edit layout is on, a click on a pad plays nothing, and the status line
says so; click the button again to go back to playing. It is always off when
FlowerMachine starts.

## A pad

Each pad carries a title - the file name until you rename it - a **Stop**
button, a **Loop** toggle and a **Gain** knob running from -24 to +18 dB, which
a double-click puts back to zero. While it plays it shows the time remaining
and a progress bar. Rest the pointer on a pad for a moment and it names itself,
which is what you want on a small board, where a squeezed pad gives up its time
line and shortens the title to fit.

The colour band along the top is yours to use however you like: by kind, by
segment, by whoever is on next. **Colour...** offers five ready-made bands, the
wheel, and the custom colours you have used before - the last eight are kept, so
a custom band can go on a second pad without writing its code down.

Right-click a pad for the rest. The same menu plays a whole **row** or
**column** in sequence, starting from that pad and stopping at the edge of the
grid. Each sound starts a short moment after the one before it ends - the queue
is watched thirty times a second, so it is a quick hand-over and not a butt
join; if two sounds have to run together, put the join inside one file. The
pads still to come are outlined and carry a dot, so you can see what is queued
before it goes out.

The queue is settled the moment you start it: empty pads, missing pads and pads
that failed to load are left out, and one you clear or point somewhere else
while it waits is passed over rather than waited for. Deleting the audio file
itself mid-run changes nothing - a loaded pad plays from memory. **Loop** is
ignored inside a sequence, so a looping pad plays once and hands on - the
toggle itself is untouched, and clicking that pad on its own still loops. A bed
you started by hand before the sequence keeps running underneath it.

The run ends when you press Stop on the pad that is sounding, press **STOP
ALL**, click a loaded pad by hand, change page, or open another preset. A click
on an empty or missing pad starts nothing and so ends nothing. Pressing
Stop on a pad that is only waiting its turn drops that one from the queue and
leaves the rest running. Only one sequence runs at a time.

![A pad playing, and the pad menu](assets/cart-menu.png)

## The timeline

**Timeline...** in a pad's menu opens its sound in a window of its own. The
board and **STOP ALL** keep working while it is open, and every change is heard
as you make it. The audio file itself is never touched: the settings are kept in
the preset.

![The timeline of a pad](assets/timeline.png)

- **Start and end.** Drag the two handles to choose the part the pad plays; a
  pad set to Loop goes round between them. **Whole file** puts them back. The
  mouse wheel zooms in on the pointer for an exact cut, and the bar underneath
  moves along the file.
- **Cue points.** Double-click the waveform to add one, up to eight on a pad.
  Press its number and the pad plays from there. Drag its line to move it, and
  right-click it to remove it. While the pad is playing, **Add cue** marks the
  spot you are hearing. A click on the pad itself always plays from the start
  handle.
- **Brake.** With it on, the pad's Stop slows the sound to a standstill over
  about a second, like a turntable switched off. A second press cuts it short.
  STOP ALL is immediate whatever the pad is set to.

## Presets

`File > Save` writes a `.fmpreset` file: your pages, your pads, their titles,
colours, gains, loop flags, trims and cue points. The audio itself is never
copied; a preset points at your own library.

Each pad remembers both where its file is and where it sits relative to the
preset, so moving a preset together with its audio folder keeps everything
working - useful when the machine you prepare on and the machine you play from
are not the same. If a file has genuinely gone, the pad is marked **missing**
and keeps its name so you can see what is absent; **Relocate...** points it at
the file again. Missing files never stop a preset from opening; only a file
that is damaged or not a preset at all is refused.

Double-clicking a `.fmpreset` in Explorer opens it, whether FlowerMachine is
running or not; only one copy runs at a time, so the file goes to the window
you already have.

Only the page you are looking at is loaded, so a set with many pages does not
fill the machine. A pad already playing carries on to the end, and if you go
back to its page while it plays, it is picked up as it is rather than loaded
again.

## Sound

Stereo output through WASAPI - shared, low-latency or exclusive - or
DirectSound. No ASIO. It plays WAV, AIFF, FLAC, OGG Vorbis, MP3 and WMA. AAC,
M4A and Opus are not supported; convert those first. A file longer than thirty
minutes is refused, and only the first two channels of a file are used.

Files are decoded to memory when a page opens, so a click reaches the output
immediately rather than waiting on the disk. A file whose sample rate differs
from the output device's is converted as it loads, flat to 20 kHz and quickly
enough that a long bed is ready moments after its page appears.

A pad set to **Loop** comes round without a gap. MP3 needs one thing for that:
an encoder pads every MP3 with a little silence at both ends, and the encoders
of the LAME family - most of them - write down how much, so it can be left out.
An MP3 from an encoder that does not will loop with a short gap: trim the
silence off in the pad's timeline, or use WAV or FLAC for that loop.

**Settings** picks the output device and has a test tone for checking the
routing before you start. It also holds **Colours** - dark or light, switched
without restarting and remembered - and a **Renderer** switch: if the window
will not draw properly on an older graphics driver, change it from Direct2D to
Software. If it will not draw at all, start the program once as
`FlowerMachine.exe --software-renderer`, which forces Software for that run;
set the switch there and it holds from the next start on.

## Building from source

You need JUCE 8.0.12 and Visual Studio 2022. The Visual Studio project is not
in the repository: the Projucer generates it from `FlowerMachine.jucer`, which
is why the first command below is a `--resave`.

The `.jucer` files expect JUCE at `C:\Program Files\JUCE`. If yours lives
somewhere else, open them in the Projucer and repoint the module paths before
saving.

```
"C:\Program Files\JUCE\Projucer.exe" --resave FlowerMachine.jucer
"C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe" Builds\VisualStudio2022\FlowerMachine.sln /p:Configuration=Release /p:Platform=x64 /m
```

`FlowerMachine.exe` lands in `Builds\VisualStudio2022\x64\Release\App\`. Both
configurations link the C runtime statically, so it is a single file that needs
no redistributable, and it uses nothing beyond JUCE itself.

The installer is a second, separate program that carries a copy of
`FlowerMachine.exe` inside it. Build the app first, then:

```
python Installer\pack-payload.py
"C:\Program Files\JUCE\Projucer.exe" --resave Installer\FlowerMachineSetup.jucer
"C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe" Installer\Builds\VisualStudio2022\FlowerMachineSetup.sln /p:Configuration=Release /p:Platform=x64 /m
```

`pack-payload.py` wraps the freshly built `FlowerMachine.exe` in a small header
and puts it where the resource compiler will find it. Run it again whenever the
app changes.

## Licence

[GNU Affero General Public License v3.0](LICENSE).

JUCE 8 is offered either under the AGPLv3 or under a paid commercial licence.
This project takes the first road, which means anything you build and
distribute from this source has to carry the same licence and come with its
source.
