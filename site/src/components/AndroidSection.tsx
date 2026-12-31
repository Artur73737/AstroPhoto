import { publicAsset, repository } from "@/lib/paths";
import captures from "@/content/screenshots.json";

const screens = [
  { image: "android-0421-telescope.png", title: "Telescope controller", text: "Hold a cardinal letter or diagonal arrow to move the mount. Release to stop. Tracking status stays above the pad." },
  { image: "android-0421-catalog.png", title: "Find a target", text: "Search for M42 to find NGC 1976. Check its J2000 coordinates before selecting the target. GoTo is a separate action." },
  { image: "android-0421-workspace.png", title: "Camera workspace", text: "The PC is connected and ready for a camera. Swipe the bottom strip to move between modes." },
  { image: "android-0421-focus.png", title: "Focus settings", text: "Scroll through lens controls and focus peaking without closing the sheet. Drag the title or handle down to dismiss it." },
  { image: "android-0421-general.png", title: "Preview preferences", text: "Choose the Live View resolution and toggle the histogram or composition grid from General settings." },
  { image: "android-0421-updates.png", title: "Check for updates", text: "Compare the installed APK with the latest release on GitHub. This check took place before 0.4.21 was published." },
] as const;

export function AndroidSection() {
  return <section id="android" className="section-shell">
    <div className="section-eyebrow"><span>Companion / Android</span><span>Kotlin · Jetpack Compose · Material 3</span></div>
    <div className="section-heading"><h2>Step inside.<br /><span className="font-serif font-normal italic">Stay in control.</span></h2><p>Start the server on your Windows PC and open AstroPhoto Remote on the same Wi-Fi network. The app finds your PC automatically. Approve your phone once, then reconnect without scanning a code. QR pairing is still available. Swipe past Stack to open Telescope, select a saved setup and control your OnStep mount. Your photos stay on the PC.</p></div>
    <div className="android-gallery" role="region" aria-label="Android application screenshots" tabIndex={0}>
      {screens.map(screen => {
        const dimensions = captures.images[screen.image];
        return <figure className="android-screen" key={screen.image}>
          <a href={publicAsset(`/screenshots/${screen.image}`)} target="_blank" rel="noreferrer" aria-label={`Open full-resolution screenshot: ${screen.title}`}><img src={publicAsset(`/screenshots/${screen.image}`)} alt={`AstroPhoto Remote on Pixel 8 Pro: ${screen.title}`} width={dimensions.width} height={dimensions.height} loading="lazy" decoding="async" /></a>
          <figcaption><h3>{screen.title}</h3><p>{screen.text}</p></figcaption>
        </figure>;
      })}
    </div>
    <div className="android-caption"><p>Captured on a Pixel 8 Pro running Android 0.4.21 with the Windows 0.10.16 host. The camera and mount were disconnected. System bars and the PC name are excluded.</p><a className="text-link" href="#downloads">Get the Android APK ↓</a><a className="text-link" href={`${repository}/blob/main/docs/ANDROID_REMOTE.md`}>Pairing and setup ↗</a></div>
  </section>;
}
