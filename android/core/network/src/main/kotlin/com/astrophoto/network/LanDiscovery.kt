package com.astrophoto.network

import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import java.net.*
import java.util.UUID

data class LanHost(val name: String, val address: String)

internal object LanDiscovery {
    const val PORT = 47655
    fun parse(text: String, nonce: String, source: InetAddress): LanHost? {
        if (source !is Inet4Address || !(source.isSiteLocalAddress || source.isLinkLocalAddress)) return null
        val parts = text.split(' ', limit = 4)
        if (parts.size != 4 || parts[0] != "ASTROPHOTO_SERVER_1" || parts[1] != nonce) return null
        val port = parts[2].toIntOrNull()?.takeIf { it in 1024..65535 } ?: return null
        val name = parts[3].takeIf { it.isNotBlank() && it.length <= 64 && it.none(Char::isISOControl) } ?: return null
        return LanHost(name, "ws://${source.hostAddress}:$port/astrophoto")
    }

    suspend fun find(): List<LanHost> {
        val nonce = UUID.randomUUID().toString().replace("-", "")
        val request = "ASTROPHOTO_DISCOVER_1 $nonce".toByteArray()
        val destinations = linkedSetOf(InetAddress.getByName("255.255.255.255"))
        NetworkInterface.getNetworkInterfaces()?.toList()?.filter { it.isUp && !it.isLoopback }
            ?.flatMap { it.interfaceAddresses }?.mapNotNullTo(destinations) { it.broadcast }
        val found = linkedMapOf<String, LanHost>()
        DatagramSocket().use { socket ->
            socket.broadcast = true
            socket.soTimeout = 150
            val buffer = ByteArray(512)
            repeat(5) {
                currentCoroutineContext().ensureActive()
                destinations.forEach { target ->
                    try { socket.send(DatagramPacket(request, request.size, target, PORT)) } catch (_: java.io.IOException) { }
                }
                val until = System.nanoTime() + 700_000_000L
                while (System.nanoTime() < until) {
                    currentCoroutineContext().ensureActive()
                    val packet = DatagramPacket(buffer, buffer.size)
                    try { socket.receive(packet) } catch (_: SocketTimeoutException) { continue }
                    if (packet.port != PORT || packet.length == buffer.size) continue
                    val host = parse(String(buffer, 0, packet.length, Charsets.UTF_8), nonce, packet.address) ?: continue
                    found[host.address] = host
                    if (found.size >= 16) return found.values.toList()
                }
                if (found.isNotEmpty()) return found.values.toList()
            }
        }
        return emptyList()
    }
}
