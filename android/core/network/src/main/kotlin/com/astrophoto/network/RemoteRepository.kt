package com.astrophoto.network

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.util.Base64
import com.astrophoto.protocol.*
import kotlinx.coroutines.*
import kotlinx.coroutines.flow.*
import kotlinx.serialization.json.*
import okhttp3.*
import okio.ByteString
import java.net.InetAddress
import java.net.URI
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicLong

typealias RemoteState = com.astrophoto.model.RemoteState

/** One bounded preview request at a time. Commands are never automatically replayed. */
class RemoteRepository(private val scope: CoroutineScope, private val sessionActive: (Boolean) -> Unit = {}) {
    private val client = OkHttpClient.Builder().socketFactory(LowLatencySocketFactory).pingInterval(15, TimeUnit.SECONDS).readTimeout(0, TimeUnit.MILLISECONDS).build()
    private val mutable = MutableStateFlow(RemoteState())
    val state = mutable.asStateFlow()
    private val pending = ConcurrentHashMap<Long, CompletableDeferred<JsonElement>>()
    private val pendingImages = ConcurrentHashMap<Long, CompletableDeferred<Pair<JsonObject, ByteArray>>>()
    private val ids = AtomicLong()
    private val commanding = java.util.concurrent.atomic.AtomicBoolean(false)
    private var socket: WebSocket? = null
    private var session: WireSession? = null
    private var polling: Job? = null
    @Volatile private var foreground = true
    private val sendLock = Any()
    @Volatile private var generation = 0
    private var lastCapture = ""
    @Volatile private var previewSource = "raw_live"
    private var pollingError: String? = null

    private var searching: Job? = null
    private val hosts = MutableStateFlow<List<LanHost>>(emptyList())
    val lanHosts = hosts.asStateFlow()
    private val lanActivity = MutableStateFlow(false)
    val lanBusy = lanActivity.asStateFlow()
    private var started = false

    fun initialSearch(context: Context, device: String) {
        if (started || generation != 0) return
        started = true
        searchLan(context, device)
    }

    fun searchLan(context: Context, device: String, selected: LanHost? = null) {
        if (state.value.authenticated) return
        disconnect()
        val app = context.applicationContext
        val epoch = generation
        lanActivity.value = true
        mutable.value = RemoteState(status = "Searching local network…")
        searching = scope.launch(Dispatchers.IO) {
            try {
                val results = selected?.let { listOf(it) } ?: LanDiscovery.find()
                withContext(Dispatchers.Main.immediate) {
                    if (epoch != generation) return@withContext
                    if (results.size != 1) {
                        hosts.value = results
                        lanActivity.value = false
                        mutable.value = RemoteState(status = if (results.isEmpty()) "No PC found. Retry or scan QR." else "Choose a PC")
                    }
                }
                val host = results.singleOrNull() ?: return@launch
                val identity = LanIdentity.load(app)
                withContext(Dispatchers.Main.immediate) {
                    if (epoch != generation) return@withContext
                    searching = null
                    open(host.address, "", device, identity)
                }
            } catch (e: CancellationException) { throw e }
            catch (e: Exception) { fail(epoch, e.message ?: "LAN discovery failed. Try QR.") }
        }
    }

    fun connect(address: String, key: String, device: String) = open(address, key, device, null)

    @Synchronized private fun open(address: String, key: String, device: String, identity: LanIdentity?) {
        disconnect()
        lanActivity.value = identity != null
        val epoch = ++generation
        mutable.value = RemoteState(status = "Connecting…"); sessionActive(true)
        scope.launch(Dispatchers.IO) {
            try {
                val uri = URI(address.trim())
                require(uri.scheme == "ws" && uri.host != null && uri.userInfo == null && uri.query == null && uri.fragment == null) { "Use ws://PC-address:port/astrophoto" }
                require(uri.path == "/astrophoto") { "The WebSocket path must be /astrophoto" }
                val resolved = InetAddress.getAllByName(uri.host)
                require(resolved.isNotEmpty() && resolved.all { it.isSiteLocalAddress || it.isLoopbackAddress || it.isLinkLocalAddress }) { "Only local-network servers are supported" }
                var wire = if (identity == null) WireSession(key.trim()) else null
                var requested = false
                if (epoch != generation) return@launch
                val connection = client.newWebSocket(Request.Builder().url(address.trim()).build(), object : WebSocketListener() {
                    override fun onMessage(webSocket: WebSocket, text: String) {
                        if (epoch != generation) return
                        try {
                            require(text.length < 64 * 1024 * 1024) { "Image response is too large" }
                            val envelope = Json.parseToJsonElement(text).jsonObject
                            if (envelope.text("type") == "challenge") {
                                require(!state.value.authenticated)
                                if (identity != null) {
                                    if (!requested) {
                                        requested = true
                                        mutable.update { it.copy(status = "Approve on PC · " + identity.fingerprint) }
                                        webSocket.send(buildJsonObject {
                                            put("type", "lan_pair")
                                            put("device_name", device.trim())
                                            put("modulus", identity.modulus)
                                        }.toString())
                                        return
                                    }
                                    require(wire == null)
                                    wire = WireSession(identity.unwrap(envelope.text("wrapped")))
                                    if (epoch != generation) return
                                }
                                webSocket.send(requireNotNull(wire).authenticate(envelope, device.trim()).toString())
                            } else {
                                val payload = requireNotNull(wire).receive(envelope)
                                if (payload.text("type") == "authenticated") {
                                    synchronized(this@RemoteRepository) {
                                        if (epoch != generation) return
                                        socket = webSocket
                                        session = wire
                                        lanActivity.value = false
                                        mutable.update { it.copy(status = "Connected", authenticated = true, serverName = payload.text("server_name")) }
                                        startPolling(epoch)
                                    }
                                } else {
                                    val id = payload["id"]?.jsonPrimitive?.longOrNull
                                    val request = pending.remove(id)
                                    if (payload.containsKey("error")) { val error = IllegalStateException(payload.text("error")); request?.completeExceptionally(error); pendingImages.remove(id)?.completeExceptionally(error) }
                                    else if (payload.flag("image_unchanged"))
                                        pendingImages.remove(id)?.complete(payload to ByteArray(0))
                                    else request?.complete(payload["result"] ?: JsonNull)
                                }
                            }
                        } catch (e: Exception) { fail(epoch, e.message ?: "Protocol error"); webSocket.close(1008, "Invalid response") }
                    }
                    override fun onMessage(webSocket: WebSocket, bytes: ByteString) {
                        if (epoch != generation) return
                        try { val image = requireNotNull(wire).receiveImage(bytes.toByteArray()); val id = image.first["id"]!!.jsonPrimitive.long; pendingImages.remove(id)?.complete(image) }
                        catch (e: Exception) { fail(epoch, e.message ?: "Invalid image response"); webSocket.close(1008, "Invalid image response") }
                    }
                    override fun onFailure(webSocket: WebSocket, t: Throwable, response: Response?) { fail(epoch, t.message ?: "Connection lost") }
                    override fun onClosing(webSocket: WebSocket, code: Int, reason: String) { webSocket.close(code, null); fail(epoch, "Server closed the connection ($code): $reason") }
                    override fun onClosed(webSocket: WebSocket, code: Int, reason: String) { fail(epoch, "Disconnected ($code). Reconnect manually; commands are not replayed.") }
                })
                synchronized(this@RemoteRepository) {
                    if (epoch != generation) { connection.cancel(); return@launch }
                    socket = connection
                }
                delay(if (identity == null) 8000L else 65000L)
                if (epoch == generation && !state.value.authenticated) { connection.cancel(); fail(epoch, "Pairing timed out. Check the PC server, key and private-network firewall.") }
            } catch (e: Exception) { fail(epoch, e.message ?: "Connection failed") }
        }
    }
    @Synchronized private fun fail(epoch: Int, message: String) {
        if (epoch != generation) return
        ++generation
        socket?.cancel()
        socket = null
        session = null
        lanActivity.value = false
        sessionActive(false); polling?.cancel(); pending.values.forEach { it.completeExceptionally(IllegalStateException(message)) }; pending.clear()
        pendingImages.values.forEach { it.completeExceptionally(IllegalStateException(message)) }; pendingImages.clear()
        mutable.update { it.copy(authenticated = false, status = "Disconnected", error = message, image = null, fps = 0f, busy = false) }
    }
    @Synchronized fun disconnect() {
        searching?.cancel(); searching = null
        pollingError = null
        hosts.value = emptyList(); lanActivity.value = false
        sessionActive(false); generation++; polling?.cancel(); socket?.close(1000, "User disconnected"); socket = null; session = null
        pending.values.forEach { it.cancel() }; pending.clear(); lastCapture = ""; mutable.value = RemoteState()
        pendingImages.values.forEach { it.cancel() }; pendingImages.clear()
    }
    fun close() { disconnect(); client.dispatcher.executorService.shutdown(); client.connectionPool.evictAll() }
    fun foreground(active: Boolean) { foreground = active }
    fun clearError() { mutable.update { it.copy(error = null) } }
    @Volatile private var previewMaxEdge = 1024
    fun previewResolution(maxEdge: Int) { previewMaxEdge = maxEdge }
    fun processedPreview(enabled: Boolean) { previewSource = if (enabled) "live" else "raw_live" }
    suspend fun request(tool: String, arguments: JsonObject = JsonObject(emptyMap())): JsonElement {
        currentCoroutineContext().ensureActive()
        check(state.value.authenticated) { "Pair with the PC first" }
        val id = ids.incrementAndGet(); val reply = CompletableDeferred<JsonElement>(); pending[id] = reply
        try {
            synchronized(sendLock) {
                val wire = session ?: error("Disconnected")
                check(socket?.send(wire.send(buildJsonObject { put("id", id); put("tool", tool); put("arguments", arguments) })) == true) { "Connection is not writable" }
            }
            return withTimeout(15000) { reply.await() }
        } finally { pending.remove(id) }
    }
    private val imageMutex = kotlinx.coroutines.sync.Mutex()
    private var lastImageRequest = 0L
    suspend fun imageRequest(tool: String, arguments: JsonObject = JsonObject(emptyMap())): Pair<JsonObject, Bitmap?> {
        imageMutex.lock()
        try {
            check(state.value.authenticated) { "Pair with the PC first" }
            val interval = if (tool == "preview_live" && state.value.settings.flag("turbo_live_stream")) 16 else 33
            delay((interval - (System.nanoTime() - lastImageRequest) / 1_000_000).coerceAtLeast(0)); lastImageRequest = System.nanoTime()
            val id = ids.incrementAndGet(); val reply = CompletableDeferred<Pair<JsonObject, ByteArray>>(); pendingImages[id] = reply
            try {
                synchronized(sendLock) { check(socket?.send(session!!.send(buildJsonObject { put("id", id); put("tool", tool); put("arguments", arguments) })) == true) { "Disconnected" } }
                val (metadata, bytes) = withTimeout(15000) { reply.await() }
                return metadata to if (bytes.isEmpty()) null else decodePreviewBytes(bytes)
            } finally { pendingImages.remove(id) }
        } finally { imageMutex.unlock() }
    }
    private suspend fun executeCommand(tool: String, arguments: JsonObject) {
        val result = request(tool, arguments)
        val commandId = (result as? JsonObject)?.get("command_id") ?: (result as? JsonObject)?.get("id")
        if (commandId is JsonPrimitive && commandId.longOrNull != null) {
            var acknowledged = false
            for (attempt in 0 until 40) {
                val ack = request("command_status", json("id" to commandId)).jsonObject
                if (ack.text("status") == "failed" || ack.flag("failed")) error(ack.text("error", "Command failed"))
                if (ack.text("status") == "completed") { acknowledged = true; break }
                delay(100)
            }
            check(acknowledged) { "Command is still queued. Check PC status before retrying; it has not been sent again." }
        }
    }
    private fun operation(block: suspend () -> Unit) {
        if (!commanding.compareAndSet(false, true)) return
        mutable.update { it.copy(busy = true, error = null) }
        scope.launch {
            try {
                block()
                refresh()
            } catch (e: CancellationException) { if (e is TimeoutCancellationException) mutable.update { it.copy(error = "Response timed out; command outcome is unknown. Check PC status before retrying.") } else throw e }
            catch (e: Exception) { mutable.update { it.copy(error = e.message) } }
            finally { commanding.set(false); mutable.update { it.copy(busy = false) } }
        }
    }
    fun command(tool: String, arguments: JsonObject = JsonObject(emptyMap())) {
        val stop = arguments.text("action") == "stop" && tool in listOf("frame_capture_control", "point_focus_control", "autofocus_control", "sequence_control", "stack_control")
        if (stop) {
            // Stop must remain reachable while a previous acknowledgement is pending.
            scope.launch { try { executeCommand(tool, arguments); refresh() } catch (e: Exception) { mutable.update { it.copy(error = e.message) } } }
            return
        }
        val stackLifecycle = tool == "stack_control" && arguments.text("action") in listOf("pause", "resume")
        if (state.value.acquisitionActive && !stackLifecycle && tool !in listOf("sequence_control", "save_settings", "stack_stretch")) {
            mutable.update { it.copy(error = "Stop the current capture or autofocus before changing controls.") }; return
        }
        operation { executeCommand(tool, arguments) }
    }
    fun pointMode(mode: String) {
        require(mode in listOf("off", "measure", "auto"))
        if (!state.value.canChangeCamera) return
        operation {
            if (mode == "auto") {
                check(state.value.canDriveLens || (state.value.busy && state.value.snapshot.obj("lens").text("state") == "ready" && state.value.snapshot.flag("live_view"))) { "Live View and an AF-ready lens are required" }
                val previousFrame = state.value.snapshot.obj("frame").text("revision")
                executeCommand("live_zoom", buildJsonObject { put("ratio", 1) })
                withTimeout(6000) {
                    do { refresh(); if (state.value.snapshot.obj("frame").text("zoom") == "1" && state.value.snapshot.obj("frame").text("revision") != previousFrame) break; delay(100) } while (true)
                }
            }
            executeCommand("update_ui", buildJsonObject { put("patch", buildJsonObject {
                put("auto_focus_point", mode == "auto"); put("select_focus", mode == "measure"); put("reset_focus", true)
            }) })
        }
    }
    fun startFrameCapture(options: JsonObject) {
        if (!state.value.canChangeCamera || !state.value.isZwo) return
        // Configure and start are one serialized operation: a busy UI must not
        // discard the second half or interleave another physical command.
        operation {
            executeCommand("update_settings", buildJsonObject { put("patch", buildJsonObject { put("zwo_recording", options) }) })
            executeCommand("frame_capture_control", buildJsonObject { put("action", "start") })
        }
    }
    fun applySettings(patch: JsonObject) {
        if (!state.value.canChangeCamera || patch.isEmpty()) return
        operation {
            executeCommand("update_settings", buildJsonObject { put("patch", patch) })
            if (state.value.isZwo && patch.containsKey("zwo_capture")) executeCommand("camera_configure_capture", JsonObject(emptyMap()))
        }
    }
    suspend fun refresh() {
        val epoch = generation
        val snapshot = request("get_state").jsonObject
        val settings = request("get_settings").jsonObject
        currentCoroutineContext().ensureActive()
        mutable.update { if (epoch != generation) it else it.copy(snapshot = snapshot.obj("state"), snapshotSampleNanos = System.nanoTime(), ui = snapshot.obj("ui"), settings = settings.obj("config")) }
    }
    @Synchronized private fun startPolling(epoch: Int) {
        if (epoch != generation || !state.value.authenticated) return
        polling?.cancel()
        polling = scope.launch(Dispatchers.IO) {
            try {
                refresh()
                val schema = request("get_control_schema").jsonObject
                val tools = request("tools").jsonArray
                mutable.update { it.copy(schema = schema, tools = tools) }
                var lastResolution = 0
                var lastPreviewSource = ""
                var lastSettings = System.nanoTime()
                var lastAnalysis = 0L
                launch {
                    var cameraWasConnected = false
                    while (isActive && state.value.authenticated) {
                        try {
                            val sent = System.nanoTime()
                            val update = request("get_state").jsonObject
                            val received = System.nanoTime()
                            val measured = ((received - sent + 500_000L) / 1_000_000L).toInt()
                            mutable.update {
                                val smoothed = it.serverRoundTripMs?.let { previous -> (3 * previous + measured + 2) / 4 } ?: measured
                                it.copy(snapshot = update.obj("state"), snapshotSampleNanos = received, ui = update.obj("ui"),
                                    serverRoundTripMs = smoothed)
                            }
                            val current = state.value
                            val connectedNow = current.snapshot.flag("connected")
                            if (connectedNow && !cameraWasConnected && !current.snapshot.flag("live_view") &&
                                current.snapshot.obj("sequence").text("state") == "Idle" && !current.acquisitionActive) {
                                request("live_view", buildJsonObject { put("enabled", true) })
                            }
                            cameraWasConnected = connectedNow
                        } catch (e: CancellationException) {
                            throw e
                        } catch (e: Exception) {
                            mutable.update { it.copy(serverRoundTripMs = null) }
                            delay(500)
                        }
                        delay(if (foreground) 180 else 2000)
                    }
                }
                var tick = 0; var frames = 0; var frameWindow = System.nanoTime(); var lastRevision = ""; var stackRevision = ""
                while (isActive && state.value.authenticated) {
                    if (!foreground) { delay(500); continue }
                    val started = System.nanoTime()
                    tick++
                    if (tick % 2 == 1) {
                        val stack = state.value.snapshot.obj("live_stack")
                        val revision = stack.text("revision", "0")
                        if (revision != "0" && revision != stackRevision) {
                            runCatching { imageRequest("preview_stack").second }.getOrNull()?.let { bitmap -> mutable.update { it.copy(stackImage = bitmap) }; stackRevision = revision }
                        }
                        if (revision == "0") mutable.update { it.copy(stackImage = null) }
                        val capture = state.value.snapshot.obj("last_capture").text("revision")
                        if (capture != "0" && capture.isNotEmpty() && capture != lastCapture) {
                            runCatching { imageRequest("preview_capture").second }.getOrNull()?.let { image ->
                                mutable.update { it.copy(thumbnail = image) }; lastCapture = capture
                                runCatching { request("get_analysis", buildJsonObject { put("source", "capture") }).jsonObject }.getOrNull()?.let { analysis -> mutable.update { it.copy(captureAnalysis = analysis) } }
                            }
                        }
                    }
                    if (started - lastSettings >= 2_500_000_000L) {
                        lastSettings = started
                        val settings = request("get_settings").jsonObject.obj("config")
                        mutable.update { it.copy(settings = settings) }
                    }
                    if (state.value.snapshot.flag("live_view")) {
                        val resolution = previewMaxEdge
                        val source = previewSource
                        val preview = try { imageRequest("preview_live", buildJsonObject {
                            put("processed", source == "live")
                            if (resolution == lastResolution && source == lastPreviewSource) put("after_revision", lastRevision)
                            put("max_edge", resolution)
                        }) }
                        catch (e: IllegalStateException) {
                            // EVF/processed texture may briefly be unavailable after a property
                            // change or capture. Keep the last frame and retry without UI churn.
                            if (e.message in listOf("No preview available", "No active Live View frame", "Preview skipped while socket is busy", "Preview request already pending")) { delay(40); continue }
                            throw e
                        }
                        val (metadata, bitmap) = preview
                        val revision = metadata.text("revision")
                        if (bitmap != null && (revision.isEmpty() || revision != lastRevision || resolution != lastResolution || source != lastPreviewSource)) {
                            frames++
                            lastRevision = revision
                            lastResolution = resolution
                            lastPreviewSource = source
                            mutable.update { it.copy(image = bitmap, error = if (it.error == pollingError) null else it.error) }
                            pollingError = null
                        }
                        if (started - lastAnalysis >= 250_000_000L) {
                            lastAnalysis = started
                            runCatching { request("get_analysis", buildJsonObject { put("source", "live") }).jsonObject }
                                .getOrNull()?.let { analysis -> mutable.update { it.copy(analysis = analysis) } }
                        }
                    } else mutable.update { it.copy(fps = 0f) }
                    val elapsed = (System.nanoTime() - frameWindow) / 1e9
                    if (elapsed >= 1) { val fps = (frames / elapsed).toFloat(); mutable.update { it.copy(fps = fps) }; frames = 0; frameWindow = System.nanoTime() }
                    val interval = if (state.value.settings.flag("turbo_live_stream")) 16 else 33
                    delay((interval - (System.nanoTime() - started) / 1_000_000).coerceAtLeast(1))
                }
            } catch (e: CancellationException) { throw e }
            catch (e: Exception) {
                currentCoroutineContext().ensureActive()
                synchronized(this@RemoteRepository) {
                    if (epoch != generation) return@launch
                    pollingError = e.message
                    mutable.update { it.copy(error = e.message) }
                }
                delay(1000)
                startPolling(epoch)
            }
        }
    }
    suspend fun gallery(): JsonArray = request("gallery_list").jsonObject.array("items")
    suspend fun galleryImage(id: String): Bitmap? = imageRequest("gallery_image", buildJsonObject { put("id", id) }).second
    companion object {
        fun decodeImage(result: JsonElement): Bitmap? {
            val root = result as? JsonObject ?: return null
            val encoded = root.text("data").ifEmpty { root.array("content").mapNotNull { it as? JsonObject }.firstOrNull { it.text("type") == "image" }?.text("data") ?: "" }
            if (encoded.isEmpty()) return null
            val bytes = Base64.decode(encoded, Base64.DEFAULT)
            return decodePreviewBytes(bytes)
        }
        private fun decodePreviewBytes(bytes: ByteArray): Bitmap? {
            val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
            BitmapFactory.decodeByteArray(bytes, 0, bytes.size, bounds)
            require(bounds.outWidth in 1..16384 && bounds.outHeight in 1..16384) { "Invalid preview dimensions" }
            val options = BitmapFactory.Options().apply { inSampleSize = 1; while (bounds.outWidth / inSampleSize > 2048 || bounds.outHeight / inSampleSize > 2048) inSampleSize *= 2 }
            return BitmapFactory.decodeByteArray(bytes, 0, bytes.size, options)
        }
    }
}
