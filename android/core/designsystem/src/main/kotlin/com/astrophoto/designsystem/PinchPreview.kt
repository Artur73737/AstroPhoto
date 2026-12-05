package com.astrophoto.designsystem

import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.foundation.gestures.detectTransformGestures
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import kotlin.math.roundToInt

/** Local preview magnification. This leaves camera zoom and capture geometry alone. */
@Composable
fun Modifier.pinchPreview(rotation: Int = 0): Modifier {
    var scale by remember { mutableFloatStateOf(1f) }
    var translation by remember { mutableStateOf(Offset.Zero) }
    return semantics { stateDescription = "Preview zoom ${(scale * 100).roundToInt()}%" }.pointerInput(rotation) {
        detectTransformGestures { centroid, pan, zoom, _ ->
            val nextScale = (scale * zoom).coerceIn(1f, 8f)
            val centre = Offset(size.width / 2f, size.height / 2f)
            val delta = centroid - centre
            val offset = delta + (translation - delta) * (nextScale / scale) + pan
            val sideways = rotation % 180 != 0
            val limitX = (nextScale - 1f) * if (sideways) centre.y else centre.x
            val limitY = (nextScale - 1f) * if (sideways) centre.x else centre.y
            translation = Offset(offset.x.coerceIn(-limitX, limitX), offset.y.coerceIn(-limitY, limitY))
            scale = nextScale
        }
    }.graphicsLayer {
        rotationZ = rotation.toFloat()
        scaleX = scale
        scaleY = scale
        translationX = translation.x
        translationY = translation.y
    }
}


@Composable
fun ZoomablePreviewImage(image: ImageBitmap, description: String, modifier: Modifier, rotation: Int) {
    BoxWithConstraints(modifier.clipToBounds(), contentAlignment = Alignment.Center) {
        val swapped = rotation % 180 != 0
        val availableWidth = if (swapped) maxHeight else maxWidth
        val availableHeight = if (swapped) maxWidth else maxHeight
        val aspect = image.width.toFloat() / image.height
        val width = minOf(availableWidth, availableHeight * aspect)
        Image(image, description, Modifier.requiredSize(width, width / aspect).pinchPreview(rotation),
            contentScale = ContentScale.Fit)
    }
}
