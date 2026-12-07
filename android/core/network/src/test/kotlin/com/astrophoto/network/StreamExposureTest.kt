package com.astrophoto.network

import kotlinx.serialization.json.*
import kotlin.test.*

class StreamExposureTest {
    private fun state(seconds: Double = .5, active: Boolean = true, module: String = "zwo_asi") = RemoteState(
        authenticated = true, snapshotSampleNanos = 1_000_000_000,
        snapshot = buildJsonObject {
            put("camera_module", buildJsonObject { put("id", module) })
            put("stream_exposure", buildJsonObject { put("seconds", seconds); put("active", active); put("elapsed_seconds", .1) })
        }
    )
    @Test fun interpolatesOwnClockAndClampsUntilNativeReadout() {
        assertEquals(.5f, state().streamExposureProgress(1_150_000_000)!!.fraction)
        assertEquals(1f, state().streamExposureProgress(5_000_000_000)!!.fraction)
        assertEquals(.2f, state().streamExposureProgress(0)!!.fraction)
    }
    @Test fun onlyLongActiveAsiExposuresAppear() {
        assertNull(state(.25).streamExposureProgress())
        assertNull(state(active = false).streamExposureProgress())
        assertNull(state(module = "canon_eos_1100d").streamExposureProgress())
    }
    @Test fun estimatesCaptureAndStackExposureButNotShortShotsOrProcessing() {
        fun read(seconds: Double, stack: Boolean, exposing: Boolean) = state().copy(snapshot = buildJsonObject {
            put(if (stack) "live_stack" else "sequence", buildJsonObject {
                put("state", "Running")
                put("active", true)
                put("phase", if (exposing) "exposing" else "processing")
                put("exposure_active", exposing)
                put("exposure_seconds", seconds)
                put("exposure_elapsed", .25)
            })
        })
        assertEquals(.5f, read(1.0, false, true).activeExposureProgress(1_250_000_000)!!.fraction)
        assertEquals(.5f, read(1.0, true, true).activeExposureProgress(1_250_000_000)!!.fraction)
        assertNull(read(.5, false, true).activeExposureProgress())
        assertNull(read(1.0, true, false).activeExposureProgress())
    }
    @Test fun shutterRingUses300MillisecondThresholdForStillsAndZwoLiveView() {
        fun shot(seconds: Double, active: Boolean = true) = state().copy(snapshot = buildJsonObject {
            put("sequence", buildJsonObject {
                put("state", "Running")
                put("exposure_active", active)
                put("exposure_seconds", seconds)
                put("exposure_elapsed", .1)
            })
        })
        val sample = 1_100_000_000L
        assertNull(shot(.3).shutterExposureProgress(sample))
        assertNull(shot(.4, active = false).shutterExposureProgress(sample))
        assertEquals(.5f, shot(.4).shutterExposureProgress(sample)?.fraction)
        assertNull(state(.3).shutterExposureProgress(sample))
        assertEquals(.5f, state(.4).shutterExposureProgress(sample)?.fraction)
    }

    @Test fun recordingLocksCameraUntilFinalization() {
        val recording = state().copy(snapshot = buildJsonObject {
            put("frame_capture", buildJsonObject { put("active", true); put("finishing", true) })
        })
        assertTrue(recording.frameRecordingActive)
        assertFalse(recording.canChangeCamera)
        assertTrue(state().canChangeCamera)
    }
}
