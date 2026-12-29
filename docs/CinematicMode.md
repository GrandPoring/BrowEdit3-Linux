# Cinematic Mode

Makes a camera shot of the map and records it as a video. Open it with the camera button
in the toolbar (or F9).

## A shot in four steps

1. **Set the length** (the second box, in seconds). A new shot is 10 seconds, with a first
   keyframe where the editor's camera is.
2. **Add keyframes from the camera.** Move the editor's camera to where the shot should
   be at some time, drag the time line there, then **Add at camera**: it adds a position
   keyframe (where the camera is) and a rotation keyframe (looking at the point the
   editor's camera turns around). Do it again for the next moments of the shot.
3. **Preview.** The path shows on the map as a green dotted line, the camera at the
   current time as a green block with a line the way it looks. Tick the box next to the
   play button to see through the camera; **Go to camera** moves the editor's camera
   there, to adjust and **Add at camera** again.
4. **Record** (the round button): pick the file (next to the map by default), the codec
   (H.264 plays everywhere; H.265 is smaller) and the size. Needs ffmpeg, on the PATH or
   set in the configuration. It records in the background: a progress bar with Cancel
   shows in the window, and the editor keeps working.

## The two tracks

- **Camera Position**: where the camera is. Between keyframes it follows a curve; each
  keyframe's **Curve** says which way the path goes through it, and the longer it is, the
  wider the path swings. Positions are in cells and height, as in the rest of the editor
  (the tooltip shows world units).
- **Camera Rotation**: what the camera looks at. **Look at a point** keeps a point in the
  middle of the picture; **Look where it's going** follows the path (turned by the
  keyframe's rotation); **Fixed direction** keeps one way. From one keyframe to the next,
  the camera turns at the next one's **Turn speed**, in radians a second (1.6 is about a
  quarter turn a second).

Double-click a track to add a keyframe there (it starts where the path is at that time),
drag keyframes to move them in time, right-click to delete one. Before the first keyframe
and after the last, the camera stays where they put it.
