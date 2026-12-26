package com.astrophoto.network

import java.net.InetAddress
import kotlin.test.*

class LanDiscoveryTest {
    private val source = InetAddress.getByName("192.168.3.8")
    private val nonce = "a".repeat(32)
    private val sample = "ASTROPHOTO_SERVER_1 $nonce 49111 Astro PC"

    @Test fun usesSenderAddressAndAdvertisedPort() {
        assertEquals(LanHost("Astro PC", "ws://192.168.3.8:49111/astrophoto"),
            LanDiscovery.parse(sample, nonce, source))
    }

    @Test fun rejectsUnrelatedOrInvalidReplies() {
        assertNull(LanDiscovery.parse(sample, "b".repeat(32), source))
        assertNull(LanDiscovery.parse(sample, nonce, InetAddress.getByName("8.8.8.8")))
        for (port in listOf("0", "999", "65536", "abc", "10.0.0.2:47654"))
            assertNull(LanDiscovery.parse(sample.replace("49111", port), nonce, source))
        assertNull(LanDiscovery.parse(sample + "\n", nonce, source))
        assertNull(LanDiscovery.parse(sample.replace("SERVER_1", "SERVER_2"), nonce, source))
    }
}
