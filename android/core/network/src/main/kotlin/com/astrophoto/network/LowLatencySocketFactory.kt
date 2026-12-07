package com.astrophoto.network

import java.net.InetAddress
import java.net.Socket
import javax.net.SocketFactory

/** OkHttp connects the unbound socket returned by this factory to the local PC. */
internal object LowLatencySocketFactory : SocketFactory() {
    private fun Socket.lowLatency() = apply { tcpNoDelay = true }

    override fun createSocket(): Socket = Socket().lowLatency()
    override fun createSocket(host: String, port: Int): Socket = Socket(host, port).lowLatency()
    override fun createSocket(host: InetAddress, port: Int): Socket = Socket(host, port).lowLatency()
    override fun createSocket(host: String, port: Int, local: InetAddress, localPort: Int): Socket =
        Socket(host, port, local, localPort).lowLatency()
    override fun createSocket(host: InetAddress, port: Int, local: InetAddress, localPort: Int): Socket =
        Socket(host, port, local, localPort).lowLatency()
}
