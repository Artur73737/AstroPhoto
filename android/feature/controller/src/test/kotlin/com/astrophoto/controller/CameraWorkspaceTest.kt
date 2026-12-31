package com.astrophoto.controller

import androidx.compose.foundation.layout.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.test.*
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.unit.dp
import com.astrophoto.controller.chrome.*
import com.astrophoto.controller.model.CameraMode
import org.junit.Assert.*
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** Actual Compose layout and input tests; no camera or network replacement. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w412dp-h892dp")
class CameraWorkspaceTest {
    @get:Rule val compose = createComposeRule()

    private fun workspace() {
        compose.setContent {
            var mode by remember { mutableStateOf(CameraMode.Photo) }
            var opened by remember { mutableStateOf("") }
            MaterialTheme {
                CameraWorkspace(
                    header = { Box(Modifier.fillMaxWidth().height(52.dp)) { Text(opened) } },
                    preview = { Box(it) },
                    status = { Spacer(Modifier.height(48.dp)) },
                    shutter = { Spacer(Modifier.height(88.dp)) },
                    footer = {
                        CameraFooter(mode, { opened = "General opened" }, { opened = "${mode.title} opened" }) {
                            ModeCarousel(CameraMode.available(false), mode, true) { mode = it }
                        }
                    },
                )
            }
        }
    }

    @Test fun portraitKeepsPreviewLargeAndSettingsAtOppositeBottomCorners() {
        workspace()
        val preview = compose.onNodeWithTag("camera-preview").fetchSemanticsNode().boundsInRoot
        val left = compose.onNodeWithTag("general-settings").fetchSemanticsNode().boundsInRoot
        val right = compose.onNodeWithTag("mode-settings").fetchSemanticsNode().boundsInRoot
        assertTrue(preview.height > preview.width)
        assertTrue(left.top >= preview.bottom)
        assertEquals(left.top, right.top, 1f)
        assertTrue(left.right < right.left)
        compose.onNodeWithTag("general-settings").performClick()
        compose.onNodeWithText("General opened").assertExists()
        compose.onNodeWithTag("mode-settings").performClick()
        compose.onNodeWithText("Photo opened").assertExists()
    }

    @org.robolectric.annotation.GraphicsMode(org.robolectric.annotation.GraphicsMode.Mode.NATIVE)
    @Test fun sheetOnlyDragsFromHeader() {
        var visible by mutableStateOf(true)
        compose.setContent {
            if (visible) com.astrophoto.controller.sheets.ModeSettingsSheet("Parameters", { visible = false }) {
                repeat(60) { Text("Setting $it", Modifier.fillMaxWidth().height(48.dp)) }
            }
        }
        val header = compose.onNodeWithTag("sheet-header")
        header.assertIsDisplayed()
        val body = compose.onNode(hasScrollAction())
        fun scrollY() = body.fetchSemanticsNode().config[androidx.compose.ui.semantics.SemanticsProperties.VerticalScrollAxisRange].value()
        body.performTouchInput { swipeUp() }
        compose.waitForIdle()
        assertTrue("Body must scroll", scrollY() > 0f)
        repeat(3) { body.performTouchInput { swipeDown() }; compose.waitForIdle() }
        assertEquals(0f, scrollY(), 1f)
        header.assertIsDisplayed().performTouchInput { swipe(center, center + androidx.compose.ui.geometry.Offset(0f, height * 2f)) }
        compose.waitForIdle()
        header.assertDoesNotExist()
    }

    @Test fun telescopeDiagnosticsFromWindowsAreInEnglish() {
        assertEquals("Finder - settling", englishMountMessage("Finder - stabilizzazione"))
        assertEquals("OnStep: Camera busy", englishMountMessage("OnStep: Camera occupata"))
        assertEquals("Tracking ON", englishMountMessage("Tracking ON"))
    }

    @Test fun telescopeHoldSurvivesTelemetryAndReleasesOnce() {
        val events = mutableListOf<String>()
        val sample = mutableIntStateOf(0)
        compose.setContent {
            var held by remember { mutableStateOf<String?>(null) }
            Column {
                Text(sample.intValue.toString())
                MountPad(true, held, press = { events.add(it); held = it; true },
                    release = { events.add("stop-" + it); held = null },
                    sync = { events.add("sync") }, pulse = { events.add("pulse") })
            }
        }
        for (dir in listOf("N", "S", "E", "W")) compose.onNodeWithText(dir).assertIsDisplayed()
        for (dir in listOf("NE", "SE", "SW", "NW")) {
            compose.onNodeWithText(dir).assertDoesNotExist()
            compose.onNodeWithContentDescription("Move $dir").performTouchInput { down(center); up() }
            compose.runOnIdle {
                assertEquals(listOf(dir.lowercase(), "stop-" + dir.lowercase()), events)
                events.clear()
            }
        }
        val north = compose.onNodeWithContentDescription("Move N")
        north.performTouchInput { down(center) }
        repeat(8) {
            compose.runOnIdle { sample.intValue++ }
            compose.mainClock.advanceTimeBy(260)
            compose.runOnIdle { assertEquals(listOf("n"), events) }
        }
        north.performTouchInput { up() }
        compose.runOnIdle { assertEquals(listOf("n","stop-n"),events) }
        compose.onNodeWithText("Sync").performClick()
        compose.runOnIdle { assertEquals("sync",events.last()) }
    }

    @Test fun modeTapSelectsAndCentersTheRequestedMode() {
        workspace()
        compose.onNodeWithText("Sequence").performClick()
        compose.waitForIdle()
        compose.onNodeWithText("Sequence").assertIsSelected()
        val item = compose.onNodeWithText("Sequence").fetchSemanticsNode().boundsInRoot
        val strip = compose.onNodeWithTag("mode-carousel").fetchSemanticsNode().boundsInRoot
        assertEquals(strip.center.x, item.center.x, 2f)
        compose.onNodeWithTag("mode-settings").performClick()
        compose.onNodeWithText("Sequence opened").assertExists()
    }

    @Test @Config(qualifiers = "w892dp-h412dp-land")
    fun landscapeMovesControlsBesidePreviewWithoutOverlap() {
        workspace()
        val preview = compose.onNodeWithTag("camera-preview").fetchSemanticsNode().boundsInRoot
        val settings = compose.onNodeWithTag("general-settings").fetchSemanticsNode().boundsInRoot
        assertTrue(preview.width > preview.height)
        assertTrue(settings.left >= preview.right)
        compose.onNodeWithTag("mode-settings").assertIsDisplayed().performClick()
        compose.onNodeWithText("Photo opened").assertExists()
    }

    @Test fun swipeChangesModeAndItsSettingsRouteTogether() {
        workspace()
        compose.onNodeWithTag("mode-carousel").performTouchInput { swipeLeft() }
        compose.waitForIdle()
        compose.onNodeWithText("Photo").assertDoesNotExist()
        compose.onNodeWithTag("mode-settings").performClick()
        compose.onNodeWithText("Photo opened").assertDoesNotExist()
    }
}
