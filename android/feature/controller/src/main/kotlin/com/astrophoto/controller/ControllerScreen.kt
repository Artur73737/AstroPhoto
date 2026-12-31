package com.astrophoto.controller

import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.Notes
import androidx.compose.material.icons.outlined.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.input.pointer.PointerEventPass
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.astrophoto.connection.ConnectionSheet
import com.astrophoto.controller.chrome.*
import com.astrophoto.controller.model.*
import com.astrophoto.gallery.GallerySheet
import com.astrophoto.liveview.LivePreview
import com.astrophoto.livestack.*
import com.astrophoto.network.*
import com.astrophoto.protocol.*
import com.astrophoto.settings.*
import com.astrophoto.zwocapture.ZwoCaptureControls
import kotlinx.coroutines.delay
import kotlinx.serialization.json.*

private enum class CameraSheet { None, General, Mode, Connection, Gallery, Logs }

@Composable fun ControllerScreen(repository: RemoteRepository, generalExtras: (@Composable () -> Unit)? = null) {
    val haptics = LocalHapticFeedback.current
    fun tap() = haptics.performHapticFeedback(HapticFeedbackType.LongPress)
    fun select() = haptics.performHapticFeedback(HapticFeedbackType.TextHandleMove)
    val state by repository.state.collectAsStateWithLifecycle()
    var sheet by remember { mutableStateOf(CameraSheet.None) }
    var requested by rememberSaveable { mutableStateOf(CameraMode.Photo.name) }
    var showCapture by rememberSaveable { mutableStateOf(false) }
    var showHistogram by rememberSaveable { mutableStateOf(true) }
    var showGrid by rememberSaveable { mutableStateOf(true) }
    var previewRotation by rememberSaveable { mutableIntStateOf(0) }
    var previewEdge by rememberSaveable { mutableIntStateOf(1024) }
    LaunchedEffect(previewEdge) { repository.previewResolution(previewEdge) }
    val resolutionControl: @Composable () -> Unit = {
        val choices = listOf(640, 1024, 1600, 2048).map { "$it px" }
        Choice("Live View resolution", "$previewEdge px", choices) { previewEdge = it.substringBefore(' ').toInt() }
    }
    val mode = resolveMode(state, CameraMode.entries.firstOrNull { it.name == requested } ?: CameraMode.Photo)
    val action = shutterAction(state, mode)
    val connected = state.snapshot.flag("connected")
    val cameraParameters = quickCameraParameters(state)
    var selectedParameterId by rememberSaveable(state.isZwo, state.snapshot.text("model")) { mutableStateOf<String?>(null) }
    var regulatorVisible by remember(state.isZwo, state.snapshot.text("model")) { mutableStateOf(false) }
    var selectingParameter by remember { mutableStateOf(false) }
    var touchingRegulator by remember { mutableStateOf(false) }
    var regulatorActivity by remember { mutableIntStateOf(0) }
    LaunchedEffect(regulatorVisible, selectingParameter, touchingRegulator, regulatorActivity) {
        if (regulatorVisible && !selectingParameter && !touchingRegulator) {
            delay(5_000L)
            regulatorVisible = false
        }
    }
    val selectedParameter = cameraParameters.firstOrNull { it.text("id") == selectedParameterId }
        ?: cameraParameters.firstOrNull()
    LaunchedEffect(state.settings["focus_peaking"]) { repository.processedPreview(state.settings.flag("focus_peaking")) }
    fun command(tool: String, action: String) = repository.command(tool, buildJsonObject { put("action", action) })
    fun perform() {
        tap()
        when (action.action) {
            PrimaryAction.Photo -> { showCapture = false; repository.command("capture_single") }
            PrimaryAction.Sequence -> command("sequence_control", "start")
            PrimaryAction.Capture -> repository.startFrameCapture(state.settings.obj("zwo_recording"))
            PrimaryAction.Stack -> command("stack_control", "start")
            PrimaryAction.StarFocus -> command("autofocus_control", "start")
            PrimaryAction.Settings -> sheet = CameraSheet.Mode
            PrimaryAction.StopSequence -> command("sequence_control", "stop")
            PrimaryAction.StopCapture -> command("frame_capture_control", "stop")
            PrimaryAction.StopStack -> command("stack_control", "stop")
            PrimaryAction.StopStarFocus -> command("autofocus_control", "stop")
            PrimaryAction.StopPointFocus -> command("point_focus_control", "stop")
        }
    }
    val telescope = mode == CameraMode.Telescope
    val hasMount = state.tools.any { (it as? JsonObject)?.text("name") == "telescope_control" }
    val mountState = androidx.compose.runtime.saveable.rememberSaveableStateHolder()
    Surface(color = Color.Black, modifier = Modifier.fillMaxSize()) {
        Box(Modifier.fillMaxSize()) {
        CameraWorkspace(
            header = {
                Row(Modifier.fillMaxWidth().height(52.dp).padding(horizontal = 8.dp), verticalAlignment = Alignment.CenterVertically) {
                    TextButton(onClick = { sheet = CameraSheet.Connection }, contentPadding = PaddingValues(4.dp), modifier = Modifier.weight(1f)) {
                        Icon(Icons.Outlined.Camera, null, tint = Color.LightGray, modifier = Modifier.size(18.dp))
                        Spacer(Modifier.width(8.dp))
                        Column(Modifier.weight(1f)) {
                            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                                Text(if (connected) state.snapshot.text("model") else if (state.authenticated) state.serverName else "AstroPhoto",
                                    modifier = Modifier.weight(1f, fill = false),
                                    color = Color.White, style = MaterialTheme.typography.labelLarge,
                                    maxLines = 1, overflow = TextOverflow.Ellipsis)
                                if (state.authenticated) ServerLatency(state.serverRoundTripMs)
                            }
                            Text(cameraReadout(state), color = Color.LightGray, style = MaterialTheme.typography.labelSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        }
                    }
                    RecentPhotosButton(state, onClick = { sheet = CameraSheet.Gallery })
                    IconButton(
                        onClick = { select(); previewRotation = (previewRotation + 90) % 360 },
                        modifier = Modifier.semantics { stateDescription = "Preview rotation ${previewRotation} degrees" }
                    ) {
                        Icon(Icons.Outlined.RotateRight, "Rotate preview 90 degrees", tint = Color.LightGray)
                    }
                    IconButton(onClick = { sheet = CameraSheet.Logs }, enabled = state.authenticated) { Icon(Icons.AutoMirrored.Outlined.Notes, "Session log", tint = Color.LightGray) }
                }
            },
            preview = { modifier ->
                Box(modifier) {
                    if (telescope) {
                        if (hasMount) mountState.SaveableStateProvider("lx200") {
                            TelescopeScreen(repository, state.authenticated)
                        } else Text("Connect to a PC with telescope support", Modifier.align(Alignment.Center), color = Color.White)
                    } else if (mode == CameraMode.Stack) StackPreview(state, Modifier.fillMaxSize(), previewRotation)
                    else LivePreview(state, repository, mode.title, showCapture && !state.isZwo && mode == CameraMode.Photo, showHistogram, { sheet = CameraSheet.Connection }, Modifier.fillMaxSize(), showGrid, previewRotation)
                }
            },
            status = { if (!telescope) CameraStatus(state, mode) },
            regulator = {
                if (!telescope && regulatorVisible) selectedParameter?.let { parameter ->
                    key(state.isZwo, parameter.text("id")) {
                        CameraParameterRegulator(
                            parameter, state, repository,
                            Modifier.pointerInput(Unit) {
                                awaitEachGesture {
                                    awaitFirstDown(requireUnconsumed = false, pass = PointerEventPass.Initial)
                                    touchingRegulator = true
                                    try {
                                        do {
                                            val event = awaitPointerEvent(PointerEventPass.Initial)
                                        } while (event.changes.any { it.pressed })
                                    } finally {
                                        touchingRegulator = false
                                        regulatorActivity++
                                    }
                                }
                            },
                        )
                    }
                }
            },
            parameters = {
                if (!telescope) CameraParameterStrip(
                    cameraParameters,
                    selectedParameter?.text("id"),
                    onScrollChanged = { scrolling ->
                        selectingParameter = scrolling
                        if (scrolling) regulatorVisible = true
                    },
                    onCenteredClick = {
                        regulatorVisible = true
                        regulatorActivity++
                    },
                ) {
                    if (it != selectedParameter?.text("id")) select()
                    selectedParameterId = it
                }
            },
            shutter = {
                if (!telescope) ShutterControls(mode, action, state, secondary = {
                    when {
                        state.captureActive -> {
                            val paused = state.snapshot.obj("sequence").text("state") in listOf("Paused", "In pausa")
                            IconButton(onClick = { tap(); command("sequence_control", if (paused) "resume" else "pause") }, enabled = !state.busy) { Icon(if (paused) Icons.Outlined.PlayArrow else Icons.Outlined.Pause, if (paused) "Resume sequence" else "Pause sequence", tint = Color.White) }
                        }
                        state.snapshot.obj("live_stack").flag("active") -> {
                            val paused = state.snapshot.obj("live_stack").flag("pause_requested")
                            IconButton(onClick = { tap(); command("stack_control", if (paused) "resume" else "pause") }, enabled = !state.busy && !state.snapshot.obj("live_stack").flag("stopping")) { Icon(if (paused) Icons.Outlined.PlayArrow else Icons.Outlined.Pause, if (paused) "Resume stack" else "Pause stack", tint = Color.White) }
                        }
                    }
                }, perform = ::perform)
            },
            footer = {
                CameraFooter(mode, { tap(); sheet = CameraSheet.General }, { tap(); sheet = CameraSheet.Mode }) {
                    ModeCarousel(CameraMode.available(state.isZwo), mode, !state.acquisitionActive && !state.busy) {
                        if (it != mode) select()
                        requested = it.name
                        showCapture = false
                    }
                }
            },
        )
            CameraNotice(state, repository::clearError, Modifier.align(Alignment.BottomCenter))
        }
    }
    val dismiss = { sheet = CameraSheet.None }
    when (sheet) {
        CameraSheet.None -> Unit
        CameraSheet.General -> SettingsSheet(state, repository, dismiss, connection = { sheet = CameraSheet.Connection }, logs = { sheet = CameraSheet.Logs }, generalContent = generalExtras, viewerOptions = {
            resolutionControl()
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) { Text("Histogram", Modifier.padding(top = 12.dp)); Switch(showHistogram, { showHistogram = it }) }
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) { Text("Composition grid", Modifier.padding(top = 12.dp)); Switch(showGrid, { showGrid = it }) }
        })
        CameraSheet.Connection -> ConnectionSheet(state, repository, dismiss)
        CameraSheet.Gallery -> GallerySheet(repository, dismiss, previewRotation)
        CameraSheet.Mode -> {
            val settingsScope = when (mode) {
                CameraMode.Photo -> SettingsScope.Photo
                CameraMode.Sequence -> SettingsScope.Sequence
                CameraMode.Capture -> SettingsScope.CaptureArea
                CameraMode.Focus -> SettingsScope.Focus
                CameraMode.Telescope -> SettingsScope.Photo
                CameraMode.Stack -> SettingsScope.Stack
            }
            SettingsSheet(state, repository, dismiss, settingsScope, viewerOptions = {
                resolutionControl()
                if (mode == CameraMode.Photo)
                    Choice("Preview source", if (showCapture) "Last capture" else "Live View", listOf("Live View", "Last capture")) {
                        showCapture = it == "Last capture"
                    }
            }, statusContent = {
                val plate = state.snapshot.obj("plate_solve")
                if (state.acquisitionActive || state.activeExposureProgress() != null || plate.flag("busy") || plate.flag("review_ready")) {
                    CameraStatus(state, mode, MaterialTheme.colorScheme.onSurface)
                }
            }, modeContent = {
                PlateSolveControls(state, repository)
                when (mode) {
                    CameraMode.Capture -> ZwoCaptureControls(state, repository, showActions = false)
                    CameraMode.Focus -> {
                        var showStarParameters by remember { mutableStateOf(false) }
                        FocusControls(state, repository, showHistogram, { showHistogram = !showHistogram }) {
                            showStarParameters = !showStarParameters
                        }
                        if (showStarParameters) StarFocusSettingsContent(state, repository) { showStarParameters = false }
                    }
                    CameraMode.Stack -> StackControls(state, repository)
                    else -> Unit
                }
            })
        }
        CameraSheet.Logs -> SessionLogSheet(repository, dismiss)
    }
}

private fun cameraReadout(state: RemoteState): String {
    if (!state.authenticated) return state.status
    if (!state.snapshot.flag("connected")) return state.status
    return if (state.isZwo) state.snapshot.array("device_controls").map { it.jsonObject }.filter { it.text("id") in listOf("0", "1") }.joinToString(" · ") { control ->
        val value = control.text("value").toDoubleOrNull() ?: 0.0
        if (control.text("unit") == "us") "${"%.3g".format(java.util.Locale.US, value / 1000)} ms" else "${control.text("name")} ${control.text("value")}${if (control.flag("automatic")) " A" else ""}"
    } else state.snapshot.array("properties").map { it.jsonObject }.filter { it.text("id") in listOf("ISO", "Av", "Tv") }.joinToString(" · ") { "${it.text("id")} ${it.text("label")}" }
}
