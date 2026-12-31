package com.astrophoto.controller

import androidx.compose.foundation.Canvas
import androidx.compose.ui.graphics.drawscope.rotate
import androidx.compose.ui.graphics.drawscope.scale
import androidx.compose.ui.graphics.vector.PathParser
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.onClick
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import com.astrophoto.network.RemoteRepository
import com.astrophoto.protocol.*
import kotlinx.coroutines.*
import kotlinx.serialization.json.*
import java.util.UUID

// Windows 0.10.15 sends some mount diagnostics in Italian, even to English clients.
private val mountDiagnostics = mapOf(
    "Finder - stabilizzazione" to "Finder - settling",
    "Conferma sensore in piano al polo" to "Confirm the sensor was level at the pole",
    "Verifica connessione e stato montatura" to "Check the mount connection and status",
    "Seleziona un profilo in Impostazioni > Setup" to "Select a profile in Settings > Setup",
    "Verifica parametri ASTAP" to "Check ASTAP settings",
    "Attendi montatura pronta e tracking attivo" to "Wait for the mount to be ready and tracking",
    "Auto ASTAP OFF - verifica tracking" to "Auto ASTAP OFF - check tracking",
    "Setup mancante" to "Missing setup",
    "Camera occupata" to "Camera busy",
    "Seleziona un soggetto" to "Select a target",
    "Connetti OnStep / Connect OnStep" to "Connect OnStep",
    "Verifica il profilo Setup e disattiva il controllo ASTAP" to "Check your setup profile and turn off Auto ASTAP",
    "Profilo cambiato" to "Profile changed",
    "Setup occupato" to "Setup busy",
    "ASTAP: 1–1440 min, 0.001° ≤ errore < 5°" to "ASTAP: 1–1440 min, 0.001° ≤ error < 5°",
)

internal fun englishMountMessage(message: String): String {
    if (message.isEmpty()) return message
    mountDiagnostics[message]?.let { return it }
    // A transport error may prefix the diagnostic with the command name.
    val match = mountDiagnostics.entries.firstOrNull { message.endsWith(it.key) } ?: return message
    return message.removeSuffix(match.key) + match.value
}

private suspend fun RemoteRepository.mount(action: String, data: JsonObjectBuilder.() -> Unit = {}): JsonObject =
    request("telescope_control", buildJsonObject { put("action", action); data() }).jsonObject

private data class Target(val name: String, val ra: Double, val dec: Double)

@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun TelescopeScreen(repository: RemoteRepository, authenticated: Boolean) {
    var status by remember { mutableStateOf(buildJsonObject {}) }
    var error by remember { mutableStateOf("") }
    var port by rememberSaveable { mutableStateOf("") }
    var baud by rememberSaveable { mutableStateOf("9600") }
    var speed by rememberSaveable { mutableIntStateOf(-1) }
    var held by remember { mutableStateOf<String?>(null) }
    var catalog by rememberSaveable { mutableStateOf(false) }
    var fov by rememberSaveable { mutableStateOf("") }
    val targetSaver = androidx.compose.runtime.saveable.listSaver<Target?, Any>(
        save = { if (it == null) emptyList() else listOf(it.name, it.ra, it.dec) },
        restore = { if (it.isEmpty()) null else Target(it[0] as String, it[1] as Double, it[2] as Double) })
    var target by rememberSaveable(stateSaver = targetSaver) { mutableStateOf<Target?>(null) }
    var sending by remember { mutableStateOf(false) }
    val scope = rememberCoroutineScope()
    val lifecycle = LocalLifecycleOwner.current.lifecycle
    val connected = authenticated && status.flag("connected")
    val busy = held != null || status.flag("busy") || sending
    val telemetry = status.obj("telemetry")
    val trackingKnown = connected && !telemetry.flag("stale") && telemetry.containsKey("tracking")
    val tracking = trackingKnown && telemetry.flag("tracking")
    val profiles = status.array("profiles").map { it.jsonObject }
    val setup = status.text("setup")
    val automatic = status.flag("auto_center")
    val level = status.flag("level_confirmed")
    val seconds = status.text("next_seconds").toIntOrNull() ?: 0
    var editLimits by remember { mutableStateOf(false) }
    LaunchedEffect(setup) { if (setup.isNotBlank()) fov = "" }
    val reportedSpeeds = telemetry.array("presets").map { it.jsonObject }
    val ports = status.array("ports").map { it.jsonObject }
    val chosenPort = ports.firstOrNull { it.text("id") == port } ?: ports.firstOrNull()
    val fovNumber = if (fov.isBlank()) 0.0 else fov.replace(',', '.').toDoubleOrNull()

    fun dispatch(action: String, data: JsonObjectBuilder.() -> Unit = {}) {
        if (!authenticated) return
        scope.launch {
            if (action != "stop") sending = true
            error = ""
            try {
                repository.mount(action, data)
                status = repository.mount("state")
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                error = e.message?.let(::englishMountMessage) ?: "Command failed"
            } finally {
                if (action != "stop") sending = false
            }
        }
    }

    LaunchedEffect(authenticated) {
        if (!authenticated) return@LaunchedEffect
        var fetchPorts = true
        while (isActive) {
            try {
                status = repository.mount(if (fetchPorts) "ports" else "state")
                fetchPorts = false
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                error = e.message?.let(::englishMountMessage) ?: "Telemetry unavailable"
            }
            delay(if (status.flag("connected")) 260L else 1200L)
        }
    }
    DisposableEffect(lifecycle) {
        val observer = LifecycleEventObserver { _, event ->
            if (event == Lifecycle.Event.ON_STOP) held = null
        }
        lifecycle.addObserver(observer)
        onDispose { lifecycle.removeObserver(observer) }
    }
    LaunchedEffect(held, connected) {
        val direction = held ?: return@LaunchedEffect
        if (!connected) return@LaunchedEffect
        val token = UUID.randomUUID().toString()
        try {
            var first = true
            while (isActive) {
                val result = repository.mount("hold") {
                    put("token", token); put("begin", first); put("direction", direction); put("preset", speed)
                }
                if (!result.flag("accepted")) { held = null; error = "Motion stopped"; break }
                first = false
                delay(150)
            }
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            held = null
            error = e.message?.let(::englishMountMessage) ?: "Motion unavailable"
        } finally {
            withContext(NonCancellable) {
                withTimeoutOrNull(450) {
                    try { repository.mount("release") { put("token", token) } }
                    catch (_: Exception) { /* The PC also expires the hold automatically. */ }
                }
            }
        }
    }
    Surface(Modifier.fillMaxSize(), color = MaterialTheme.colorScheme.surface) {
        Column(
            Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 16.dp, vertical = 6.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            val message = status.text("phase").ifBlank { status.text("message") }
            val mountState = when {
                !authenticated -> "PC disconnected"
                !connected -> "Disconnected"
                !trackingKnown -> "Waiting for data"
                telemetry.text("fault","0") != "0" -> "Error " + telemetry.text("fault")
                telemetry.flag("parked") -> "Parked"
                telemetry.flag("paused") -> "Paused"
                telemetry.flag("moving") -> "Moving"
                else -> "Connected"
            }
            val phase = when {
                held != null -> "Manual slew"
                message.startsWith("On-Step") || message.startsWith("OnStepX") || message == "Manual slew" ||
                    message == "Guide stopped" || message == "Tracking ON" || message == "Tracking OFF" -> ""
                else -> englishMountMessage(message)
            }
            val colors = MaterialTheme.colorScheme
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                Text(mountState, Modifier.weight(1f), style = MaterialTheme.typography.titleSmall, maxLines = 1)
                Text(when {
                    !trackingKnown -> "Tracking —"
                    tracking -> "✓ Tracking ON"
                    else -> "Tracking OFF"
                }, color = if (tracking) colors.primary else colors.onSurfaceVariant,
                    style = MaterialTheme.typography.labelLarge)
                if (connected) TextButton(onClick = { dispatch("disconnect") }, enabled = !busy) {
                    Text("Disconnect")
                }
            }
            Surface(shape = MaterialTheme.shapes.medium, color = colors.surfaceContainer, modifier = Modifier.fillMaxWidth()) {
                Column(Modifier.padding(horizontal = 14.dp, vertical = 8.dp)) {
                    Row(Modifier.fillMaxWidth()) {
                        for ((label, key) in listOf("RA" to "ra","Dec" to "dec")) {
                            Column(Modifier.weight(1f)) {
                                Text(label, color = colors.onSurfaceVariant, style = MaterialTheme.typography.labelSmall)
                                Text(telescopeNumber(telemetry,key,4) + "°", style = MaterialTheme.typography.titleMedium, maxLines = 1)
                            }
                        }
                    }
                    if (tracking) Text("OnStep  " + telescopeNumber(telemetry,"tracking_hz",5) + " Hz", style = MaterialTheme.typography.bodySmall)
                    Text(status.text("port") + "    A1  " + telescopeNumber(telemetry, "axis1_steps_s", 1) + "    A2  " +
                        telescopeNumber(telemetry, "axis2_steps_s", 1) + " steps/s", maxLines = 1,
                        style = MaterialTheme.typography.bodySmall, color = colors.onSurfaceVariant)
                }
            }
            Text(error.ifBlank { phase }, color = if (error.isBlank()) colors.onSurfaceVariant else colors.error,
                style = MaterialTheme.typography.bodySmall, modifier = Modifier.fillMaxWidth().height(32.dp), maxLines = 2,
                overflow = TextOverflow.Ellipsis)
            if (!connected) {
                Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Box(Modifier.weight(1f)) {
                        MountMenu(chosenPort?.text("label") ?: "COM port", ports.map { it.text("label") },
                            enabled = authenticated && !busy) { index -> port = ports[index].text("id") }
                    }
                    TextButton(onClick = { dispatch("ports") }, enabled = authenticated && !busy) { Text("Refresh") }
                }
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(10.dp), verticalAlignment = Alignment.CenterVertically) {
                    OutlinedTextField(baud, { baud = it.filter(Char::isDigit).take(7) }, label = { Text("Baud") },
                        singleLine = true, modifier = Modifier.width(110.dp))
                    val selectedBaud = baud.toIntOrNull()?.takeIf { it in 1200..2_000_000 }
                    Button(onClick = { dispatch("connect") { put("port", chosenPort!!.text("id")); put("baud", selectedBaud!!) } },
                        enabled = authenticated && !busy && chosenPort != null && selectedBaud != null) { Text("Connect OnStep") }
                }
            }
            val padEnabled = connected && (!busy || held != null)
            MountPad(padEnabled, held, press = {
                if (held != null) false else {
                    held = it
                    true
                }
            }, release = { if (held == it) held = null }, tracking = tracking, syncEnabled = trackingKnown, sync = { dispatch("tracking") { put("enabled", !tracking) } }) { direction ->
                dispatch("jog") { put("direction",direction); put("preset",speed) }
            }
            val speedLabels = listOf("OnStep R" + telemetry.text("preset", "—")) + reportedSpeeds.map {
                "R" + it.text("code") + " · " + telescopeNumber(it,"deg_s",3) + " °/s"
            }
            val active = reportedSpeeds.indexOfFirst { it.text("code").toIntOrNull() == speed } + 1
            MountMenu("Slew speed  ·  " + speedLabels[active], speedLabels, connected && !busy && held == null) {
                speed = if (it == 0) -1 else reportedSpeeds[it-1].text("code").toInt()
            }
            HorizontalDivider()
            if (profiles.isNotEmpty()) MountMenu("Setup  ·  " + setup.ifBlank { "Select profile" },
                profiles.map { it.text("name") }, authenticated && !busy && !automatic) { index ->
                dispatch("setup") { put("profile", profiles[index].text("id").toLong()) }
            }
            val choice = target
            OutlinedButton(onClick = { catalog = true }, enabled = authenticated && !busy && !automatic, modifier = Modifier.fillMaxWidth()) {
                Text(if (automatic) status.text("target") else choice?.name ?: "Catalog · Select target", maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
            if (!automatic) Text(choice?.let { "J2000   RA %.4f°    Dec %+.4f°".format(java.util.Locale.US,it.ra,it.dec) } ?: "J2000   RA —    Dec —",
                style = MaterialTheme.typography.bodySmall)
            fun point(action: String) {
                if (choice == null) return
                dispatch(action) {
                    put("ra", choice.ra); put("dec", choice.dec); put("name", choice.name)
                    if (action == "finder") put("fov", fovNumber ?: 0.0)
                }
            }
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                Checkbox(checked = level, enabled = connected && !busy && !automatic,
                    onCheckedChange = { checked -> dispatch("level") { put("enabled",checked) } })
                Text("At the pole, the long edge of the sensor was level. The camera has stayed fixed to the telescope.",
                    style = MaterialTheme.typography.bodySmall)
            }
            val ready = connected && !busy && !automatic && choice != null
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Button(onClick = { point("goto") }, enabled = ready, modifier = Modifier.weight(1f)) { Text("GoTo") }
                FilledTonalButton(onClick = { point("finder") }, modifier = Modifier.weight(1f),
                    enabled = ready && level && tracking && fovNumber != null && fovNumber in 0.0..89.999) { Text("Finder") }
                Button(onClick = { held = null; dispatch("stop") }, enabled = connected, modifier = Modifier.weight(1f),
                    colors = ButtonDefaults.buttonColors(containerColor = MaterialTheme.colorScheme.error,
                        contentColor = MaterialTheme.colorScheme.onError)) { Text("STOP") }
            }
            if (status.containsKey("auto_center")) {
                Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                    Column(Modifier.weight(1f)) {
                        Text("Auto ASTAP", style = MaterialTheme.typography.titleSmall)
                        Text(when {
                            setup.isBlank() -> "Create a setup profile on the PC"
                            status.flag("auto_running") -> "Checking and recentering…"
                            automatic && seconds == 0 -> "Waiting for camera"
                            automatic -> "Next check %02d:%02d".format(java.util.Locale.US,seconds / 60, seconds % 60)
                            !level -> "Confirm leveling at the pole"
                            !tracking -> "Turn on tracking"
                            choice == null -> "Select a target"
                            else -> "Recenter beyond tolerance"
                        },style = MaterialTheme.typography.bodySmall)
                    }
                    if (setup.isNotBlank()) TextButton(onClick = { editLimits = true }, enabled = !busy && !automatic) {
                        Text(status.text("minutes") + " min · " + status.text("degrees") + "°")
                    }
                    Switch(checked = automatic, enabled = !sending && (automatic ||
                        ready && level && setup.isNotBlank() && tracking && fovNumber != null && fovNumber in 0.0..89.999),
                        onCheckedChange = { enable ->
                            dispatch("auto_center") {
                                put("enabled",enable)
                                if (enable && choice != null) {
                                    put("name", choice.name); put("ra",choice.ra); put("dec",choice.dec)
                                    put("fov", fovNumber ?: 0.0)
                                }
                            }
                        })
                }
                if (editLimits && setup.isNotBlank()) {
                    val id = status.text("setup_id").toLong()
                    var minutes by remember(id) { mutableStateOf(status.text("minutes")) }
                    var limit by remember(id) { mutableStateOf(status.text("degrees")) }
                    val interval = minutes.toIntOrNull()?.takeIf { it in 1..1440 }
                    val degrees = limit.replace(',','.').toDoubleOrNull()?.takeIf { it >= .001 && it < 5 }
                    AlertDialog(onDismissRequest = { editLimits = false }, title = { Text("Auto ASTAP · " + setup) },
                        text = {
                            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                                OutlinedTextField(minutes,{ minutes = it },singleLine = true,isError = interval == null,
                                    label = { Text("Interval (1–1440 min)") })
                                OutlinedTextField(limit,{ limit = it },singleLine = true,isError = degrees == null,
                                    label = { Text("Tolerance (0.001° to <5°)") })
                            }
                        },confirmButton = {
                            TextButton(enabled = interval != null && degrees != null && !busy && !automatic, onClick = {
                                dispatch("finder_settings") { put("profile",id); put("minutes",interval!!); put("degrees",degrees!!) }
                                editLimits = false
                            }) { Text("Save to profile") }
                        },dismissButton = { TextButton(onClick = { editLimits = false }) { Text("Cancel") } })
                }
            }
            OutlinedTextField(fov, { fov = it }, label = { Text("Finder FOV (°) · blank for auto") },
                singleLine = true, isError = fovNumber == null || fovNumber !in 0.0..89.999, enabled = !busy && !automatic,
                modifier = Modifier.fillMaxWidth())
            Text("Finder takes a photo, solves the field and centers the selected target.", style = MaterialTheme.typography.bodySmall)
        }
    }
    if (catalog) MountCatalog(repository, onClose = { catalog = false }) {
        target = it
        catalog = false
    }
}

private fun telescopeNumber(obj: JsonObject, key: String, digits: Int): String =
    obj.text(key).toDoubleOrNull()?.let { "%.${digits}f".format(java.util.Locale.US,it) } ?: "—"

@Composable
private fun MountMenu(label: String, entries: List<String>, enabled: Boolean, select: (Int) -> Unit) {
    var open by remember { mutableStateOf(false) }
    Box {
        OutlinedButton(onClick = { open = true }, enabled = enabled && entries.isNotEmpty(), modifier = Modifier.fillMaxWidth()) {
            Text(label, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
        DropdownMenu(expanded = open,onDismissRequest = { open = false }) {
            entries.forEachIndexed { index, text ->
                DropdownMenuItem(text = { Text(text) }, onClick = { open = false; select(index) })
            }
        }
    }
}

@Composable
internal fun MountPad(enabled: Boolean, held: String?, press: (String) -> Boolean, release: (String) -> Unit,
                     sync: () -> Unit, tracking: Boolean = false, syncEnabled: Boolean = true, pulse: (String) -> Unit) {
    val latestEnabled by rememberUpdatedState(enabled)
    val latestPress by rememberUpdatedState(press)
    val latestRelease by rememberUpdatedState(release)
    val colors = MaterialTheme.colorScheme
    val arrowPath = stringResource(R.string.mount_arrow_path)
    val arrow = remember(arrowPath) { PathParser().parsePathString(arrowPath).toPath() }
    Box(Modifier.size(240.dp).background(colors.surfaceVariant,CircleShape).border(1.dp,colors.outlineVariant,CircleShape)) {
        listOf(Triple("n",0f,Alignment.TopCenter), Triple("s",0f,Alignment.BottomCenter),
            Triple("w",0f,Alignment.CenterStart), Triple("e",0f,Alignment.CenterEnd),
            Triple("ne",45f,Alignment.TopEnd), Triple("nw",315f,Alignment.TopStart),
            Triple("se",135f,Alignment.BottomEnd), Triple("sw",225f,Alignment.BottomStart)).forEach { (id, angle, align) ->
            val ink = if (held == id) colors.onPrimary else colors.onPrimaryContainer
            Box(Modifier.align(align).padding(if (id.length == 1) 7.dp else 32.dp).size(52.dp)
                .background(if (held == id) colors.primary else colors.primaryContainer,CircleShape)
                .semantics {
                    contentDescription = "Move " + id.uppercase()
                    role = Role.Button
                    onClick {
                        if (latestEnabled) {
                            pulse(id)
                            true
                        } else false
                    }
                }
                .pointerInput(id) {
                    detectTapGestures(onPress = {
                        if (latestEnabled && latestPress(id)) {
                            try {
                                tryAwaitRelease()
                            } finally { latestRelease(id) }
                        }
                    })
                }, contentAlignment = Alignment.Center) {
                if (id.length == 1) {
                    Text(id.uppercase(), color = ink, fontSize = 22.sp, lineHeight = 26.sp, fontWeight = FontWeight.Medium)
                } else {
                    Canvas(Modifier.size(26.dp)) {
                        rotate(angle) {
                            scale(size.width / 24f, pivot = androidx.compose.ui.geometry.Offset.Zero) {
                                drawPath(arrow, ink)
                            }
                        }
                    }
                }
            }
        }
        FilledTonalButton(onClick = sync, enabled = enabled && held == null && syncEnabled, modifier = Modifier.align(Alignment.Center).size(68.dp), shape = CircleShape, contentPadding = PaddingValues(0.dp)) {
            Text(if (tracking) "Track off" else "Sync", style = MaterialTheme.typography.labelMedium)
        }
    }
}

@Composable
private fun CoordinateDialog(title: String, current: Target?, close: () -> Unit, confirm: (Target) -> Unit) {
    var ra by remember { mutableStateOf(current?.ra?.toString() ?: "") }
    var dec by remember { mutableStateOf(current?.dec?.toString() ?: "") }
    val a = ra.replace(',', '.').toDoubleOrNull()?.takeIf { it >= 0 && it < 360 }
    val d = dec.replace(',', '.').toDoubleOrNull()?.takeIf { it in -90.0..90.0 }
    AlertDialog(onDismissRequest = close, title = { Text(title) }, text = {
        Column {
            OutlinedTextField(ra, { ra = it }, label = { Text("RA J2000 (°)") }, singleLine = true)
            OutlinedTextField(dec, { dec = it }, label = { Text("Dec J2000 (°)") }, singleLine = true)
        }
    }, confirmButton = {
        TextButton(onClick = { confirm(Target(current?.name ?: "J2000 coordinates",a!!,d!!)) },
            enabled = a != null && d != null) { Text("Confirm") }
    }, dismissButton = { TextButton(onClick = close) { Text("Cancel") } })
}

@Composable
private fun MountCatalog(repository: RemoteRepository, onClose: () -> Unit, goto: (Target) -> Unit) {
    var query by rememberSaveable { mutableStateOf("") }
    var filter by rememberSaveable { mutableIntStateOf(0) }
    var offset by remember { mutableIntStateOf(0) }
    var next by remember { mutableIntStateOf(0) }
    var total by remember { mutableIntStateOf(0) }
    var selected by remember { mutableStateOf<Target?>(null) }
    var rows by remember { mutableStateOf<List<JsonObject>>(emptyList()) }
    var manual by remember { mutableStateOf(false) }
    var loading by remember { mutableStateOf(true) }
    var error by remember { mutableStateOf("") }
    LaunchedEffect(query,filter,offset) {
        if (offset == 0) { rows = emptyList(); selected = null; total = 0; next = 0 }
        loading = true
        error = ""
        try {
            delay(180)
            while (isActive) {
                val page = repository.mount("catalog") {
                    put("query",query); put("offset",offset); put("filter",listOf("all","deep","stars")[filter])
                }
                if (page.flag("loading")) { delay(120); continue }
                rows = rows + page.array("items").map { it.jsonObject }
                next = page.text("next").toIntOrNull() ?: rows.size
                total = page.text("total").toIntOrNull() ?: rows.size
                break
            }
        } catch (e: CancellationException) { throw e }
        catch (e: Exception) { error = e.message?.let(::englishMountMessage) ?: "Catalog unavailable" }
        finally { loading = false }
    }
    Dialog(onDismissRequest = onClose, properties = DialogProperties(usePlatformDefaultWidth = false)) {
        Surface(shape = MaterialTheme.shapes.extraLarge, modifier = Modifier.fillMaxWidth(.94f).fillMaxHeight(.88f)) {
            Column(Modifier.padding(14.dp)) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text("GoTo catalog", Modifier.weight(1f), style = MaterialTheme.typography.titleLarge)
                    TextButton(onClick = onClose) { Text("Close") }
                }
                OutlinedTextField(query, { query = it.take(100); offset = 0 },
                    label = { Text("Search M42, NGC, IC, HIP or name") }, singleLine = true, modifier = Modifier.fillMaxWidth())
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Box(Modifier.weight(1f)) {
                        MountMenu(listOf("All","Deep sky","Stars")[filter],listOf("All","Deep sky","Stars"),true) {
                            filter = it; offset = 0
                        }
                    }
                    Text("  " + total)
                    TextButton(onClick = { manual = true }) { Text("Coordinates") }
                }
                if (error.isNotBlank()) Text(error,color = MaterialTheme.colorScheme.error)
                LazyColumn(Modifier.weight(1f)) {
                    itemsIndexed(rows) { _, objectRow ->
                        val id = objectRow.text("id")
                        val name = objectRow.text("name").ifBlank { objectRow.text("aliases").substringBefore(',') }
                        val a = objectRow.text("ra").toDoubleOrNull()
                        val d = objectRow.text("dec").toDoubleOrNull()
                        Column(Modifier.fillMaxWidth()) {
                            TextButton(onClick = { selected = Target(listOf(id,name).filter { it.isNotBlank() }.joinToString(" · "),a!!,d!!) },
                                enabled = a != null && d != null,modifier = Modifier.fillMaxWidth()) {
                                Text(if (name.isBlank()) id else "$id  ·  $name",modifier = Modifier.fillMaxWidth(),
                                    maxLines = 1,overflow = TextOverflow.Ellipsis)
                            }
                            HorizontalDivider()
                        }
                    }
                    if (!loading && next in 1 until total) item {
                        TextButton(onClick = { offset = next },modifier = Modifier.fillMaxWidth()) { Text("More results") }
                    }
                }
                if (loading) LinearProgressIndicator(Modifier.fillMaxWidth())
                val choice = selected
                Text(choice?.name ?: "Select a target",maxLines = 1,overflow = TextOverflow.Ellipsis)
                if (choice != null) Text("J2000  RA " + "%.4f".format(java.util.Locale.US,choice.ra) + "°   Dec " + "%.4f".format(java.util.Locale.US,choice.dec) + "°")
                Button(onClick = { goto(choice!!) },enabled = choice != null,modifier = Modifier.fillMaxWidth()) {
                    Text("Select")
                }
            }
        }
    }
    if (manual) CoordinateDialog("GoTo · Coordinates",selected,{ manual = false },goto)
}
