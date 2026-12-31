# AstroPhoto Remote for Android

A camera-style remote for the Windows AstroPhoto host. Kotlin, Jetpack Compose
and Material 3; English interface; black viewfinder, cyan accents, shutter,
gallery thumbnail, camera zoom pills and transient settings sheets.

## Camera workspace (Android 0.4.21)

Swipe past Stack to open Telescope. Hold a letter or diagonal arrow to move the mount and release to stop. The settings, connection and gallery sheets close by dragging their header, tapping the close button or using Back.

The Canon Sequence plan editor opens in mode settings. Add, duplicate, select and remove rows; frame type, count,
output, Bulb/exposure, delays and camera choices are ordered together. The plan
appears before camera controls. Apply changes only the host plan and waits for
acknowledgement; Start remains the separate shutter action.

The viewfinder stays visible instead of sharing the screen with permanent forms.
Swipe or tap the mode strip below the shutter. **Bottom-left Settings** opens
general PC/session preferences and phone preview options. **Bottom-right Tune**
opens parameters for the selected mode. In landscape, these controls move to a
side rail; images retain their full field of view rather than being cropped.

Canon offers Photo, Sequence, Focus and Stack. ZWO offers Capture, Focus and
Stack: its sensor preview continues without writing files until Capture starts.
The shutter always becomes Stop for the active task. Mode changes are locked
during acquisition, and recording finalization cannot start another task.

Mode settings retain capture plans, native camera controls, focus tools and
stack processing. Camera format/ROI choices use the connected sensor's
capabilities. **Advanced** retains the complete configuration and desktop
presentation schema; **Tools** retains the validated host command catalog.
Configuration is acknowledged by the PC before readback replaces the draft.
Applying ZWO geometry also runs the host's capture reconfiguration command.

General settings includes **App updates → Check for updates**. It queries the
GitHub release API, shows installed/latest APK versions and reports network
errors. Manual checks work without a PC or camera and bypass the daily automatic
check interval. Windows release tags are not used as APK versions; an older
published APK is displayed without offering a downgrade.

Pairing connects to the Windows application independently of camera detection.
Settings, schemas and tools remain available without a camera; exposure actions
remain disabled until a usable camera is present.

## Modules

| Module | Responsibility |
| --- | --- |
| `app` | Activity, lifecycle and retained controller model |
| `core:protocol` | QR payload, JSON helpers, HMAC sessions and binary framing; JVM tests |
| `core:model` | Shared immutable application state |
| `core:network` | OkHttp WebSocket, correlated requests, state synchronization, bounded in-memory preview pipeline and GitHub release checks |
| `core:designsystem` | Material 3 theme and shared presentation components |
| `feature:connection` | Device name, local QR scanner and pairing UI |
| `feature:liveview` | Image viewport, zoom, histogram and point-focus overlays |
| `feature:controller` | Camera screen, shutter, sequence and lens/AF controls |
| `feature:settings` | Camera-reported choices and schema-driven full settings/control sheets |
| `feature:gallery` | Remote PC file listing and transient previews |
| `feature:zwocapture` | Native frame recording limits, formats and exposure progress |
| `feature:livestack` | Stacked preview and stack configuration/workflow |

Composable functions do not implement authentication or socket framing. Hardware
commands are never retried automatically. All supported property choices come
from the connected PC/camera, rather than a hardcoded 1100D table on Android.

## Build

Use JDK 17 and an Android SDK with platform/build tools 35. Set `ANDROID_HOME` or
create an untracked `local.properties` containing your own `sdk.dir`. The Gradle
wrapper pins Gradle 8.14.3. AGP 8.7.3, Kotlin 2.0.21 and Compose BOM 2024.12.01 are
pinned rather than floating. Minimum Android is 8.0 (API 26), target API 35.

```powershell
./gradlew.bat :app:assembleDebug :core:protocol:test :core:network:testDebugUnitTest :app:lintDebug
adb install -r app/build/outputs/apk/debug/app-debug.apk
```

The debug APK is developer-signed and installable by ADB. A distribution release
requires the publisher's release keystore; no private key is committed here.
The source has been physically tested on Pixel 8 Pro running Android 17.

The update checker reads `astrophotoUpdateRepository` from `gradle.properties`
and publishes it as `BuildConfig.UPDATE_REPOSITORY`; it is the only place that
names the GitHub repository. Release versions, notes and links are parsed from
the GitHub API response, and the newest asset whose filename contains a semantic
version and ends in `.apk` is compared numerically with the installed version.

## Pair and operate

Start **Settings → Android / WebSocket → Start WS server** on the PC, then
**Connection → Scan PC pairing QR** on Android. Select the PC's reachable local
network interface. A QR is single-use and expires in two minutes. The name is
read from Android and editable; no particular phone or computer name is assumed.

Use Photo for one exposure, Sequence for a configured plan, and Focus for the
three lens drive sizes, point measurements, normal/star peaking and stellar autofocus. Portrait and landscape have dedicated layouts.
The lens buttons are disabled unless the connected lens reports AF readiness.
The selected mode's settings contain its capture plan or focus/stack tools.
General settings contain saving destinations and session preferences. Advanced
retains AF/presentation/worker options, and Tools exposes the host catalog.

A foreground service preserves the pairing while the app is in the background. Its notification offers Disconnect; dismissing the application task or killing the app ends the session. Returning to an existing task needs no new QR.

Photo files and configuration persistence belong to the PC. Android holds JPEG
previews and pairing credentials in RAM. QR camera frames are not saved.
See [protocol, security and deployment details](../docs/ANDROID_REMOTE.md).

## Tests

JVM tests cover HMAC reference vectors, QR validation, tampering, replay,
direction separation and binary frame signatures. Windows tests exercise actual
WebSocket sockets, server lifecycle, JPEG encoding/cropping and gallery bounds.

The Android instrumentation hardware test is **opt-in**: it changes camera
properties, takes three real photographs into a dedicated PC test session, then
restores settings and leaves Live View enabled. It does not run stellar AF.

```powershell
./gradlew.bat :app:assembleDebugAndroidTest
adb install -r app/build/outputs/apk/androidTest/debug/app-debug-androidTest.apk
# Put a freshly captured PC pairing-dialog PNG into the debug app's cache as
# pairing.png, using adb run-as. It is decoded with ZXing and deleted by the test.
adb shell am instrument -w -e hardware true `
  -e class com.astrophoto.remote.RemoteHardwareTest `
  com.astrophoto.remote.test/androidx.test.runner.AndroidJUnitRunner
```

The test uses the same QR parser, repository and Compose screen as the installed
app. A successful command acknowledgement is followed by camera readback and/or
download completion. No Canon SDK behavior is simulated.

## Signed distribution APK

From the repository root, set `JAVA_HOME` (JDK 17) and optionally `ANDROID_HOME`,
then run `./scripts/package-android.ps1`. This builds the non-debug release,
runs release lint, verifies its APK signature and produces
`out/Android/AstroPhotoRemote-<version>.apk` with a SHA-256 sidecar.

The first run creates a project signing identity in the ignored
`android/.signing/` directory. **Back up that directory securely**: future updates
must use the same key. Neither the key nor its credentials belong in Git or a
GitHub release. CI can instead supply `ASTRO_ANDROID_KEYSTORE`,
`ASTRO_ANDROID_STORE_PASSWORD` and `ASTRO_ANDROID_KEY_PASSWORD` as secrets when
invoking Gradle directly. The key alias is `astrophoto`.

The release key differs from the development debug key. A phone with the old
debug APK must remove it once before installing the signed release. Camera
photos stay on the Windows PC and are not affected.

### Live stacking

`feature:livestack` owns the Stack preview and typed controls. It uses the shared
remote repository, authenticated WebSocket commands and bounded binary previews;
RAW processing and all files remain on Windows. See [stack workflow and protocol](../docs/LIVE_STACKING.md).


Android 0.3.0 exposes safe Pause/Resume, PC calibration/source-folder paths,
background/gradient correction, RGB drizzle, online Winsor limits, checkpoint
intervals, TIFF/XISF export, master-frame types, homogeneous planner selection and
optional ASTAP paths/FOV/timeout. Paths always refer to the Windows PC; RAWs are
never processed or saved on the phone. MTF/Asinh changes affect the accumulated
preview only. Stack processing remains experimental for real-sky/calibration use;
see the shared validation document for the five-frame physical test scope.


## 0.4.3: native vendor controls

With Windows 0.10.1, General settings shows an additional Native camera controls
section when the server reports SDK-native capabilities. Values use the reported
signed integer ranges and SDK units, with explicit Apply and supported Auto
switches. Read-only sensor telemetry is labelled as such. The same server-side
capture/focus/stack interlocks apply. Real ZWO hardware validation is pending.
PC FITS captures can be viewed through remote gallery previews; no scientific
files are saved on the phone.
