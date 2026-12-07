package com.astrophoto.controller.chrome

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.*
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp

@Composable
internal fun ServerLatency(milliseconds: Int?) {
    val strength = when {
        milliseconds == null -> 0
        milliseconds <= 30 -> 4
        milliseconds <= 70 -> 3
        milliseconds <= 150 -> 2
        else -> 1
    }
    val description = milliseconds?.let { "PC round-trip latency $it milliseconds" } ?: "PC latency unavailable"
    Row(
        Modifier.padding(end = 4.dp).semantics { contentDescription = description },
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(3.dp)
    ) {
        Canvas(Modifier.size(17.dp)) {
            val center = Offset(size.width / 2f, size.height * .77f)
            val color = Color(0xFFA8E7EB)
            drawCircle(color.copy(alpha = if (strength > 0) 1f else .26f), 1.15.dp.toPx(), center)
            for (ring in 1..3) {
                val radius = size.width * ring / 6f
                drawArc(color.copy(alpha = if (ring < strength) 1f else .26f), 220f, 100f, false,
                    Offset(center.x - radius, center.y - radius), Size(radius * 2f, radius * 2f),
                    style = Stroke(1.05.dp.toPx(), cap = StrokeCap.Round))
            }
        }
        Text(milliseconds?.let { "$it ms" } ?: "— ms", color = Color.LightGray,
            style = MaterialTheme.typography.labelSmall, maxLines = 1)
    }
}
