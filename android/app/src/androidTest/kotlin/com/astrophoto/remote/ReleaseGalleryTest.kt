package com.astrophoto.remote

import android.graphics.Bitmap
import android.os.ParcelFileDescriptor
import androidx.lifecycle.ViewModelProvider
import com.astrophoto.protocol.PairingCode
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import androidx.compose.ui.test.*
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.test.platform.app.InstrumentationRegistry
import org.junit.Assume.assumeTrue
import org.junit.Rule
import org.junit.Test
import java.io.File

/** Opt-in captures of the actual release UI. Never start a camera or a mount. */
class ReleaseGalleryTest {
    @get:Rule val compose = createAndroidComposeRule<MainActivity>()

    @androidx.test.filters.SdkSuppress(minSdkVersion = 30)
    @Test fun captureGallery() {
        assumeTrue(InstrumentationRegistry.getArguments().getString("releaseGallery") == "true")
        val inst = InstrumentationRegistry.getInstrumentation()
        val out = inst.targetContext.getExternalFilesDir(null)
        fun capture(name: String) {
            compose.waitForIdle()
            Thread.sleep(800)
            check(compose.activity.hasWindowFocus() || compose.onAllNodes(isDialog()).fetchSemanticsNodes().isNotEmpty())
            // Capture only the app area, excluding notification icons and system navigation.
            val insets = compose.runOnIdle {
                compose.activity.windowManager.currentWindowMetrics.windowInsets
                    .getInsetsIgnoringVisibility(android.view.WindowInsets.Type.systemBars() or android.view.WindowInsets.Type.displayCutout())
            }
            val screen = inst.uiAutomation.takeScreenshot()
            // Omit the connected host name from public captures.
            val header = (52 * inst.targetContext.resources.displayMetrics.density).toInt()
            val top = insets.top + header
            val bitmap = Bitmap.createBitmap(screen, insets.left, top,
                screen.width - insets.left - insets.right, screen.height - top - insets.bottom)
            if (bitmap !== screen) screen.recycle()
            File(out, "release-$name.png").outputStream().use { bitmap.compress(Bitmap.CompressFormat.PNG, 100, it) }
            bitmap.recycle()
        }
        fun mode(name: String) {
            compose.onNode(hasScrollToIndexAction() and hasAnyAncestor(hasTestTag("mode-carousel"))).performScrollToNode(hasText(name))
            compose.onNodeWithText(name).performClick()
            compose.waitForIdle()
        }
        compose.waitUntil(10000) { compose.onAllNodesWithTag("general-settings").fetchSemanticsNodes().isNotEmpty() }
        val descriptor = inst.uiAutomation.executeShellCommand("cat /data/local/tmp/astrophoto-release-pair.txt")
        val code = PairingCode.parse(ParcelFileDescriptor.AutoCloseInputStream(descriptor).bufferedReader().use { it.readText().trim() })
        val repository = compose.runOnIdle { ViewModelProvider(compose.activity)[ControllerModel::class.java].repository }
        repository.connect(code.address, code.key, "Pixel gallery")
        runBlocking { withTimeout(20000) { repository.state.first { it.authenticated && it.tools.isNotEmpty() } } }
        capture("workspace")
        compose.onNodeWithTag("general-settings").performClick()
        compose.onNodeWithText("General settings").assertIsDisplayed()
        capture("general")
        compose.onNodeWithText("Check for updates").performScrollTo().performClick()
        compose.waitUntil(20000) { compose.onAllNodesWithText("Latest published APK",substring=true).fetchSemanticsNodes().isNotEmpty() }
        compose.onNodeWithText("App updates").performScrollTo()
        capture("updates")
        compose.onNodeWithTag("sheet-header").performTouchInput { swipe(center, center + androidx.compose.ui.geometry.Offset(0f,height*3f)) }
        compose.waitUntil(4000) { compose.onAllNodesWithTag("sheet-header").fetchSemanticsNodes().isEmpty() }
        mode("Focus")
        compose.onNodeWithTag("mode-settings").performClick()
        capture("focus")
        androidx.test.espresso.Espresso.pressBack()
        compose.waitUntil(4000) { compose.onAllNodesWithTag("sheet-header").fetchSemanticsNodes().isEmpty() }
        mode("Telescope")
        compose.onNodeWithContentDescription("Move NE").assertExists()
        capture("telescope")
        compose.onNodeWithText("Catalog · Select target").performScrollTo().performClick()
        compose.onNodeWithText("Search M42, NGC, IC, HIP or name").performTextInput("M42")
        compose.waitUntil(12000) { compose.onAllNodesWithText("NGC1976",substring=true).fetchSemanticsNodes().isNotEmpty() }
        androidx.test.espresso.Espresso.closeSoftKeyboard()
        compose.onNodeWithText("NGC1976", substring = true).performClick()
        capture("catalog")
        repository.disconnect()
    }
}
