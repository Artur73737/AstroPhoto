package com.astrophoto.remote

import android.os.ParcelFileDescriptor
import androidx.compose.ui.graphics.toPixelMap
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.test.*
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.lifecycle.ViewModelProvider
import androidx.test.platform.app.InstrumentationRegistry
import com.astrophoto.network.RemoteRepository
import com.astrophoto.network.isZwo
import com.astrophoto.network.shutterExposureProgress
import com.astrophoto.protocol.*
import kotlinx.coroutines.*
import kotlinx.coroutines.flow.first
import kotlinx.serialization.json.*
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assert.assertFalse
import org.junit.Assume.assumeTrue
import org.junit.Rule
import org.junit.Test

class ShutterExposureDeviceTest {
    @get:Rule val compose = createAndroidComposeRule<MainActivity>()

    @Test fun zwoPreviewAdvancesTheShutterRingOnlyAbove300Milliseconds() = runBlocking<Unit> {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        assumeTrue(InstrumentationRegistry.getArguments().getString("remote_shutter") == "true")
        val fixture = instrumentation.uiAutomation.executeShellCommand("cat /data/local/tmp/astrophoto-latency-pairing.txt")
        val code = PairingCode.parse(ParcelFileDescriptor.AutoCloseInputStream(fixture).bufferedReader().use { it.readText().trim() })
        lateinit var repository: RemoteRepository
        compose.runOnUiThread {
            repository = ViewModelProvider(compose.activity)[ControllerModel::class.java].repository
        }
        repository.connect(code.address, code.key, "Pixel shutter validation")
        withTimeout(20_000) {
            repository.state.first { it.snapshot.flag("connected") && it.isZwo && it.image != null }
        }

        val control = repository.state.value.snapshot.array("device_controls")
            .filterIsInstance<JsonObject>()
            .first { it.text("unit") == "us" }
        val id = control.text("id").toInt()
        val original = control.text("value").toLong()
        suspend fun exposure(micros: Long, automatic: Boolean = false) {
            val command = repository.request("camera_set_native_control", buildJsonObject {
                put("id", id)
                put("value", micros)
                put("automatic", automatic)
            }).jsonObject
            withTimeout(10_000) {
                while (true) {
                    val status = repository.request("command_status", buildJsonObject {
                        put("id", command.text("id").toLong())
                    }).jsonObject
                    when (status.text("status")) {
                        "completed" -> break
                        "failed", "error" -> error(status.toString())
                    }
                    delay(50)
                }
            }
        }

        fun waitForProgress(range: ClosedFloatingPointRange<Float>) {
            compose.waitUntil(10_000) {
                compose.mainClock.advanceTimeByFrame()
                compose.onAllNodesWithTag("shutter-exposure-progress").fetchSemanticsNodes()
                    .any { it.config[SemanticsProperties.ProgressBarRangeInfo].current in range }
            }
        }

        fun assertOnlyElapsedArcIsDrawn() {
            waitForProgress(0.42f..0.58f)
            val pixels = compose.onNodeWithTag("shutter-exposure-progress").captureToImage().toPixelMap()
            val edgeWidth = pixels.width / 14
            val center = pixels.height / 2
            fun hasMagenta(columns: IntRange): Boolean = columns.any { x ->
                (center - 2..center + 2).any { y ->
                    val color = pixels[x, y]
                    color.red - color.green > 0.18f && color.blue - color.green > 0.18f
                }
            }
            assertTrue("The elapsed half must show magenta", hasMagenta(pixels.width - edgeWidth until pixels.width))
            assertFalse("The remaining half must be transparent", hasMagenta(0 until edgeWidth))
        }

        try {
            exposure(300_000)
            withTimeout(10_000) {
                val state = repository.state.first { it.snapshot.obj("stream_exposure").text("seconds").toDoubleOrNull() == .3 }
                assertNull(state.shutterExposureProgress())
            }
            compose.onNodeWithTag("shutter-exposure-progress").assertDoesNotExist()
            exposure(3_000_000)
            withTimeout(10_000) {
                repository.state.first { it.shutterExposureProgress()?.seconds == 3.0 }
            }
            compose.mainClock.autoAdvance = false
            waitForProgress(0.05f..0.45f)
            assertOnlyElapsedArcIsDrawn()
            waitForProgress(0.65f..0.99f)
            compose.onAllNodes(SemanticsMatcher.keyIsDefined(SemanticsProperties.ProgressBarRangeInfo))
                .assertCountEquals(1)
            waitForProgress(0.05f..0.45f)
            compose.onNodeWithTag("general-settings").performTouchInput { click() }
        } finally {
            exposure(original, control.flag("automatic"))
            compose.mainClock.autoAdvance = true
        }
    }
}
