# Hell RX overlay for F4HWN v7.0.0

Receive-only Hellschreiber raster display for the Quansheng UV-K1. The app
keeps the radio's current VFO frequency and shows the incoming Hell pixel
stream as a 14-row scrolling image; Hell does not carry character codes, so
the display is a raster rather than OCR text.

## Keys

- `7` lowers the mark threshold (more sensitive / darker raster).
- `9` raises the mark threshold.
- `1` toggles speaker audio; its icon appears at the top right while audio is on.
- `<` / `>` tune down/up by the current VFO step. The new frequency is applied
  live and saved to the VFO when the app exits.
- `4` moves the raster left (toward newer columns); `0` moves it right
  (toward older columns).
- `EXIT` closes the app.

The threshold is stored in the radio's app settings. The history holds the
most recent 512 raster columns (about 57 fixed-width 9-column character cells).
The app samples demodulated receiver audio at 9.6 kHz and uses the Feld-Hell
122.5-pixel/s timing.

## Compatibility and installation

Built for the F4HWN v7.0.0 Fusion overlay API (minimum API level 3, with the
BEAM2 capability). Install `HellRX.app` with UV Studio's Apps view, then start
the app from the radio's Apps menu. Hell RX receives only; its tuning controls
adjust and save the receive frequency but do not transmit.

When a raster refreshes, the app updates both the radio LCD and UV Studio's
Live Viewer. The viewer frame is sent through the API-level-3 `viewer_update`
service after the LCD pages are refreshed.

For useful results, tune to a Hell signal and use a receive mode that outputs
the Hell audio. On FM, keeping squelch open can help with weak signals.

## Rebuild

Copy this folder into `App/apps/hellrx` in the matching F4HWN firmware source
tree, then run `./build.sh` with `arm-none-eabi-gcc` and `arm-none-eabi-objcopy`
on `PATH`. The `pack_app.py` script is supplied by the firmware tree.
