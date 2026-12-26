package com.astrophoto.remote

import androidx.test.platform.app.InstrumentationRegistry
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import com.astrophoto.network.RemoteRepository
import kotlinx.coroutines.*
import kotlinx.coroutines.flow.first
import org.junit.*
import org.junit.Assume.assumeTrue

class LanDeviceTest {
    @get:Rule val compose = createAndroidComposeRule<MainActivity>()

    @Test fun qrDuringDiscovery() = runBlocking {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        assumeTrue(InstrumentationRegistry.getArguments().getString("qr_test") == "true")
        val descriptor = instrumentation.uiAutomation.executeShellCommand("cat /data/local/tmp/astrophoto-lan-qr.txt")
        val raw = android.os.ParcelFileDescriptor.AutoCloseInputStream(descriptor).bufferedReader().use { it.readText().trim() }
        val code = com.astrophoto.protocol.PairingCode.parse(raw)
        lateinit var repo: RemoteRepository
        compose.runOnUiThread {
            repo = (compose.activity.application as RemoteApplication).repository
            repo.searchLan(compose.activity, android.os.Build.MODEL)
            repo.connect(code.address, code.key, android.os.Build.MODEL)
        }
        withTimeout(20000) { repo.state.first { it.authenticated && it.schema.isNotEmpty() } }
        Assert.assertFalse(repo.lanBusy.value)
        compose.runOnUiThread { repo.disconnect() }
    }

    @Test fun discoverAndReconnect() = runBlocking {
        assumeTrue(InstrumentationRegistry.getArguments().getString("lan_test") == "true")
        lateinit var repo: RemoteRepository
        compose.runOnUiThread { repo = (compose.activity.application as RemoteApplication).repository }
        suspend fun waitForConnection() {
            try {
                withTimeout(65000) {
                    repo.state.first { it.authenticated || it.error != null || it.status.startsWith("No PC") }
                }
            } finally {
                val state = repo.state.value
                Assert.assertTrue(state.status + " " + state.error, state.authenticated)
            }
        }
        val initial = withTimeout(12000) {
            repo.state.first { it.status.startsWith("Approve on PC") || it.authenticated || !repo.lanBusy.value }
        }
        if (initial.status.startsWith("Approve on PC"))
            android.util.Log.i("AstroLanTest", initial.status)
        waitForConnection()
        val name = repo.state.value.serverName
        compose.runOnUiThread {
            repo.disconnect()
            repo.searchLan(compose.activity, android.os.Build.MODEL)
        }
        waitForConnection()
        Assert.assertEquals(name, repo.state.value.serverName)
        compose.runOnUiThread { repo.disconnect() }
    }
}
