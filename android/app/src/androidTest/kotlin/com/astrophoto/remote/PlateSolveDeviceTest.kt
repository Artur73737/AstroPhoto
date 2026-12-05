package com.astrophoto.remote

import android.os.ParcelFileDescriptor
import androidx.compose.ui.test.*
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.semantics.getOrNull
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.lifecycle.ViewModelProvider
import androidx.test.platform.app.InstrumentationRegistry
import com.astrophoto.network.RemoteRepository
import com.astrophoto.protocol.*
import kotlinx.coroutines.*
import kotlinx.coroutines.flow.first
import kotlinx.serialization.json.jsonObject
import org.junit.Assert.*
import org.junit.Assume.assumeTrue
import org.junit.Rule
import org.junit.Test

class PlateSolveDeviceTest {
    @get:Rule val compose = createAndroidComposeRule<MainActivity>()

    @Test fun liveViewResolutionAndPlateCaptureFromSingleSettingsSheet() = runBlocking<Unit> {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        assumeTrue(InstrumentationRegistry.getArguments().getString("plate_capture") == "true")
        val fixture = instrumentation.uiAutomation.executeShellCommand("cat /data/local/tmp/astrophoto-plate-pairing.txt")
        val code = PairingCode.parse(ParcelFileDescriptor.AutoCloseInputStream(fixture).bufferedReader().use {
            it.readText().trim()
        })
        lateinit var repository: RemoteRepository
        compose.runOnUiThread {
            repository = ViewModelProvider(compose.activity)[ControllerModel::class.java].repository
        }
        repository.connect(code.address, code.key, "Pixel plate solve test")
        val ready = withTimeout(20000) {
            repository.state.first { it.image != null && it.snapshot.flag("connected") && it.tools.isNotEmpty() }
        }
        val captureRevision = ready.snapshot.obj("last_capture").text("revision")
        val rotate = compose.onNodeWithContentDescription("Rotate preview 90 degrees")
        for (rotation in listOf(90, 180, 270, 0)) {
            rotate.performClick()
            rotate.assert(SemanticsMatcher.expectValue(SemanticsProperties.StateDescription, "Preview rotation $rotation degrees"))
        }
        val zoomNode = compose.onNode(
            SemanticsMatcher.expectValue(SemanticsProperties.StateDescription, "Preview zoom 100%"),
            useUnmergedTree = true
        )
        zoomNode.performTouchInput {
            val dx = width * .12f
            pinch(center - Offset(dx, 0f), center - Offset(dx * 2, 0f),
                center + Offset(dx, 0f), center + Offset(dx * 2, 0f))
        }
        compose.onNode(SemanticsMatcher("preview is magnified") { node ->
            val zoom = node.config.getOrNull(SemanticsProperties.StateDescription).orEmpty()
            zoom.startsWith("Preview zoom ") && zoom != "Preview zoom 100%"
        }, useUnmergedTree = true).assertExists()
        compose.onNodeWithTag("mode-settings").performClick()
        compose.onNodeWithText("Live View resolution").performScrollTo().performClick()
        compose.onNodeWithText("640 px").performClick()
        compose.onNodeWithText("640 px").assertExists()
        val resized = withTimeoutOrNull(12000) {
            repository.state.first { state ->
                state.image?.let { maxOf(it.width, it.height) == 640 } == true
            }
        }
        val current = repository.state.value
        assertNotNull("Expected 640 px, got ${current.image?.width} × ${current.image?.height}, error ${current.error}", resized)
        android.util.Log.i("AstroPlateValidation", "Live View ${resized?.image?.width} × ${resized?.image?.height}")
        compose.onNodeWithText("+ Plate solve").performScrollTo().performClick()
        compose.onNodeWithText("Capture and solve").performScrollTo().performClick()
        val captured = withTimeout(40000) {
            repository.state.first { it.snapshot.obj("last_capture").text("revision") != captureRevision }
        }
        assertTrue(captured.snapshot.obj("last_capture").array("files").isNotEmpty())
        compose.onAllNodes(SemanticsMatcher.keyIsDefined(SemanticsProperties.ProgressBarRangeInfo))
            .onFirst().assertExists()
        var result = repository.request("true_north_state").jsonObject
        withTimeout(180000) {
            while (result.flag("busy")) {
                delay(750)
                result = repository.request("true_north_state").jsonObject
            }
        }
        assertTrue("No solve status returned", result.text("message").isNotBlank())
        android.util.Log.i("AstroPlateValidation", "640 px Live View; capture downloaded; ${result.text("message")}")
        withTimeout(15000) { repository.state.first { it.snapshot.flag("live_view") } }
    }
}
