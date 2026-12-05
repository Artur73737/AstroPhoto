package com.astrophoto.controller

import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.KeyboardType
import com.astrophoto.network.*
import com.astrophoto.protocol.*
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.launch
import kotlinx.serialization.json.*

@Composable
internal fun PlateSolveControls(state: RemoteState, repository: RemoteRepository) {
    if (!state.tools.any { (it as? JsonObject)?.text("name") == "plate_capture_solve" }) return
    var expanded by rememberSaveable { mutableStateOf(false) }
    var fovText by rememberSaveable { mutableStateOf("") }
    val solve = state.snapshot.obj("plate_solve")
    var submitting by remember { mutableStateOf(false) }
    var error by remember { mutableStateOf<String?>(null) }
    val scope = rememberCoroutineScope()
    TextButton(onClick = { expanded = !expanded }, modifier = Modifier.fillMaxWidth()) {
        Text(if (expanded) "− Plate solve" else "+ Plate solve")
    }
    if (!expanded) return
    val fov = if (fovText.isBlank()) 0.0 else fovText.replace(',', '.').toDoubleOrNull()
    val valid = fov != null && fov in 0.0..180.0
    OutlinedTextField(
        value = fovText, onValueChange = { fovText = it },
        label = { Text("Field of view in degrees (blank for auto)") },
        singleLine = true, isError = !valid, modifier = Modifier.fillMaxWidth(),
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal)
    )
    Button(
        enabled = valid && state.canChangeCamera && state.snapshot.flag("connected") && !submitting && !solve.flag("busy"),
        onClick = {
            submitting = true
            error = null
            scope.launch {
                try {
                    repository.request("plate_capture_solve", buildJsonObject { put("fov", fov!!) })

                } catch (e: CancellationException) {
                    throw e
                } catch (e: Exception) {
                    error = e.message
                } finally {
                    submitting = false
                }
            }
        }
    ) { Text("Capture and solve") }
    val running = submitting || solve.flag("busy")
    val message = when {
        submitting -> "Requesting capture…"
        running -> solve.text("phase", "Preparing plate solve…")
        solve.flag("attempted") && solve.obj("result").isEmpty() -> "Plate solve failed: " + solve.text("message")
        else -> solve.text("message")
    }
    if (running) LinearProgressIndicator(Modifier.fillMaxWidth())
    (error ?: message).takeIf { it.isNotBlank() }?.let { Text(it, style = MaterialTheme.typography.bodySmall) }
}
