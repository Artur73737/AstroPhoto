package com.astrophoto.controller.chrome

import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.platform.testTag
import kotlinx.coroutines.isActive
import androidx.compose.ui.unit.dp
import com.astrophoto.controller.model.*
import com.astrophoto.network.*

@Composable internal fun RecentPhotosButton(state: RemoteState, onClick: () -> Unit) {
    IconButton(onClick = onClick, enabled = state.authenticated, modifier = Modifier.testTag("open-gallery")) {
        val image = state.thumbnail
        if (image == null) Icon(Icons.Outlined.PhotoLibrary, "Photos on PC", tint = Color.White)
        else Image(image.asImageBitmap(), "Photos on PC", Modifier.size(32.dp).clip(RoundedCornerShape(8.dp)))
    }
}

@Composable internal fun ShutterControls(mode: CameraMode, action: ShutterAction, state: RemoteState, secondary: @Composable () -> Unit, perform: () -> Unit) {
    Row(Modifier.fillMaxWidth().height(88.dp).padding(horizontal = 16.dp), horizontalArrangement = Arrangement.SpaceEvenly, verticalAlignment = Alignment.CenterVertically) {
        Spacer(Modifier.size(48.dp))
        val fill = when { !action.enabled -> Color.DarkGray; action.stop -> Color(0xFFE65353); else -> Color.White }
        val exposure = state.shutterExposureProgress()
        val magenta = Color(0xFFFF42B5)
        val idleRing = if (exposure == null) {
            Modifier.border(2.dp, if (action.enabled) magenta else Color(0xFF9B3978), CircleShape)
        } else Modifier
        Box(Modifier.size(78.dp).then(idleRing), contentAlignment = Alignment.Center) {
            Box(Modifier.fillMaxSize().padding(6.dp)) {
                FilledIconButton(onClick = perform, enabled = action.enabled, modifier = Modifier.fillMaxSize().testTag("primary-camera-action"),
                    colors = IconButtonDefaults.filledIconButtonColors(containerColor = fill, contentColor = if (action.stop) Color.White else Color.Black, disabledContainerColor = fill)) {
                    if (action.stop) Icon(Icons.Outlined.Stop, action.label, Modifier.size(30.dp))
                    else Icon(when (mode) { CameraMode.Sequence, CameraMode.Capture -> Icons.Outlined.BurstMode; CameraMode.Stack -> Icons.Outlined.Layers; CameraMode.Focus -> Icons.Outlined.CenterFocusStrong; else -> Icons.Outlined.CameraAlt }, action.label, Modifier.size(27.dp))
                }
            }
            if (exposure != null) {
                ShutterExposureRing(state, magenta)
            }
        }
        Box(Modifier.size(48.dp), contentAlignment = Alignment.Center) { secondary() }
    }
}

@Composable private fun ShutterExposureRing(state: RemoteState, color: Color) {
    var sampleNanos by remember { mutableLongStateOf(System.nanoTime()) }
    LaunchedEffect(Unit) {
        while (isActive) {
            withFrameNanos { sampleNanos = System.nanoTime() }
        }
    }
    val fraction = state.shutterExposureProgress(sampleNanos)?.fraction ?: 0f
    Canvas(Modifier.fillMaxSize().progressSemantics(fraction).testTag("shutter-exposure-progress").padding(2.dp)) {
        if (fraction > 0f) {
            drawArc(color, startAngle = -90f, sweepAngle = 360f * fraction, useCenter = false,
                style = Stroke(width = 3.dp.toPx(), cap = StrokeCap.Butt))
        }
    }
}

@Composable internal fun CameraFooter(mode: CameraMode, general: () -> Unit, modeSettings: () -> Unit, modes: @Composable () -> Unit) {
    Row(Modifier.fillMaxWidth().height(56.dp).padding(horizontal = 12.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.SpaceBetween) {
        IconButton(onClick = general, modifier = Modifier.size(48.dp).testTag("general-settings")) { Icon(Icons.Outlined.Settings, "General settings", tint = Color.White) }
        Box(Modifier.weight(1f)) { modes() }
        IconButton(onClick = modeSettings, modifier = Modifier.size(48.dp).testTag("mode-settings")) { Icon(Icons.Outlined.Tune, "${mode.title} settings", tint = Color.White) }
    }
}
