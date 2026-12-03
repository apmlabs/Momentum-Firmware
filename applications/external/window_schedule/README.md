# Window 1 Schedule 1.0

A standalone app for Kiisu Momentum firmware **kiisu-mntm-163** (f7, API 87.1). It
uses the Kiisu's local clock. Every day at **08:00**, it sends Up, waits the
calibrated travel time, then sends Stop. At **23:00**, it sends Down so the motor
runs to its own closed limit.

## Install on your Kiisu

1. Save the Window 1 controls by opening **Apps → Sub-GHz → Dooya Remote** and
   exiting with Back. The scheduler reads `/ext/apps_data/dooya_remote/remotes.txt`
   and expects a remote named **Window 1** with **Up**, **Stop**, and **Down**.
2. With the Kiisu connected over USB, open **qFlipper → File manager → SD Card →
   apps → Sub-GHz** and upload `window_schedule.fap`. You can also copy it to
   `apps/Sub-GHz/` using a microSD reader or **Apps → USB → SD Card Mounter**.
   Eject the mounted volume on your computer before exiting SD Card Mounter.
3. Check **Settings → Clock & Alarm** for the current local date and time.

## Calibrate and arm

1. Open **Apps → Sub-GHz → Window 1 Schedule**. While watching the window, use
   **Down** to verify it closes to its lower limit. Wait for it to close fully.
2. Press **Up**, then **OK** to start calibration. Press **OK** again when the
   window reaches halfway. The app sends Stop and saves the measured time.
3. Press **Down** and let the window close fully. Press **Right**, then **OK**
   to test the saved halfway opening. Recalibrate if needed.
4. Close the window fully again. Press **OK** twice to arm. Leave the app open,
   keep the Kiisu powered and within radio range, and avoid moving the window
   separately while armed. The morning timing assumes a fully closed start.
5. Press **OK** to pause the schedule. During an opening, press **Back** to
   send Stop and pause. Exiting or rebooting disarms the schedule. Reopen the app
   and arm again to resume. It skips missed events and skips the current
   scheduled minute when you arm during it.

The Kiisu verifies that its radio completed a transmission. Window movement
and position require an in-person check. This build passed firmware app checks
and is available for a first supervised test.
