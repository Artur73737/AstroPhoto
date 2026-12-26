# Android remote controller

## Android 0.4.7: Canon Sequence editor

Canon retains Photo, Sequence, Focus and Stack. Sequence mode settings show the
plan immediately, including Add/Duplicate/Remove, row selection and every row's
exposure, frame type, count and delays. Camera exposure choices still come from
the connected Canon. Apply updates the host plan after acknowledgement; it does
not start acquisition. ZWO retains Capture, Focus and Stack.

## Android 0.4.6: viewfinder and mode navigation

The horizontal mode strip sits below the shutter. The left settings button
opens general/session preferences; the right button opens the selected mode's
parameters. Long editors are transient sheets, leaving the main preview free.
Landscape uses a side rail. Canon keeps Photo/Sequence/Focus/Stack, while ZWO
keeps Capture/Focus/Stack and its always-running sensor preview. No unsupported
Canon video mode is implied. Stop remains reachable while commands are pending.

Mode parameters, native SDK controls, gallery, focus, live stacking, complete
advanced configuration and host tools remain accessible. The native ZWO
format/bin selectors use camera capabilities; applying geometry configures the
sensor after the configuration acknowledgement. Settings drafts are retained
while the command is in flight and on failure.

This refactor passed 32 software tests (including actual Compose layout/input
tests), release lint and signing verification. The signed 0.4.6 APK was upgraded
in place on the connected Pixel 8 Pro; general/mode sheets, mode navigation and
portrait/landscape layout were inspected there. No camera commands or live
image pipeline were physically requalified for this UI refactor. Pairing must
be repeated after an APK upgrade because session credentials remain in RAM.

General settings includes **Check for updates**: installed/latest Android APK
versions, last successful check, availability and network/API errors. Manual
checks bypass the automatic daily throttle and skipped-release preference.
They work without pairing or a camera and never offer an older public APK as
an upgrade over a newer local installation.

Two real-device tests passed: Stack navigation/layout in both orientations,
and pairing with the installed Windows 0.10.6 host without a camera. The latter
read actual state/configuration/control schemas and pressed the update button
to perform a real GitHub API request. No camera SDK was simulated.

The Photo preview source selector is inside Photo settings. There is no
front/back camera switch: the phone controls the PC-connected camera only.

## Android 0.4.5 / Windows 0.10.6

ASI cameras use a dedicated `feature:zwocapture` screen with frame/time presets,
custom limits, Until stopped, SER/FITS/PNG/TIFF, Start and Stop saving. The
sensor preview remains active; Canon-only photo/sequence/live selectors are
hidden for ASI. Camera settings are locked during recording/finalization.
Configure-and-start is serialized, while Stop remains available during pending
acknowledgements. Long exposures show an interpolated host-timing estimate,
clamped during readout. Images remain stored only on the PC.

This update passed 11 JVM unit tests, Release lint, build and signing checks.
No phone/camera validation was performed for publication; the new UI still
needs device validation. See [release qualification](RELEASE_0_10_6.md).

AstroPhoto Remote is an English-language Kotlin / Jetpack Compose / Material 3
controller for the running Windows application. The Canon or ZWO remains attached to
the PC. Photos are written by the PC; the Android application only holds decoded
previews in memory. It requests no storage permission and does not save camera
images, pairing keys or connection addresses.

## Pairing

1. On the PC, open **Settings → Android / WebSocket** and start the WS server.
   It remains off until started. Use a trusted private network.
2. **LAN (default)**. Launch the Android app or tap **LAN / QR → Find PC on LAN**.
   The phone broadcasts an IPv4 probe to UDP 47655. The PC replies directly with
   the same random probe ID, its name and configured TCP port. Android uses the
   reply source address. If several PCs respond, select one in the connection sheet.
3. For the first LAN connection, compare the phone fingerprint with the one in
   the Windows prompt and choose **Allow and remember** within 60 seconds.
   Decline unexpected requests. Only approve on a network you trust. LAN discovery
   does not verify the PC's identity. Use QR when you need to identify the host.
   The PC remembers approved public keys in lan-phones.json. **Forget LAN phones**
   clears that list and restarts the server, disconnecting existing sessions.
4. **QR**. If broadcast is blocked, select **Show pairing QR** on the PC and
   **LAN / QR → Scan PC pairing QR** on Android. Select a reachable IPv4 interface.
   QR codes expire after 120 seconds or one use. **New QR** restarts the server.
   QR pairing alone does not grant future automatic LAN access.

A new connection does not replay camera commands. Disconnecting the phone does
not stop a running PC sequence. Live View starts when an idle Canon is connected.

If Windows Firewall prompts, allow the application on the trusted network used
for the session. The application does not disable the firewall or create broad
inbound exceptions. Do not publish or forward the port to the internet.

The optional Windows command line `--live-view --remote-server=47654` connects
the Canon, starts Live View and enables LAN discovery. The port is configurable; it is
not an assumption about a user's device or network. Remote settings store only
the port in `remote.json`, never the pairing key.

## Controls

**Turbo Live** is available in the phone's Canon camera settings and as **Turbo Live Stream**
beside Live View on Windows. It applies immediately and can be saved with PC
preferences. Normal mode retains its approximately 8-FPS phone pacing; Turbo
allows up to 60 preview requests per second, bounded by actual camera throughput
and network/encoding time. JPEG quality and maximum preview dimensions are
unchanged; no focus analysis, peaking or histogram is switched off. One preview
request remains in flight at a time, preventing a growing queue of stale frames.
The FPS counter counts unique received camera frames, not repeated images.

Both 5× and 10× buttons centre the camera zoom area. The 1100D's native 10× mode
still transfers a 5× JPEG through USB; the application uses its reported geometry
to extract the correct inner crop on PC and Android.

- Camera-reported ISO, shutter, aperture, exposure mode, white balance, color
  temperature, picture style and image quality, including writable/available flags.
- Single Light/Dark/Flat/Bias captures, Bulb duration and delays.
- Sequence rows with count, exposure, initial delay, interval and per-row camera
  settings; start, pause, resume and stop.
- PC-only / PC-and-camera saving, output directory and session naming.
- Live View, camera-module zoom ratios, AF-gated lens drive steps, point focus,
  stellar autofocus controls and parameters, separate Off / Normal / Stars peaking modes, histograms and overlays.
- PC gallery listing and previews, including embedded CR2 previews.
- **General / mode settings / Advanced / Tools** expose the full desktop configuration,
  presentation schema, logs, layout, command acknowledgements and diagnostics.
  Worker timing/retry settings explicitly require a PC application restart.

Camera commands use the same validated Control API and core mailbox as the
desktop. A command ID acknowledges submission, followed by completion/failure;
long exposures and sequences are followed through camera state. The phone
updates property labels from the real camera snapshot instead of optimistic
local values. Configuration updates are validated by the PC before application.

## Activity lifecycle and capture

### Focus controls (Windows 0.6.1 / Android 0.1.2)

The Focus tab has separate sections for point selection, lens motor, peaking and
stellar autofocus. **Off / Measure / Auto** are mutually exclusive: Off disables
image-tap focusing; Measure selects a local sharpness measurement without moving
the lens; Auto moves the camera's AF frame and runs native contrast autofocus.
Auto waits for a fresh 1× Live View frame before enabling taps. An attached lens
in AF mode is required. The rectangle turns green only after the camera confirms
focus. A failed/expired operation never reports OK. Stop point AF cancels it and
keeps Live View running. Targets near the edge are clamped to the camera's movable
AF frame area. Low-contrast subjects can fail to focus; this is not stellar HFD AF.

**Small / Medium / Large** select Canon motor-command sizes, and **− Near / + Far**
send one command each. These are not degrees. Peaking has its own **Off / Normal /
Stars** selector. **Star AF parameters** opens a dedicated sheet with boolean
switches and numeric fields validated against the PC schema; the required
Large → Medium → Small sequence is shown as read-only policy.

Controls lock while a command acknowledgement, capture, sequence or autofocus is
in progress. Stop remains available. The C++ worker independently rejects
conflicting commands, including multiple commands received before the next UI
refresh. Acknowledgement of AF start is not an optical success result.

Portrait uses a viewfinder above the controls. Landscape keeps a large viewfinder
on the left and a scrollable control rail on the right, with mode tabs always
accessible. Both layouts use English application labels, independent of the PC
language (user-entered names and paths are preserved).

Applying camera/configuration changes retains the last preview frame while the
next one becomes available. Transient EVF/texture gaps do not clear the display
or insert a shifting error banner. The core disables EVF before the shutter,
waits for exposure and download completion, then restores previously active
Live View. It does not resume EVF after a capture error or USB disconnection.

The Android service uses the platform's
[connected-device foreground service type](https://developer.android.com/develop/background-work/services/fgs/service-types#connected-device).
It holds a partial wake lock while the connection is active, releases it on
shutdown, and does not restart itself after task removal or a process kill.
The normal CHANGE_NETWORK_STATE permission satisfies the platform service
prerequisite; the application does not change network configuration. OS force
stop, loss of network routing, or a PC restart still ends the session.

## Transport and security

The C++ server uses IXWebSocket on a separate lifecycle thread and bounded
per-connection network workers. It never calls EDSDK. Hardware remains owned by
the existing core worker; UI requests cross the existing bounded ControlQueue.
Stopping/restarting the server does not block the ImGui render loop waiting for
network workers. Shutdown closes pending control requests before joining workers.

Pairing uses a randomly generated 256-bit secret and a fresh 256-bit challenge.
The client sends HMAC-SHA256 of `auth\n<nonce>\n<device-name>`. The QR secret stays off the network. For LAN the PC generates a
separate random secret per socket and sends it encrypted for the approved phone
using RSA-OAEP with SHA-256 and MGF1-SHA256. Android protects its persistent
RSA identity at rest with an AES-GCM key held in Android Keystore. Subsequent text and binary responses share monotonically
increasing sequence numbers. Direction-specific HMAC signatures prevent replay,
payload tampering and response reflection across sessions. Authentication must
complete within eight seconds of the challenge. A pending LAN approval has a separate 60-second timeout.

This version keeps the authenticated `ws://` transport and encrypts every
payload with AES-256-GCM. Payload encryption and signing protect photos and
camera settings from passive network observers as well as tampering and replay.
Because the transport is still plain WebSocket, unusual middleboxes may block
it; use a trusted private network.

Bounds: four socket slots, 120 inbound messages/second per connection, 1 MiB
maximum assembled inbound messages (enforced before allocation in the pinned
IX transport), 500 server log entries, 4 MiB maximum JPEG preview and bounded
slow-client output buffering. Browser origins are rejected. Authentication
errors never log the secret or request body.

## Images and state synchronization

With Turbo off, the phone requests approximately 8 preview frames/second and
the server caps image responses at 10 per second. Turbo allows up to 60 preview
requests per second. Both modes keep only one image request in flight; actual
delivery depends on camera throughput, processing and round-trip time.
Backgrounding Android pauses image streaming and reduces state polling. A connected-device foreground service retains the authenticated socket with a persistent notification. The PC sequence continues. Opening the app again reuses the same in-memory session; removing its task, choosing Disconnect or force-stopping the app ends the connection. Credentials are never persisted or automatically replayed after a process kill.
Displayed FPS counts new camera revisions, not duplicate responses.

Image replies are **binary JPEG**, limited to 1024 pixels on the longest side,
quality 0.78. The native camera-module preview crop is applied before resize, so
the 1100D 10× view does not duplicate its 5× view. JPEG encoding and gallery
decoding run on network workers, outside the UI/core threads. Processed previews
include the PC's peaking texture. Original photos remain untouched on disk.

Binary wire layout: four-byte big-endian JSON header length, UTF-8 header, JPEG
bytes. The header includes `seq`, `payload` (metadata JSON string with request ID,
MIME type and frame revision), and `mac`. Its signature covers
`server-image\n<nonce>\n<seq>\n<payload>\n<JPEG bytes>`.

Protocol version 2 encrypts every payload. The per-connection key is
`HMAC-SHA256(pairing key, "encrypt" LF nonce)` (32 raw bytes). Each `payload` is
base64 of AES-256-GCM ciphertext followed by the 16-byte tag; the 12-byte IV, also
used as additional data, is a 4-byte big-endian channel label (1 client, 2 server,
3 image header, 4 image pixels) followed by the 8-byte big-endian `seq`. In binary
frames the trailing bytes are the GCM-sealed JPEG. The HMAC `mac` is computed over
the ciphertext (encrypt-then-MAC). Version 1 peers are rejected.

Text requests are signed, encrypted envelopes with an inner `{id, tool, arguments}` object.
The server exposes the existing control-tool catalog and adds `tools`,
`preview_live`, `preview_capture`, `gallery_list` and `gallery_image`. Gallery IDs
refer only to files previously listed beneath the configured PC output folder;
arbitrary client file paths are rejected. Listings are bounded to 200 recent
supported files and 10,000 visited entries and indicate truncation.

## Build and validation

See [the Android project README](../android/README.md) for build/test commands.
The Windows source is `src/remote/`; bootstrap pins IXWebSocket 11.4.6 and Nayuki
QR Code generator 1.8.0. Their licenses ship in the MSI.

The physical validation uses a Pixel 8 Pro and Canon EOS 1100D, actual LAN
WebSocket traffic, camera property readback, real single/sequence CR2 captures,
binary live/capture previews and PC gallery reads. The test restores the original
camera/configuration and leaves Live View running. It deliberately excludes
stellar autofocus and never claims telescope/sky focus accuracy from this test.

## RAW live stacking (desktop 0.7.0 / Android 0.2.0)

Select **Stack** in the phone mode selector. The preview shows the accumulated
RAW image from the PC, with counts and a histogram. Start/Stop, presets, indefinite
capture, alignment/SNR/RMS/minimum-star options, rejection, memory limits and
Low/Mid/High display levels are available. Camera settings stay locked until the
current exposure and final save finish. The server also rejects conflicting
commands, independently of client controls. Files are saved only on the PC under
`date/session/live-stacked/run/`; see [Live stacking](LIVE_STACKING.md).


## Windows 0.10.2 / Android 0.4.4: vendor-native controls

When the server reports native SDK capabilities, General settings includes
Native camera controls with the reported names, descriptions, signed ranges,
read-only telemetry and supported Auto switches. Controls are grouped by SDK
category, with sliders, exact numeric fields and supported enumerated dropdowns.
Exposure can be entered in us/ms/s without losing microsecond precision. Linear
and logarithmic scales cover the reported range. A slider submits on release;
typed values use Apply. Commands share the camera owner and fresh readback confirms
the value. Draft inputs survive unrelated telemetry changes. Camera action locks
also cover these controls. ASI662MC acquisition was tested on attached hardware;
this does not validate other models or physical True North alignment. PC FITS previews are included in the remote gallery;
Android still saves no scientific files locally.


### Live View transport

Control uses encrypted JSON text messages. Image replies use an authenticated binary
WebSocket message with a small metadata header and JPEG ciphertext. The accepted
IXWebSocket socket already enables TCP_NODELAY. Preview encoding runs off the
command callback, each device has one outstanding preview, and preview reads
yield to control commands in the desktop queue. A Live View request may supply
`after_revision`; when unchanged, the PC acknowledges it without repeating the
JPEG. The Wi-Fi-shaped indicator shows measured round-trip latency to the PC
application and maps that latency to bars.
