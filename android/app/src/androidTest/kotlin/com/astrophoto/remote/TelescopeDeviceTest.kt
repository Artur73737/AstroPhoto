package com.astrophoto.remote

import android.os.ParcelFileDescriptor
import androidx.compose.ui.test.*
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.lifecycle.ViewModelProvider
import androidx.test.platform.app.InstrumentationRegistry
import com.astrophoto.network.RemoteRepository
import com.astrophoto.protocol.*
import kotlinx.coroutines.*
import kotlinx.coroutines.flow.first
import kotlinx.serialization.json.*
import org.junit.Assert.*
import org.junit.Assume.assumeTrue
import org.junit.Rule
import org.junit.Test

class TelescopeDeviceTest {
    @get:Rule val compose = createAndroidComposeRule<MainActivity>()

    @Test fun dedicatedTelescopeScreenReadsRealMountAndSearchesFullCatalog() = runBlocking<Unit> {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        assumeTrue(InstrumentationRegistry.getArguments().getString("lx200") == "true")
        val fixture = instrumentation.uiAutomation.executeShellCommand("cat /data/local/tmp/astrophoto-lx200-pairing.txt")
        val code = PairingCode.parse(ParcelFileDescriptor.AutoCloseInputStream(fixture).bufferedReader().use { it.readText().trim() })
        lateinit var repository: RemoteRepository
        compose.runOnUiThread { repository = ViewModelProvider(compose.activity)[ControllerModel::class.java].repository }
        repository.connect(code.address,code.key,"Pixel telescope validation")
        withTimeout(20000) {
            repository.state.first { state ->
                state.authenticated && state.tools.any { (it as? JsonObject)?.text("name") == "telescope_control" }
            }
        }
        suspend fun mount(action: String, data: JsonObjectBuilder.() -> Unit = {}) =
            repository.request("telescope_control",buildJsonObject { put("action",action); data() }).jsonObject
        val ports = mount("ports")
        assertTrue(ports.array("ports").any { it.jsonObject.text("id") == "COM4" })
        if (!ports.flag("connected")) mount("connect") { put("port","COM4"); put("baud",9600) }
        val state = withTimeout(15000) {
            while (true) {
                val current = mount("state")
                if (current.flag("connected") && current.obj("telemetry").isNotEmpty()) return@withTimeout current
                delay(120)
            }
            error("Unreachable")
        }
        assertTrue(state.obj("telemetry").text("ra").toDouble() in 0.0..360.0)
        assertTrue(state.obj("telemetry").array("presets").isNotEmpty())
        mount("release") { put("token","no-active-test-motion") }

        compose.onNode(hasScrollToIndexAction() and hasAnyAncestor(hasTestTag("mode-carousel"))).performScrollToNode(hasText("Telescopio"))
        compose.onNodeWithText("Telescopio").performClick()
        compose.waitUntil(10000) { compose.onAllNodesWithText("Disconnetti",substring=true).fetchSemanticsNodes().isNotEmpty() }
        for (dir in listOf("N","S","W","E","NE","NW","SE","SW")) compose.onNodeWithContentDescription("Freccia $dir").assertExists()
        val tracking = state.obj("telemetry").flag("tracking")
        compose.onNodeWithText(if (tracking) "Disattiva" else "Sync").assertExists()
        compose.onNodeWithText(if (tracking) "✓ Tracking ON" else "Tracking OFF").assertIsDisplayed()
        compose.onNodeWithText("Catalogo · Scegli soggetto").performScrollTo().performClick()
        compose.onNodeWithText("Catalogo GoTo").assertIsDisplayed()
        compose.onNodeWithText("Cerca M42, NGC, IC, HIP o nome").performTextInput("M42")
        compose.waitUntil(15000) {
            compose.onAllNodesWithText("NGC1976",substring = true).fetchSemanticsNodes().isNotEmpty()
        }
        compose.onNodeWithText("NGC1976",substring = true).performClick()
        compose.onNodeWithText("Seleziona").performClick()
        compose.onNodeWithText("NGC1976",substring = true).assertExists()
        compose.onNodeWithText("GoTo").assertIsEnabled()
        compose.onNodeWithText("Finder").assertIsNotEnabled()
        compose.onNodeWithText("Al polo, lato lungo", substring = true).assertExists()
        compose.onNodeWithText("STOP").assertIsEnabled()
        compose.onNodeWithText("Auto ASTAP").performScrollTo().assertIsDisplayed()
        assertFalse(state.flag("auto_center"))
        if (state.containsKey("setup_id")) {
            compose.onNodeWithText(" min · ",substring = true).performClick()
            compose.onNodeWithText("Salva nel profilo").assertIsEnabled()
            compose.onNodeWithText("Annulla").performClick()
        }
        val full = mount("catalog")
        assertEquals(133659,full.text("total").toInt())
    }
}
