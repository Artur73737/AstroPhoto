package com.astrophoto.remote

import android.os.ParcelFileDescriptor
import androidx.compose.ui.test.*
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.lifecycle.ViewModelProvider
import androidx.test.platform.app.InstrumentationRegistry
import com.astrophoto.network.RemoteRepository
import com.astrophoto.protocol.*
import kotlinx.coroutines.*
import kotlinx.coroutines.flow.first
import org.junit.Assert.*
import org.junit.Assume.assumeTrue
import org.junit.Rule
import org.junit.Test

class RemoteLatencyDeviceTest {
    @get:Rule val compose = createAndroidComposeRule<MainActivity>()

    @Test fun cameraControlRemainsResponsiveDuringBinaryPreview() = runBlocking<Unit> {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        assumeTrue(InstrumentationRegistry.getArguments().getString("remote_latency") == "true")
        val fixture = instrumentation.uiAutomation.executeShellCommand("cat /data/local/tmp/astrophoto-latency-pairing.txt")
        val code = PairingCode.parse(ParcelFileDescriptor.AutoCloseInputStream(fixture).bufferedReader().use { it.readText().trim() })
        lateinit var repository: RemoteRepository
        compose.runOnUiThread {
            repository = ViewModelProvider(compose.activity)[ControllerModel::class.java].repository
        }
        repository.connect(code.address, code.key, "Pixel latency validation")
        withTimeout(20_000) {
            repository.state.first { it.snapshot.flag("connected") && it.image != null && it.fps > 0 && it.serverRoundTripMs != null }
        }
        compose.onNode(hasContentDescription("PC round-trip latency", substring = true)).assertIsDisplayed()
        compose.waitUntil(7_000) {
            compose.onAllNodesWithTag("live-view-histogram").fetchSemanticsNodes().isNotEmpty()
        }
        val view = compose.onNodeWithTag("camera-preview").fetchSemanticsNode().boundsInRoot
        val live = compose.onNodeWithTag("live-view-status").fetchSemanticsNode().boundsInRoot
        val zoom = compose.onNodeWithTag("live-view-zoom").fetchSemanticsNode().boundsInRoot
        val histogram = compose.onNodeWithTag("live-view-histogram").fetchSemanticsNode().boundsInRoot
        val tolerance = view.width * .015f
        assertTrue("Zoom is not horizontally centered", kotlin.math.abs(zoom.center.x - view.center.x) < tolerance)
        assertTrue("Live View status is not on the zoom row", kotlin.math.abs(live.center.y - zoom.center.y) < tolerance)
        assertTrue("Histogram is not on the zoom row", kotlin.math.abs(histogram.center.y - zoom.center.y) < tolerance)
        val durations = mutableListOf<Double>()
        val rates = mutableListOf<Float>()
        repeat(30) {
            val start = System.nanoTime()
            val reply = repository.request("camera_properties")
            assertNotNull(reply)
            durations += (System.nanoTime() - start) / 1e6
            rates += repository.state.value.fps
            delay(100)
        }
        val sorted = durations.sorted()
        val p50 = sorted[sorted.size / 2]
        val p95 = sorted[(sorted.size * .95).toInt()]
        val fps = rates.sorted()[rates.size / 2]
        assertTrue("No Live View update while sending commands", fps > 0)
        android.util.Log.i("AstroLatency", "control_p50_ms=$p50 control_p95_ms=$p95 preview_fps=$fps")
    }
}
