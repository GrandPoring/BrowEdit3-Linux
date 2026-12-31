Camera shots and pictures for checking a map: a cinematic mode you can work with, in the
GUI and over remote commands, pictures as a player would see them, and map.resize. Plus
fixes to cinematic mode, the GUI's crop and the model editor's import.

## New

- **Cinematic mode you can work with:** a new shot starts where the editor's camera is;
  **Add at camera** and **Go to camera**; keyframes in cells and height; the camera's
  path and position always shown; videos saved next to the map, in H.264 (plays
  everywhere) or H.265. Manual page: docs/CinematicMode.md.
- **Recording no longer freezes the editor:** it runs in the background with a progress
  bar and Cancel.
- **12 more remote commands** (65 in all). 7 for camera shots: `cinematic.get` and `cinematic.set` (the
  path in cells, smooth when no curve is given; one undo step), `cinematic.frame` (a
  picture at a time, without recording), `cinematic.check` (where the camera goes through
  a model or under the ground), `cinematic.record`, `cinematic.status` and
  `cinematic.cancel`.
- **Pictures for checking a map**, 4 commands: `view.look_from` (a camera at
  a place, looking toward another, also upward: pictures from the ground),
  `view.screenshots` (up to 36 views in one contact sheet), `view.select` (shows the
  person at the editor which objects are meant) and `view.stats` (models, triangles,
  lights and effects in view, to find a map's heavy spots). `view.screenshot` leaves out
  the selection's outline (`selection: true` to draw it) and can draw the map's fog
  (`fog: true`).
- **`map.resize`**: grows or cuts the map at each edge; objects move with the ground,
  those left off it are deleted and listed; new ground is flat, walkable, and painted if a
  texture is given. One undo step. The GUI's crop (Height Edit, "Crop or grow map") uses
  the same code, so it can be undone now.

## Fixed

- Cinematic mode showed no camera and no path on a map without a length, even after one
  was set: the time became NaN (upstream bug).
- The camera turned by how the previous frame looked, so turns depended on the frame
  rate, and "look in movement direction" didn't work as the keyframe before (upstream
  TODO). The camera is now a function of time. Turn speed is now radians a second:
  upstream turned twice as fast as the number said, so saved shots turn half as fast.
- After the last keyframe the camera went back toward the first (upstream bug).
- A video file name with a space broke the recording (upstream bug); ffmpeg's errors now
  show in the window.
- `editor.ping` gave the editor's version as 0.3 in 0.4.
- New keyframes from a double-click started at the map's corner; the first keyframe of a
  new shot too (upstream bugs).
- The GUI's crop had no undo, kept objects that ended up off the map, leaked the tiles it
  cut, drew no walkability on ground it added, and swapped the water split's width and
  height limits (upstream bugs).
- The model editor's Import file read `.glb` files with interleaved vertex data (as
  Blender writes them) wrongly, and crashed on a part without a material, texture
  coordinates or an index list (upstream bugs).
- Without its `data` folder, the editor exited with code 0 after its warning; now 1.
- `map.open` of a map that was already open made it active only until the next frame,
  when the focused map window took over again: a script could copy objects into the
  reference map. Its window now takes the focus.
