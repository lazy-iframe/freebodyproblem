---
title: Video streaming
description: Live video from the vehicle.
---

1. Navigate to the **VIDEO** area
2. Enter stream URL:
   - RTSP: `rtsp://192.168.1.100:8554/stream`
   - UDP: `udp://0.0.0.0:5600`

   A UDP feed's format is worked out from its packets, and the steps are logged in the terminal. To set it by hand, open **DECODER SETTINGS** and choose under **UDP PAYLOAD**:
   - **AUTO**: the default. Finds the payload and the codec
   - **RTP**: H.264 or H.265 straight in RTP. It does not say which, so set **CODEC** too
   - **MPEG-TS**: a transport stream straight in UDP
   - **MP2TS IN RTP**: a transport stream inside RTP

   RTSP cameras and MPEG-TS streams say which codec they carry. An RTSP stream can carry MP2TS in RTP too, with nothing to set
3. Click **CONNECT**
4. Video will render in center view
5. With the feed alone in the centre view the button relabels itself
   **VIDEO FULL** — press it and the feed goes fullscreen: both sidebars give
   way and the picture takes the whole window below the topbar, so link state,
   arming and the annunciators are never hidden. The plugin rail stays,
   floating over the feed's right edge, since there are no sidebars left to
   take its width from. The button then reads **EXIT FULL**; that, **ESC**, or
   either other mode button brings the panels back.

**The feed looks after itself.** If it is lost it reconnects, after 1 second at first and up
to 10 between later tries, until you press **STOP VIDEO**. A feed still connected when the app
closes is connected again the next time it starts.

<div class="shot-pair">

![VIDEO: the feed alone in the centre view](../../../../../screens/cap4.png)

![VIDEO FULL: the feed takes the whole window below the topbar](../../../../../screens/cap1.png)

</div>

## Decoder settings

**DECODER SETTINGS**, under the URL, opens beside the form. Changes apply when the feed next
connects, and **DEFAULTS** puts them all back.

- **DECODER**: **Software (CPU)** is the default. **Auto (best available)** uses a GPU where
  there is one, or pick one from the list. If a chosen GPU can't take the stream, the others are tried.
  **SETTINGS → GPU** lists the decoders found on this computer
- **DECODER THREADS**, for the software decoder: the default, one thread, has the least delay. **SLICE**
  uses several with no added delay, but only helps if the encoder cuts its frames into slices.
  **FRAME** suits 4K or a slow CPU, and adds a frame of delay per thread
- **Show damaged frames**: on, a lost packet shows as a smeared picture. Off, the last good
  frame is held until the next keyframe. Either way, damaged frames are held back while a
  feed is first joined
- **Pace frames to timestamps**: steadier motion on a jittery link, for some delay. With it on,
  **Drop late frames** skips any that are already too late to show
