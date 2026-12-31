package com.astrophoto.designsystem

import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.tween
import androidx.compose.foundation.gestures.Orientation
import androidx.compose.foundation.gestures.draggable
import androidx.compose.foundation.gestures.rememberDraggableState
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Close
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import kotlinx.coroutines.launch

/** Only the fixed header owns the sheet drag. Body scroll and flings stay local. */
@Composable
fun HeaderSheet(title: String, dismiss: () -> Unit, content: @Composable ColumnScope.() -> Unit) {
    val progress = remember { Animatable(1f) }
    var drag by remember { mutableFloatStateOf(0f) }
    val threshold = with(LocalDensity.current) { 64.dp.toPx() }
    val scope = rememberCoroutineScope()
    var closing by remember { mutableStateOf(false) }
    val currentDismiss by rememberUpdatedState(dismiss)
    fun close() {
        if (closing) return
        closing = true
        scope.launch {
            progress.animateTo(1f, tween(180))
            currentDismiss()
        }
    }

    Dialog(onDismissRequest = ::close, properties = DialogProperties(
        usePlatformDefaultWidth = false, dismissOnClickOutside = false, decorFitsSystemWindows = false
    )) {
        LaunchedEffect(Unit) { progress.animateTo(0f, tween(210)) }
        Box(Modifier.fillMaxSize().windowInsetsPadding(WindowInsets.safeDrawing), contentAlignment = Alignment.BottomCenter) {
            Surface(
                modifier = Modifier.widthIn(max = 640.dp).fillMaxWidth().graphicsLayer {
                    translationY = drag + (size.height - drag) * progress.value
                },
                shape = RoundedCornerShape(topStart = 28.dp, topEnd = 28.dp)
            ) {
                Column {
                    Column(Modifier.fillMaxWidth().testTag("sheet-header").draggable(
                        orientation = Orientation.Vertical,
                        enabled = !closing,
                        state = rememberDraggableState { delta -> drag = (drag + delta).coerceAtLeast(0f) },
                        onDragStopped = { speed ->
                            if (drag >= threshold || (drag > threshold / 4 && speed > threshold * 12)) close()
                            else {
                                val start = drag
                                androidx.compose.animation.core.animate(start, 0f, animationSpec = tween(130)) { value, _ -> drag = value }
                            }
                        }
                    )) {
                        Surface(Modifier.align(Alignment.CenterHorizontally).padding(top = 10.dp).size(32.dp, 4.dp),
                            shape = RoundedCornerShape(2.dp), color = MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = .4f)) {}
                        Row(Modifier.fillMaxWidth().padding(start = 20.dp, end = 8.dp), verticalAlignment = Alignment.CenterVertically) {
                            Text(title, Modifier.weight(1f), style = MaterialTheme.typography.titleLarge)
                            IconButton(onClick = ::close) { Icon(Icons.Outlined.Close, "Close " + title) }
                        }
                    }
                    HorizontalDivider()
                    content()
                }
            }
        }
    }
}
