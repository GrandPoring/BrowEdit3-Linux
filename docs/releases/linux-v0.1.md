The first native Linux build of BrowEdit 3, the Ragnarok Online map editor. Same editor and
same file formats as the Windows version (3.1), built for Linux with no Wine.

## Running it

Built on Ubuntu 24.04 for x86-64 (glibc 2.38 or newer).

```sh
sudo apt install libglfw3 zenity
tar -xzf browedit3-linux-x86_64.tar.gz
cd browedit3 && ./browedit3
```

Run it from its own folder: it reads `data/` and `docs/` from there and writes
`config.json` and `imgui.ini` there. File dialogs use `zenity` (or `kdialog` on KDE).
On first start, pick your RO folder and its GRFs in the configuration window.

## Tested on a desktop

Ubuntu 24.04 with GNOME on X11, on Intel (Mesa) and NVIDIA (PRIME offload):

- opening maps from GRFs and from a loose `data` folder, and saving them;
- every edit mode, object picker, sound preview, help window;
- the CPU lightmapper, and the GPU lightmapper on NVIDIA. Mesa's Intel driver lacks
  `GL_ARB_bindless_texture`, so on Intel use the CPU one;
- cinematic export through ffmpeg (the `ffmpeg` on the PATH unless one is set);
- a crash prints a backtrace in the terminal.

## Known limits

- No effect previews: RagEffects is a closed-source Windows library. Effects show as
  markers and can still be placed and edited.
- Compiled `.lub` effect scripts can't be decompiled (GrfCL is a Windows tool), so
  maps that use them open without their effect lists.
- Encrypted GRF entries (some private servers' GRFs) can't be read; they're skipped
  with a message.
- Korean object and texture names show as garbled Latin-1 text, as on Windows.
- Panels stay inside the main window (no tearing them off).
- In the configuration window, the GRF list's Up and Down buttons do nothing.
- Not tested yet: Wayland, the model editor, byte-for-byte saves against the Windows
  build.

Found something? Open an issue with the terminal output.

The full list of what the port changed is in [docs/LinuxPort.md](https://github.com/GrandPoring/BrowEdit3-Linux/blob/dev/docs/LinuxPort.md).
