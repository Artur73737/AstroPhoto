package com.astrophoto.controller.chrome

import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.unit.dp
import com.astrophoto.network.RemoteState
import com.astrophoto.protocol.*
import kotlinx.coroutines.delay
import kotlin.math.abs

@Composable
internal fun CameraNotice(state: RemoteState, clearError: () -> Unit, modifier: Modifier = Modifier) {
    val point = state.snapshot.obj("point_autofocus")
    val phase = point.text("phase")
    val detail = point.text("detail")
    var notice by remember { mutableStateOf<Notice?>(null) }
    val dismissError by rememberUpdatedState(clearError)
    fun dismiss() {
        val dismissed = notice
        notice = null
        if (dismissed?.clearError == true) dismissError()
    }
    LaunchedEffect(state.error) {
        state.error?.let { notice = Notice(it, failure = true, clearError = true) }
    }
    LaunchedEffect(phase, detail) {
        if (state.error == null && detail.isNotBlank() && phase in listOf("complete", "failed", "cancelled"))
            notice = Notice(detail, failure = phase == "failed")
    }
    LaunchedEffect(notice) {
        if (notice != null) {
            delay(3_000)
            dismiss()
        }
    }
    notice?.let { current ->
        val theme = MaterialTheme.colorScheme
        Surface(
            modifier.navigationBarsPadding().padding(horizontal = 16.dp, vertical = 12.dp)
                .widthIn(max = 480.dp).testTag("camera-notice")
                .pointerInput(current) {
                    var distance = 0f
                    detectDragGestures(
                        onDragStart = { distance = 0f },
                        onDragEnd = { if (distance > 36.dp.toPx()) dismiss() },
                    ) { change, movement ->
                        change.consume()
                        distance += abs(movement.x) + abs(movement.y)
                    }
                },
            shape = MaterialTheme.shapes.medium,
            color = if (current.failure) theme.errorContainer else theme.inverseSurface,
            contentColor = if (current.failure) theme.onErrorContainer else theme.inverseOnSurface,
        ) {
            Text(current.text, Modifier.padding(horizontal = 16.dp, vertical = 12.dp), style = MaterialTheme.typography.bodyMedium)
        }
    }
}

private data class Notice(val text: String, val failure: Boolean, val clearError: Boolean = false)
