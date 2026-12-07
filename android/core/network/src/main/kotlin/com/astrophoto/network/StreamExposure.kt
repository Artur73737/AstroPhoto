package com.astrophoto.network

import com.astrophoto.protocol.*
import kotlinx.serialization.json.*

data class ExposureProgress(val seconds: Double, val elapsed: Double) {
    val fraction: Float get() = if (seconds > 0) (elapsed / seconds).coerceIn(0.0, 1.0).toFloat() else 0f
}

/** Server-reported estimate, interpolated on the phone's own monotonic clock. */
fun RemoteState.streamExposureProgress(nowNanos: Long = System.nanoTime()): ExposureProgress? {
    val exposure = snapshot.obj("stream_exposure")
    val seconds = exposure["seconds"]?.jsonPrimitive?.doubleOrNull ?: return null
    if (!isZwo || !exposure.flag("active") || !seconds.isFinite() || seconds <= .25) return null
    val base = exposure["elapsed_seconds"]?.jsonPrimitive?.doubleOrNull ?: 0.0
    if (!base.isFinite()) return null
    return ExposureProgress(seconds, base.coerceAtLeast(0.0) + (nowNanos - snapshotSampleNanos).coerceAtLeast(0) / 1e9)
}


/** Progress for still exposures and ZWO Live View frames longer than 300 ms. */
fun RemoteState.shutterExposureProgress(nowNanos: Long = System.nanoTime()): ExposureProgress? {
    if (!captureActive) return streamExposureProgress(nowNanos)?.takeIf { it.seconds > .3 }
    val shot = snapshot.obj("sequence").takeIf { it.flag("exposure_active") } ?: return null
    return measuredExposureProgress(shot, .3, nowNanos)
}

/** Live View, individual captures and stacking share one progress display. */
fun RemoteState.activeExposureProgress(nowNanos: Long = System.nanoTime()): ExposureProgress? {
    val stack = snapshot.obj("live_stack")
    val shot = snapshot.obj("sequence")
    val reading = when {
        stack.flag("active") -> stack.takeIf { it.text("phase") == "exposing" }
        captureActive -> shot.takeIf { it.flag("exposure_active") }
        else -> return streamExposureProgress(nowNanos)?.takeIf { it.seconds > .5 }
    } ?: return null
    return measuredExposureProgress(reading, .5, nowNanos)
}

private fun RemoteState.measuredExposureProgress(reading: JsonObject, minimum: Double, nowNanos: Long): ExposureProgress? {
    val seconds = reading.text("exposure_seconds").toDoubleOrNull()?.takeIf { it.isFinite() && it > minimum }
        ?: return null
    val elapsed = reading.text("exposure_elapsed").toDoubleOrNull()?.takeIf { it.isFinite() } ?: return null
    return ExposureProgress(seconds, elapsed.coerceAtLeast(0.0) + (nowNanos - snapshotSampleNanos).coerceAtLeast(0) / 1e9)
}
